// Combined Wave-spam + Ship-stabilize + Orb-buffer input lane.
//
// Pure decision logic: no Geometry Dash, Geode, or cocos2d types so the core
// can be unit-tested off-platform. The hook layer (hooks.cpp) adapts the game
// state into sb::View and applies sb::Decision to the real player each step.
#pragma once

#include <cstdint>
#include <limits>
#include <vector>

namespace sb {

enum class Mode : std::uint8_t { Wave, Ship };

struct Cfg {
	bool wave_enabled = true;
	int wave_delay = 0;      // extra frames between spam flips, 0 = every frame (0-10)
	int wave_look = 2;       // corridor tolerance in half-units (0-8)

	bool ship_enabled = true;
	int ship_delay = 2;      // min frames between ship tap flips (0-12)
	int ship_look = 3;       // corridor tolerance in half-units (0-8)

	bool orb_enabled = true;
	int orb_delay = 0;       // click this many frames before tta hits 0 (0-10)
	int orb_lookahead = 4;   // consider orbs within this many frames (0-10)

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
	bool on_ground = false;
	std::vector<Orb> orbs;
};

struct Decision {
	bool hold = false;
	const char* reason = ""; // "orb-buffer", "orb-rescue", "orb-release", "wave", "ship", "idle"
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

	bool flip_gap_elapsed(std::uint64_t step, const Cfg& cfg, bool first_decision) const;

	std::uint64_t last_flip_ = 0;  // step of the last hold-state flip
	bool holding_ = false;
	bool started_ = false;         // false until the first decision (gap always open)
	bool rescued_ = false;         // one action per orb window
	std::uint64_t tap_release_ = 0;// step at which an orb tap must release (0 = none)
	int last_act_tta_ = (std::numeric_limits<int>::min)(); // tta of the last orb acted on
};

// Shared scoring helper: which orb (if any) the lane should consider this
// step. Returns index into view.orbs or -1. Exposed for tests and HUD.
int select_orb(const View& view, const Cfg& cfg);

} // namespace sb
