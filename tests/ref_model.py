"""Reference model for the sb::InputLane decision core.

Mirrors src/engine.cpp rule-for-rule. The C++ test binary emits scenario
traces containing the exact world inputs each step; this model re-decides
from those inputs and compares. A mismatch means the C++ core and the
reference diverged (or the reference drifted) - either is a failure.

Trace line format (from sb_tests --trace SEED STEPS):
    s mode y vy orb_tta orb_ring hold reason
Orb presence: orb_tta >= -1 present (>=0 upcoming, -1 just passed);
orb_tta <= -2 absent. Trace configs: wave_delay=0, wave_look=2,
ship_delay=2, ship_look=3, orb_delay=0, orb_lookahead=4.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

BIN = Path(__file__).resolve().parents[1] / "build" / "sb_tests"

WAVE_LOOK = 2
SHIP_LOOK = 3
ORB_DELAY = 0
ORB_LOOKAHEAD = 4


class Lane:
    INT_MIN = -(2**63)

    def __init__(self) -> None:
        self.last_flip = 0
        self.holding = False
        self.started = False
        self.rescued = False
        self.tap_release = 0            # step at which an orb tap must release (0 = none)
        self.last_act_tta = self.INT_MIN  # tta of the last orb acted on

    def reset(self) -> None:
        self.last_flip = 0
        self.holding = False
        self.started = False
        self.rescued = False
        self.tap_release = 0
        self.last_act_tta = self.INT_MIN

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


def mode_decision(lane: Lane, step: int, mode: str, err_wave: float,
                  err_ship: float, vy: float, first_decision: bool):
    """Wave/ship branch, mirroring engine.cpp decide_wave/decide_ship.

    err_wave = player_y - corridor_center; err_ship = corridor_center - player_y
    (the C++ engine computes opposite signs for the two modes).
    """
    if mode == "wave":
        tol = WAVE_LOOK * 0.5
        if abs(err_wave) <= tol:
            flip_due = step > lane.last_flip
            nxt = (not lane.holding) if flip_due else lane.holding
            if flip_due:
                lane.last_flip = step
            return nxt, "wave"
        want_up = err_wave < 0
        if want_up != lane.holding:
            lane.last_flip = step
        return want_up, "wave"

    tol = SHIP_LOOK * 0.5
    falling = vy < -0.5
    rising = vy > 0.5
    drifting = abs(vy) <= 0.5
    want_hold = falling or (drifting and err_ship > tol)
    want_release = rising or (drifting and err_ship < -tol)
    if not want_hold and not want_release:
        return lane.holding, "ship"
    nxt = want_hold
    gap_elapsed = True if first_decision else step - lane.last_flip >= 2 + 1
    if nxt != lane.holding and not gap_elapsed:
        return lane.holding, "ship"
    if nxt != lane.holding:
        lane.last_flip = step
    return nxt, "ship"


def reference_step(lane: Lane, step: int, mode: str, y: float, center: float,
                   vy: float, orbs: list[tuple[float, int, bool]]):
    """Full on_step mirror: tap release, orb branch, then mode branch."""
    first = not lane.started
    lane.started = True
    if lane.tap_release != 0 and step >= lane.tap_release:
        lane.tap_release = 0
        lane.holding = False
        return False, "orb-release"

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
            return True, ("orb-rescue" if tta < 0 else "orb-buffer")

    hold, reason = mode_decision(lane, step, mode, y - center, center - y, vy, first)
    lane.holding = hold  # on_step writes the decision back, mirror that
    return hold, reason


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
            if len(parts) != 8:
                continue  # summary line
            s = int(parts[0])
            mode = parts[1]
            y = float(parts[2])
            vy = float(parts[3])
            orb_tta = int(parts[4])
            orb_ring = parts[5] == "1"
            got = (parts[6], parts[7])

            orbs = [(0.0, orb_tta, orb_ring)] if orb_tta >= -1 else []
            hold, reason = reference_step(lane, s, mode, y, 0.0, vy, orbs)
            total += 1
            want = (str(int(hold)), reason)
            if got != want:
                mismatches += 1
                print(f"seed {seed} step {s}: C++ {got} != ref {want}")

    print(f"{total} decisions compared, {mismatches} mismatches")
    return 0 if mismatches == 0 and total > 0 else 1


if __name__ == "__main__":
    sys.exit(main())
