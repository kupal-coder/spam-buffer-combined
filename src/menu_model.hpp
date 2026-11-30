// Pure menu + HUD view-model for the overlay layer.
//
// No Geode or cocos2d types: the menu's logic (which toggle items exist,
// what flipping one does, which status lines the HUD shows) lives here so
// it can be unit-tested off-platform. The Geode layer (menu.cpp) renders
// whatever this model produces and writes setting values through it.
#pragma once

#include <string>
#include <vector>

#include "engine.hpp"

namespace sb {

enum class ToggleId : std::uint8_t { Wave, Ship, Orb, Fp, Hud };

// One toggle row in the overlay menu.
struct MenuItem {
	ToggleId id;
	const char* label;
	bool on; // current setting value
};

// Last decision + world context, published by the hook layer each step and
// read by the HUD. Strings are borrowed from Decision (static).
struct HudSnapshot {
	Mode mode = Mode::Wave;
	bool holding = false;
	const char* reason = "";
	const char* state = "pass";
	float slope = 0.f;  // wave line slope from the search (0 in other modes)
	int cps = 0;        // FP target rate actually in effect (0 in other modes)
	bool orb_present = false;
	int orb_tta = -2;   // meaningless unless orb_present
	bool orb_ring = false;
};

// The fixed set of toggle rows, reflecting cfg.
std::vector<MenuItem> menu_items(const Cfg& cfg);

// A copy of cfg with exactly one toggle flipped.
Cfg with_toggle(const Cfg& cfg, ToggleId id);

// Mod-setting key a ToggleId writes to (owned by the Geode layer).
const char* setting_key(ToggleId id);

// Shared snapshot slot: hooks.cpp writes, the HUD reads.
HudSnapshot& hud_snapshot();

// HUD text, top to bottom. Empty when the HUD is disabled.
std::vector<std::string> hud_lines(const HudSnapshot& snap, const Cfg& cfg);

} // namespace sb
