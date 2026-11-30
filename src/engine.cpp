#include "engine.hpp"

#include <cmath>

namespace sb {

namespace {
// Minimum steps between hold-state flips. Wave spam alternates every frame
// (straight line) unless wave_delay raises the cadence; ship stabilization
// adds its own hysteresis on top.
constexpr std::uint64_t kMinFlipGap = 1;
}

int select_orb(const View& view, const Cfg& cfg) {
	if (!cfg.orb_enabled) {
		return -1;
	}
	int best = -1;
	int best_tta = 0;
	for (std::size_t i = 0; i < view.orbs.size(); ++i) {
		const Orb& o = view.orbs[i];
		if (o.ring) {
			// Buffer window: from (tta - delay) onward, within lookahead.
			// Rings stay selectable after passing (tta < 0) so a late click
			// can rescue an orb that was missed.
			if (o.tta - cfg.orb_delay > cfg.orb_lookahead) {
				continue;
			}
		} else if (o.tta > cfg.orb_lookahead || o.tta < -1) {
			// Pads trigger on contact; only a one-frame grace counts as rescue.
			continue;
		}
		// Closest arrival wins so a nearer orb is not shadowed by an earlier one.
		if (best == -1 || o.tta < best_tta) {
			best = static_cast<int>(i);
			best_tta = o.tta;
		}
	}
	return best;
}

Decision InputLane::on_step(std::uint64_t step, const View& view, const Cfg& cfg) {
	const bool first = !started_;
	started_ = true;

	// An orb tap lasts exactly one frame, then releases before anything else.
	if (tap_release_ != 0 && step >= tap_release_) {
		tap_release_ = 0;
		holding_ = false;
		return {false, "orb-release"};
	}

	const int idx = select_orb(view, cfg);
	if (idx < 0) {
		rescued_ = false;
		last_act_tta_ = (std::numeric_limits<int>::min)();
	} else {
		const Orb& o = view.orbs[static_cast<std::size_t>(idx)];
		if (o.tta > last_act_tta_) {
			rescued_ = false; // a fresh orb window (or the same orb approaching)
		}
		const bool act_now = o.ring ? (o.tta - cfg.orb_delay <= 0) : (o.tta <= 0);
		if (act_now && !rescued_) {
			holding_ = true;
			rescued_ = true;
			last_act_tta_ = o.tta;
			last_flip_ = step;
			tap_release_ = step + 1;
			return {true, o.tta < 0 ? "orb-rescue" : "orb-buffer"};
		}
	}

	Decision d;
	if (view.mode == Mode::Wave) {
		d = cfg.wave_enabled ? decide_wave(step, view, cfg) : Decision{false, "idle"};
	} else {
		d = cfg.ship_enabled ? decide_ship(step, view, cfg, first) : Decision{false, "idle"};
	}
	holding_ = d.hold;
	return d;
}

void InputLane::reset() {
	last_flip_ = 0;
	holding_ = false;
	started_ = false;
	rescued_ = false;
	tap_release_ = 0;
	last_act_tta_ = (std::numeric_limits<int>::min)();
}

bool InputLane::flip_gap_elapsed(std::uint64_t step, const Cfg& cfg, bool first_decision) const {
	if (first_decision) {
		return true; // the first decision is never gap-suppressed
	}
	const std::uint64_t gap = static_cast<std::uint64_t>(cfg.ship_delay) + kMinFlipGap;
	return step - last_flip_ >= gap;
}

Decision InputLane::decide_wave(std::uint64_t step, const View& view, const Cfg& cfg) {
	const float err = view.player_y - view.corridor_center;
	const float tol = static_cast<float>(cfg.wave_look) * 0.5f;

	// Outside the corridor: fly straight at center (climb below, dive above).
	if (std::fabs(err) > tol) {
		const bool want_up = err < 0.f;
		if (want_up != holding_) {
			last_flip_ = step;
		}
		return {want_up, "wave"};
	}

	// Straight-line spam inside the corridor: alternate with the cadence.
	const std::uint64_t cadence = static_cast<std::uint64_t>(cfg.wave_delay) + kMinFlipGap;
	if (step - last_flip_ >= cadence) {
		last_flip_ = step;
		return {!holding_, "wave"};
	}
	return {holding_, "wave"};
}

Decision InputLane::decide_ship(std::uint64_t step, const View& view, const Cfg& cfg, bool first_decision) {
	const float err = view.corridor_center - view.player_y;
	const float tol = static_cast<float>(cfg.ship_look) * 0.5f;

	// Ship stabilization: velocity hysteresis so taps are not one-frame.
	const bool falling = view.vy < -0.5f;
	const bool rising = view.vy > 0.5f;
	const bool drifting = std::fabs(view.vy) <= 0.5f;
	const bool want_hold = falling || (drifting && err > tol);
	const bool want_release = rising || (drifting && err < -tol);
	if (!want_hold && !want_release) {
		return {holding_, "ship"};
	}

	const bool next = want_hold;
	if (next != holding_ && !flip_gap_elapsed(step, cfg, first_decision)) {
		return {holding_, "ship"};
	}
	if (next != holding_) {
		last_flip_ = step;
	}
	return {next, "ship"};
}

} // namespace sb
