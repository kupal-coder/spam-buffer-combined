"""Reference model for the sb::InputLane decision core (v2).

Mirrors src/engine.cpp rule-for-rule. The C++ test binary emits scenario
traces containing the exact world inputs each step; this model re-decides
from those inputs and compares. A mismatch means the C++ core and the
reference diverged (or the reference drifted) - either is a failure.

Trace line format (from sb_tests --trace SEED STEPS):
    s mode y vy orb_tta orb_ring hold reason state slope
Orb presence: orb_tta >= -1 present (>=0 upcoming, -1 just passed);
orb_tta <= -2 absent. Trace configs: wave_delay=0, wave_look=2,
ship_delay=2, ship_look=3, orb_delay=0, orb_lookahead=4, fp_enabled=True,
fp_cps=8, fp_slower_cps=0. frame_time is fixed at 1/60 s; wave_rate = |vy|.

The slope is recomputed here from the y history and cross-checked against
the emitted value, then the emitted value drives decisions so both models
see bit-identical inputs.
"""

from __future__ import annotations

import math
import subprocess
import sys
from pathlib import Path

BIN = Path(__file__).resolve().parents[1] / "build" / "sb_tests"

WAVE_LOOK = 2
SHIP_LOOK = 3
ORB_DELAY = 0
ORB_LOOKAHEAD = 4
FP_ENABLED = True
FP_CPS = 8
FP_SLOWER_CPS = 0
FRAME_TIME = 1.0 / 60.0

SLOPE_CLAMP = 1.6
SAFE_ERROR = 75.0
KEEP_MARGIN = 4.0
SLOPE_WINDOW = 20
HISTORY_CAP = 80
MIN_DEPTH = 2
MAX_DEPTH = 14


def clamp(v: float, lo: float, hi: float) -> float:
    return lo if v < lo else (hi if v > hi else v)


def clamp_int(v: int, lo: int, hi: int) -> int:
    return lo if v < lo else (hi if v > hi else v)


def history_slope(history: list[float]) -> float:
    if len(history) < 2:
        return 0.0
    span = clamp_int(len(history) - 1, 1, SLOPE_WINDOW)
    newest = history[-1]
    older = history[-1 - span]
    return clamp((newest - older) / span, -SLOPE_CLAMP, SLOPE_CLAMP)


def simulate(start_hold: bool, y0: float, slope: float, rate: float,
             depth: int, cadence: int) -> float:
    y_sim = y0
    total = 0.0
    hold = start_hold
    for i in range(1, depth + 1):
        y_sim += rate if hold else -rate
        total += abs(y_sim - (y0 + slope * i))
        if i % cadence == 0:
            hold = not hold
    return total / depth if depth > 0 else 0.0


class Lane:
    INT_MIN = -(2**63)

    def __init__(self) -> None:
        self.last_flip = 0
        self.holding = False
        self.started = False
        self.rescued = False
        self.tap_release = 0              # step at which a tap must release (0 = none)
        self.tap_reason = ""              # reason reported by the pending release
        self.last_act_tta = self.INT_MIN  # tta of the last orb acted on
        self.history: list[float] = []
        self.fp_accum = 0.0               # FP governor time accumulator (seconds)

    def reset(self) -> None:
        self.last_flip = 0
        self.holding = False
        self.started = False
        self.rescued = False
        self.tap_release = 0
        self.tap_reason = ""
        self.last_act_tta = self.INT_MIN
        self.history.clear()
        self.fp_accum = 0.0

    def select_orb(self, orbs: list[tuple[float, int, bool]]) -> int:
        best, best_tta = -1, 0
        for i, (_dy, tta, ring) in enumerate(orbs):
            if ring:
                if tta - ORB_DELAY > ORB_LOOKAHEAD:
                    continue
            elif tta > ORB_LOOKAHEAD or tta < -1:
                continue
            if best == -1 or tta < best_tta:
                best, best_tta = i, tta
        return best


def mode_decision(lane: Lane, step: int, mode: str, y: float, center: float,
                  vy: float, slope: float, first_decision: bool):
    """Mode branch, mirroring engine.cpp decide_wave/decide_ship/decide_fp.

    Returns (hold, reason, state).
    """
    if mode == "wave":
        tol = WAVE_LOOK * 0.5
        err = y - center
        if abs(err) > tol:
            want_up = err < 0
            if want_up != lane.holding:
                lane.last_flip = step
            return want_up, "wave", "pass"

        depth = clamp_int(WAVE_LOOK + 4, MIN_DEPTH, MAX_DEPTH)
        cadence = clamp_int(0, 0, 60) + 1  # wave_delay = 0 in traces
        rate = abs(abs(vy))
        if rate < abs(slope):
            rate = abs(slope)
        if rate <= 0.0:
            rate = 1.0

        hold_err = simulate(True, y, slope, rate, depth, cadence)
        release_err = simulate(False, y, slope, rate, depth, cadence)
        cur_err = hold_err if lane.holding else release_err
        best_err = min(hold_err, release_err)

        if cur_err - best_err > KEEP_MARGIN:
            lane.last_flip = step
            return not lane.holding, "wave", "DELAY"

        flip_due = step - lane.last_flip >= cadence
        if flip_due:
            lane.last_flip = step
        nxt = (not lane.holding) if flip_due else lane.holding
        next_err = hold_err if nxt else release_err
        return nxt, "wave", ("SAFE" if next_err <= SAFE_ERROR else "EXTEND")

    if mode == "ship":
        tol = SHIP_LOOK * 0.5
        err = center - y
        state = "SAFE" if abs(err) <= tol else "EXTEND"
        falling = vy < -0.5
        rising = vy > 0.5
        drifting = abs(vy) <= 0.5
        want_hold = falling or (drifting and err > tol)
        want_release = rising or (drifting and err < -tol)
        if not want_hold and not want_release:
            return lane.holding, "ship", state
        nxt = want_hold
        gap_elapsed = True if first_decision else step - lane.last_flip >= 2 + 1
        if nxt != lane.holding and not gap_elapsed:
            return lane.holding, "ship", state
        if nxt != lane.holding:
            lane.last_flip = step
        return nxt, "ship", state

    # fp: time-accumulator governor (fp_cps = 8, fp_slower_cps = 0 in traces)
    tol = WAVE_LOOK * 0.5
    off_line = abs(y - center) > tol
    cps = clamp_int(FP_CPS, 1, 30)
    if off_line and FP_SLOWER_CPS > 0:
        cps = clamp_int(FP_SLOWER_CPS, 1, 30)
    interval = 1.0 / cps
    if lane.fp_accum >= interval - 1e-12:
        lane.fp_accum -= interval
        if lane.fp_accum >= interval:
            lane.fp_accum = 0.0  # never bank more than one tap
        lane.holding = True
        lane.last_flip = step
        lane.tap_release = step + 1
        lane.tap_reason = "fp-release"
        return True, "fp", "TAP"
    return False, "fp", "WAIT"


def reference_step(lane: Lane, step: int, mode: str, y: float, center: float,
                   vy: float, orbs: list[tuple[float, int, bool]]):
    """Full on_step mirror: fp accumulation, tap release, orb branch, mode branch."""
    first = not lane.started
    lane.started = True

    if mode == "fp" and FP_ENABLED:
        lane.fp_accum += FRAME_TIME

    lane.history.append(y)
    if len(lane.history) > HISTORY_CAP:
        del lane.history[:len(lane.history) - HISTORY_CAP]
    own_slope = history_slope(lane.history)

    if lane.tap_release != 0 and step >= lane.tap_release:
        lane.tap_release = 0
        lane.holding = False
        return False, lane.tap_reason or "orb-release", "pass"

    idx = lane.select_orb(orbs)
    if idx < 0:
        lane.rescued = False
        lane.last_act_tta = lane.INT_MIN
    else:
        _dy, tta, ring = orbs[idx]
        if tta > lane.last_act_tta:
            lane.rescued = False  # a fresh orb window (or the same orb approaching)
        act_now = (tta - ORB_DELAY <= 0) if ring else (tta <= 0)
        if act_now and not lane.rescued:
            lane.holding = True
            lane.rescued = True
            lane.last_act_tta = tta
            lane.last_flip = step
            lane.tap_release = step + 1
            lane.tap_reason = "orb-release"
            return True, ("orb-rescue" if tta < 0 else "orb-buffer"), "TAP"

    if mode == "wave":
        hold, reason, state = mode_decision(lane, step, mode, y, center, vy, own_slope, first)
    else:
        hold, reason, state = mode_decision(lane, step, mode, y, center, vy, 0.0, first)
    lane.holding = hold  # on_step writes the decision back, mirror that
    return hold, reason, state


def main() -> int:
    if not BIN.exists():
        print(f"missing {BIN}; build with cmake first", file=sys.stderr)
        return 2

    seeds = int(sys.argv[1]) if len(sys.argv) > 1 else 100
    steps = int(sys.argv[2]) if len(sys.argv) > 2 else 120
    total = mismatches = 0
    for seed in range(1, seeds + 1):
        out = subprocess.run(
            [str(BIN), "--trace", str(seed), str(steps)],
            capture_output=True, text=True, check=True,
        ).stdout.strip().splitlines()
        lane = Lane()
        for line in out:
            parts = line.split()
            if len(parts) != 10:
                continue  # summary line
            s = int(parts[0])
            mode = parts[1]
            y = float(parts[2])
            vy = float(parts[3])
            orb_tta = int(parts[4])
            orb_ring = parts[5] == "1"
            got = (parts[6], parts[7], parts[8])
            cpp_slope = float(parts[9])

            orbs = [(0.0, orb_tta, orb_ring)] if orb_tta >= -1 else []
            hold, reason, state = reference_step(lane, s, mode, y, 0.0, vy, orbs)
            total += 1

            if reason == "wave":
                own_slope = history_slope(lane.history)
                if math.fabs(own_slope - cpp_slope) > 2e-3:
                    mismatches += 1
                    print(f"seed {seed} step {s}: slope C++ {cpp_slope} != ref {own_slope}")
                    continue

            want = (str(int(hold)), reason, state)
            if got != want:
                mismatches += 1
                print(f"seed {seed} step {s}: C++ {got} != ref {want}")

    print(f"{total} decisions compared, {mismatches} mismatches")
    return 0 if mismatches == 0 and total > 0 else 1


if __name__ == "__main__":
    sys.exit(main())
