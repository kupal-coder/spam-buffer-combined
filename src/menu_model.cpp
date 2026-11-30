#include "menu_model.hpp"

#include <cstdio>
#include <utility>

namespace sb {

std::vector<MenuItem> menu_items(const Cfg& cfg) {
	return {
		{ToggleId::Wave, "Wave spam", cfg.wave_enabled},
		{ToggleId::Ship, "Ship stabilize", cfg.ship_enabled},
		{ToggleId::Orb, "Orb buffer + rescue", cfg.orb_enabled},
		{ToggleId::Fp, "Frame perfect (FP)", cfg.fp_enabled},
		{ToggleId::Hud, "HUD", cfg.hud_enabled},
	};
}

Cfg with_toggle(const Cfg& cfg, ToggleId id) {
	Cfg out = cfg;
	switch (id) {
		case ToggleId::Wave: out.wave_enabled = !out.wave_enabled; break;
		case ToggleId::Ship: out.ship_enabled = !out.ship_enabled; break;
		case ToggleId::Orb: out.orb_enabled = !out.orb_enabled; break;
		case ToggleId::Fp: out.fp_enabled = !out.fp_enabled; break;
		case ToggleId::Hud: out.hud_enabled = !out.hud_enabled; break;
	}
	return out;
}

const char* setting_key(ToggleId id) {
	switch (id) {
		case ToggleId::Wave: return "wave-enabled";
		case ToggleId::Ship: return "ship-enabled";
		case ToggleId::Orb: return "orb-enabled";
		case ToggleId::Fp: return "fp-enabled";
		case ToggleId::Hud: return "hud-enabled";
	}
	return "";
}

HudSnapshot& hud_snapshot() {
	static HudSnapshot s;
	return s;
}

std::vector<std::string> hud_lines(const HudSnapshot& snap, const Cfg& cfg) {
	if (!cfg.hud_enabled) {
		return {};
	}

	std::vector<std::string> lines;
	const char* mode = snap.mode == Mode::Wave ? "wave" : (snap.mode == Mode::Ship ? "ship" : "fp");
	lines.emplace_back(std::string(mode) + ": " + (snap.holding ? "HOLD" : "release"));
	lines.emplace_back(std::string("last: ") + ((snap.reason && snap.reason[0] != '\0') ? snap.reason : "-"));
	if (snap.mode == Mode::Wave) {
		char slope_buf[32];
		std::snprintf(slope_buf, sizeof(slope_buf), "line: %+.2f %s", static_cast<double>(snap.slope),
		              (snap.state && snap.state[0] != '\0') ? snap.state : "");
		lines.emplace_back(slope_buf);
	} else if (snap.mode == Mode::Fp && snap.cps > 0) {
		lines.emplace_back("fp: " + std::to_string(snap.cps) + " cps");
	}

	if (!cfg.orb_enabled) {
		lines.emplace_back("orb: off");
	} else if (!snap.orb_present) {
		lines.emplace_back("orb: none");
	} else {
		lines.emplace_back("orb: tta=" + std::to_string(snap.orb_tta) + (snap.orb_ring ? " ring" : " pad"));
	}
	return lines;
}

} // namespace sb
