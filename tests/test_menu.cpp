#include "menu_model.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace sb;

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                        \
	do {                                                                   \
		++checks;                                                          \
		if (!(cond)) {                                                     \
			++failures;                                                    \
			std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);   \
		}                                                                  \
	} while (0)

void test_items_reflect_cfg() {
	Cfg c;
	const std::vector<MenuItem> items = menu_items(c);
	CHECK(items.size() == 4);
	CHECK(items[0].id == ToggleId::Wave && items[0].on);
	CHECK(items[1].id == ToggleId::Ship && items[1].on);
	CHECK(items[2].id == ToggleId::Orb && items[2].on);
	CHECK(items[3].id == ToggleId::Hud && items[3].on);
}

void test_with_toggle_flips_only_target() {
	Cfg c;
	const Cfg off_orb = with_toggle(c, ToggleId::Orb);
	CHECK(!off_orb.orb_enabled);
	CHECK(off_orb.wave_enabled && off_orb.ship_enabled && off_orb.hud_enabled);

	const Cfg off_hud = with_toggle(c, ToggleId::Hud);
	CHECK(!off_hud.hud_enabled);
	CHECK(off_hud.wave_enabled && off_hud.ship_enabled && off_hud.orb_enabled);

	const Cfg back_on = with_toggle(off_orb, ToggleId::Orb);
	CHECK(back_on.orb_enabled);
	CHECK(back_on.wave_enabled == c.wave_enabled);
	CHECK(back_on.ship_delay == c.ship_delay); // non-toggle fields untouched
}

void test_setting_keys() {
	CHECK(std::strcmp(setting_key(ToggleId::Wave), "wave-enabled") == 0);
	CHECK(std::strcmp(setting_key(ToggleId::Ship), "ship-enabled") == 0);
	CHECK(std::strcmp(setting_key(ToggleId::Orb), "orb-enabled") == 0);
	CHECK(std::strcmp(setting_key(ToggleId::Hud), "hud-enabled") == 0);
}

void test_hud_hidden_when_disabled() {
	Cfg c;
	c.hud_enabled = false;
	CHECK(hud_lines(HudSnapshot{}, c).empty());
}

void test_hud_lines_content() {
	Cfg c;
	HudSnapshot s;
	s.mode = Mode::Wave;
	s.holding = true;
	s.reason = "orb-buffer";
	s.orb_present = true;
	s.orb_tta = 3;
	s.orb_ring = true;

	std::vector<std::string> lines = hud_lines(s, c);
	CHECK(lines.size() == 3);
	CHECK(lines[0] == "wave: HOLD");
	CHECK(lines[1] == "last: orb-buffer");
	CHECK(lines[2] == "orb: tta=3 ring");

	s.mode = Mode::Ship;
	s.holding = false;
	s.reason = "";
	s.orb_present = false;
	s.orb_ring = false;
	lines = hud_lines(s, c);
	CHECK(lines.size() == 3);
	CHECK(lines[0] == "ship: release");
	CHECK(lines[1] == "last: -");
	CHECK(lines[2] == "orb: none");

	Cfg no_orb;
	no_orb.orb_enabled = false;
	lines = hud_lines(s, no_orb);
	CHECK(lines[2] == "orb: off");

	s.orb_present = true;
	s.orb_tta = -1;
	s.orb_ring = false;
	lines = hud_lines(s, c);
	CHECK(lines[2] == "orb: tta=-1 pad");
}

void test_hud_snapshot_shared_slot() {
	hud_snapshot().mode = Mode::Ship;
	CHECK(hud_snapshot().mode == Mode::Ship);
	hud_snapshot() = HudSnapshot{};
	CHECK(hud_snapshot().mode == Mode::Wave);
}

} // namespace

int main() {
	test_items_reflect_cfg();
	test_with_toggle_flips_only_target();
	test_setting_keys();
	test_hud_hidden_when_disabled();
	test_hud_lines_content();
	test_hud_snapshot_shared_slot();
	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
