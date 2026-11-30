// Combined Wave-spam + Ship-stabilize + Orb-buffer + Frame-Perfect lane (v2).
//
// Pure decision logic: no Geometry Dash, Geode, or cocos2d types so the core
// can be unit-tested off-platform. The hook layer (hooks.cpp) adapts the game
// state into sb::View and applies sb::Decision to the real player each step.
//
// v2 upgrades the wave lane to the search architecture recovered from the
// original binary (FUN_1800150d0): a clamped position-history slope predicts
// the straight line, hold/release candidates are scored by mean deviation
// from that prediction, and a continuity hysteresis suppresses thrash
// (keep while current error <= best + margin, flip when clearly beaten).
// Frame Perfect (FP) is its own mode: a time-accumulator governor tapping at
// a target clicks-per-second rate, with an optional slower rate while the
// player is off the line. The orb buffer overlays every mode unchanged.
#pragma once

#include <cstdint>
#include <limits>
#include <vector>

namespace sb {

enum class Mode : std::uint8_t { Wave, Ship, Fp };

struct Cfg {
	bool wave_enabled = true;
	int wave_delay = 0;      // extra frames between spam flips, 0 = every frame (0-10)
	int wave_look = 2;       // corridor tolerance in half-units (0-8); scales search depth

	bool ship_enabled = true;
	int ship_delay = 2;      // min frames between ship tap flips (0-12)
	int ship_look = 3;       // corridor tolerance in half-units (0-8)

	bool orb_enabled = true;
	int orb_delay = 0;       // click this many frames before tta hits 0 (0-10)
	int orb_lookahead = 4;   // consider orbs within this many frames (0-10)

	bool fp_enabled = false; // FP replaces the wave/ship lane with its own mode
	int fp_cps = 8;          // target clicks per second (1-30)
	int fp_slower_cps = 0;   // clicks/sec while off the line; 0 = follow fp-cps (0-30)

	bool hud_enabled = true; // menu/HUD overlay visibility
};

// One orb opportunity relative to the player at the current step.
struct Orb {
	float dy = 0.f;       // signed vertical distance (world units, + is up)
	int tta = 0;          // time-to-arrival in frames: 0 = reachable now, <0 = passed
	bool ring = false;    // true = ring orb (needs a fresh click), false = pad
};

// World snapshot for one step, produced by the hook layer.
struct View {
	Mode mode = Mode::Wave;
	float player_y = 0.f;        // absolute y
	float corridor_center = 0.f; // desired y for straight flight
	float vy = 0.f;              // signed vertical velocity (+ up)
	float wave_rate = 0.f;       // per-step vertical speed while wave-holding (|vy|)
	float frame_time = 1.f / 60.f; // step duration in seconds (FP governor timing)
	bool on_ground = false;
	std::vector<Orb> orbs;
};

struct Decision {
	bool hold = false;
	const char* reason = "";    // "orb-buffer", "orb-rescue", "orb-release", "wave", "ship", "fp", "idle"
	const char* state = "pass"; // "pass", "SAFE", "EXTEND", "DELAY", "HOLD-SAVE", "WAIT", "TAP"
	float slope = 0.f;          // clamped line slope the wave search followed (0 elsewhere)
};

// Search constants recovered from the original decision function.
struct SearchConstants {
	static constexpr float kSlopeClamp = 1.6f;    // wave slope clamp
	static constexpr float kSafeError = 75.0f;    // error at or below this = SAFE
	static constexpr float kKeepMargin = 4.0f;    // EXTEND hysteresis vs best candidate
	static constexpr int kSlopeWindow = 20;       // samples spanned by the slope estimate
	static constexpr int kHistoryCap = 80;        // position history ring cap
	static constexpr int kMinSearchDepth = 2;
	static constexpr int kMaxSearchDepth = 14;
};

class InputLane {
public:
	// Decide the hold state for this step. Pure: reads state, updates cadence
	// counters, returns a decision. Call exactly once per simulation step with
	// monotonically increasing step numbers.
	Decision on_step(std::uint64_t step, const View& view, const Cfg& cfg);

	void reset();

private:
	Decision decide_wave(std::uint64_t step, const View& view, const Cfg& cfg);
	Decision decide_ship(std::uint64_t step, const View& view, const Cfg& cfg, bool first_decision);
	Decision decide_fp(std::uint64_t step, const View& view, const Cfg& cfg);

	bool flip_gap_elapsed(std::uint64_t step, const Cfg& cfg, bool first_decision) const;

	void push_history(float y);

	std::uint64_t last_flip_ = 0;  // step of the last hold-state flip
	bool holding_ = false;
	bool started_ = false;         // false until the first decision (gap always open)
	bool rescued_ = false;         // one action per orb window
	std::uint64_t tap_release_ = 0;// step at which a tap must release (0 = none)
	const char* tap_reason_ = "";  // reason reported by the pending release
	int last_act_tta_ = (std::numeric_limits<int>::min)(); // tta of the last orb acted on

	std::vector<float> history_;   // recent player_y samples, capped at kHistoryCap
	double fp_accum_ = 0.0;        // FP governor time accumulator (seconds)
};

// Shared scoring helper: which orb (if any) the lane should consider this
// step. Returns index into view.orbs or -1. Exposed for tests and HUD.
int select_orb(const View& view, const Cfg& cfg);

// Clamped slope of the recent position history: (newest - older) / span,
// span capped at kSlopeWindow, result clamped to +/- kSlopeClamp. 0 when the
// history has fewer than two samples. Exposed for tests and HUD.
float history_slope(const std::vector<float>& history);

} // namespace sb
