#include "engine.hpp"

#include <cmath>

namespace sb {

namespace {
// Minimum steps between hold-state flips. Wave spam alternates every frame
// (straight line) unless wave_delay raises the cadence; ship stabilization
// adds its own hysteresis on top.
constexpr std::uint64_t kMinFlipGap = 1;

using SC = SearchConstants;

int clamp_int(int v, int lo, int hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

// One simulated hold/release candidate scored against a predicted line.
struct Candidate {
	bool start_hold = false;
	float error = 0.f;
};

Candidate simulate(const bool start_hold, const float y0, const float slope,
                   const float rate, const int depth, const int cadence) {
	Candidate c;
	c.start_hold = start_hold;
	float y_sim = y0;
	double sum = 0.0;
	bool hold = start_hold;
	for (int i = 1; i <= depth; ++i) {
		y_sim += (hold ? rate : -rate);
		sum += std::fabs(static_cast<double>(y_sim) - (static_cast<double>(y0) + static_cast<double>(slope) * i));
		if (i % cadence == 0) {
			hold = !hold;
		}
	}
	c.error = depth > 0 ? static_cast<float>(sum / depth) : 0.f;
	return c;
}

} // namespace

float history_slope(const std::vector<float>& history) {
	if (history.size() < 2) {
		return 0.f;
	}
	const int span = clamp_int(static_cast<int>(history.size()) - 1, 1, SC::kSlopeWindow);
	const float newest = history.back();
	const float older = history[history.size() - 1 - static_cast<std::size_t>(span)];
	float slope = (newest - older) / static_cast<float>(span);
	if (slope > SC::kSlopeClamp) {
		slope = SC::kSlopeClamp;
	}
	if (slope < -SC::kSlopeClamp) {
		slope = -SC::kSlopeClamp;
	}
	return slope;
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

void InputLane::push_history(float y) {
	history_.push_back(y);
	if (history_.size() > static_cast<std::size_t>(SC::kHistoryCap)) {
		history_.erase(history_.begin(), history_.begin() + (history_.size() - static_cast<std::size_t>(SC::kHistoryCap)));
	}
}

Decision InputLane::on_step(std::uint64_t step, const View& view, const Cfg& cfg) {
	const bool first = !started_;
	started_ = true;
	push_history(view.player_y);

	// FP accumulates wall time on every frame, release frames included, so
	// the tap rate matches the configured clicks-per-second.
	if (view.mode == Mode::Fp && cfg.fp_enabled && view.frame_time > 0.f) {
		fp_accum_ += static_cast<double>(view.frame_time);
	}

	// A tap lasts exactly one frame, then releases before anything else.
	if (tap_release_ != 0 && step >= tap_release_) {
		tap_release_ = 0;
		holding_ = false;
		return {false, tap_reason_, "pass", 0.f};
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
			tap_reason_ = "orb-release";
			return {true, o.tta < 0 ? "orb-rescue" : "orb-buffer", "TAP", 0.f};
		}
	}

	Decision d;
	if (view.mode == Mode::Wave) {
		d = cfg.wave_enabled ? decide_wave(step, view, cfg) : Decision{false, "idle"};
	} else if (view.mode == Mode::Ship) {
		d = cfg.ship_enabled ? decide_ship(step, view, cfg, first) : Decision{false, "idle"};
	} else {
		d = cfg.fp_enabled ? decide_fp(step, view, cfg) : Decision{false, "idle"};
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
	tap_reason_ = "";
	last_act_tta_ = (std::numeric_limits<int>::min)();
	history_.clear();
	fp_accum_ = 0.0;
}

bool InputLane::flip_gap_elapsed(std::uint64_t step, const Cfg& cfg, bool first_decision) const {
	if (first_decision) {
		return true; // the first decision is never gap-suppressed
	}
	const std::uint64_t gap = static_cast<std::uint64_t>(cfg.ship_delay) + kMinFlipGap;
	return step - last_flip_ >= gap;
}

Decision InputLane::decide_wave(std::uint64_t step, const View& view, const Cfg& cfg) {
	const float slope = history_slope(history_);
	const float err = view.player_y - view.corridor_center;
	const float tol = static_cast<float>(cfg.wave_look) * 0.5f;

	// Outside the corridor: fly straight at center (climb below, dive above).
	if (std::fabs(err) > tol) {
		const bool want_up = err < 0.f;
		if (want_up != holding_) {
			last_flip_ = step;
		}
		return {want_up, "wave", "pass", slope};
	}

	// Inside the corridor: score both hold/release cadence candidates against
	// the predicted straight line, then apply continuity hysteresis.
	const int depth = clamp_int(cfg.wave_look + 4, SC::kMinSearchDepth, SC::kMaxSearchDepth);
	const int cadence = clamp_int(cfg.wave_delay, 0, 60) + 1;
	float rate = std::fabs(view.wave_rate);
	if (rate < std::fabs(slope)) {
		rate = std::fabs(slope);
	}
	if (rate <= 0.f) {
		rate = 1.f;
	}

	const Candidate hold_cand = simulate(true, view.player_y, slope, rate, depth, cadence);
	const Candidate release_cand = simulate(false, view.player_y, slope, rate, depth, cadence);
	const Candidate& cur = holding_ ? hold_cand : release_cand;
	const Candidate& best = hold_cand.error <= release_cand.error ? hold_cand : release_cand;

	// Clearly beaten by the opposite polarity: flip now past the cadence.
	if (cur.error - best.error > SC::kKeepMargin) {
		last_flip_ = step;
		return {!holding_, "wave", "DELAY", slope};
	}

	// Otherwise follow the cadence, reporting SAFE when the line is kept.
	const bool base_flip = step - last_flip_ >= static_cast<std::uint64_t>(cadence);
	if (base_flip) {
		last_flip_ = step;
	}
	const bool next = base_flip ? !holding_ : holding_;
	const float next_err = (next == hold_cand.start_hold) ? hold_cand.error : release_cand.error;
	return {next, "wave", next_err <= SC::kSafeError ? "SAFE" : "EXTEND", slope};
}

Decision InputLane::decide_ship(std::uint64_t step, const View& view, const Cfg& cfg, bool first_decision) {
	const float err = view.corridor_center - view.player_y;
	const float tol = static_cast<float>(cfg.ship_look) * 0.5f;
	const char* state = std::fabs(err) <= tol ? "SAFE" : "EXTEND";

	// Ship stabilization: velocity hysteresis so taps are not one-frame.
	const bool falling = view.vy < -0.5f;
	const bool rising = view.vy > 0.5f;
	const bool drifting = std::fabs(view.vy) <= 0.5f;
	const bool want_hold = falling || (drifting && err > tol);
	const bool want_release = rising || (drifting && err < -tol);
	if (!want_hold && !want_release) {
		return {holding_, "ship", state, 0.f};
	}

	const bool next = want_hold;
	if (next != holding_ && !flip_gap_elapsed(step, cfg, first_decision)) {
		return {holding_, "ship", state, 0.f};
	}
	if (next != holding_) {
		last_flip_ = step;
	}
	return {next, "ship", state, 0.f};
}

Decision InputLane::decide_fp(std::uint64_t step, const View& view, const Cfg& cfg) {
	const float err = view.player_y - view.corridor_center;
	const float tol = static_cast<float>(cfg.wave_look) * 0.5f;
	const bool off_line = std::fabs(err) > tol;

	int cps = clamp_int(cfg.fp_cps, 1, 30);
	if (off_line && cfg.fp_slower_cps > 0) {
		cps = clamp_int(cfg.fp_slower_cps, 1, 30);
	}
	const double interval = 1.0 / static_cast<double>(cps);

	if (fp_accum_ >= interval - 1e-12) {
		fp_accum_ -= interval;
		if (fp_accum_ >= interval) {
			fp_accum_ = 0.0; // never bank more than one tap
		}
		holding_ = true;
		last_flip_ = step;
		tap_release_ = step + 1;
		tap_reason_ = "fp-release";
		return {true, "fp", "TAP", 0.f};
	}
	return {false, "fp", "WAIT", 0.f};
}

} // namespace sb
