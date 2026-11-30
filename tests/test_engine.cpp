#include "engine.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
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

Decision step(InputLane& lane, std::uint64_t s, Mode m, float y, float cy,
              float vy, std::vector<Orb> orbs, const Cfg& cfg) {
	View v;
	v.mode = m;
	v.player_y = y;
	v.corridor_center = cy;
	v.vy = vy;
	v.orbs = std::move(orbs);
	return lane.on_step(s, v, cfg);
}

void test_orb_selection() {
	Cfg c; // lookahead 4, delay 0
	View v;
	v.orbs = {{0.f, 6, true}, {1.f, 2, true}};
	CHECK(select_orb(v, c) == 1); // closer arrival wins over farther

	v.orbs = {{0.f, 5, true}};
	CHECK(select_orb(v, c) == -1); // outside lookahead

	v.orbs = {{0.f, 4, true}};
	CHECK(select_orb(v, c) == 0); // at the lookahead edge

	Cfg delayed;
	delayed.orb_delay = 2;
	v.orbs = {{0.f, 6, true}};
	CHECK(select_orb(v, delayed) == 0);  // tta - delay = 4 <= lookahead 4
	CHECK(select_orb(v, c) == -1);

	// Passed rings stay selectable (rescue); pads get a one-frame grace only.
	v.orbs = {{0.f, -1, true}};
	CHECK(select_orb(v, c) == 0);
	v.orbs = {{0.f, -1, false}};
	CHECK(select_orb(v, c) == 0);
	v.orbs = {{0.f, -2, false}};
	CHECK(select_orb(v, c) == -1);
	v.orbs = {{0.f, -1, false}, {1.f, 0, false}};
	CHECK(select_orb(v, c) == 0); // tta -1 is the closer arrival

	Cfg off;
	off.orb_enabled = false;
	v.orbs = {{0.f, 0, true}};
	CHECK(select_orb(v, off) == -1);
}

void test_orb_priority_over_modes() {
	Cfg c;
	InputLane lane;
	const Decision d = step(lane, 1, Mode::Wave, 0.f, 0.f, 0.f, {{0.f, 0, true}}, c);
	CHECK(d.hold);
	CHECK(std::strcmp(d.reason, "orb-buffer") == 0);
}

void test_orb_tap_releases_next_frame() {
	Cfg c;
	InputLane lane;
	const Decision press = step(lane, 1, Mode::Wave, 0.f, 0.f, 0.f, {{0.f, 0, true}}, c);
	CHECK(press.hold);
	const Decision release = step(lane, 2, Mode::Wave, 0.f, 0.f, 0.f, {}, c);
	CHECK(!release.hold);
	CHECK(std::strcmp(release.reason, "orb-release") == 0);
}

void test_orb_rescue_and_rearm() {
	Cfg c;
	InputLane lane;
	const Decision late = step(lane, 1, Mode::Ship, 0.f, 0.f, 0.f, {{0.f, -1, true}}, c);
	CHECK(late.hold);
	CHECK(std::strcmp(late.reason, "orb-rescue") == 0);

	const Decision release = step(lane, 2, Mode::Ship, 0.f, 0.f, 0.f, {{0.f, -1, true}}, c);
	CHECK(!release.hold);
	CHECK(std::strcmp(release.reason, "orb-release") == 0);

	// A fresh orb (tta greater than the one acted on) re-arms the window.
	const Decision now = step(lane, 3, Mode::Ship, 0.f, 0.f, -1.f, {{0.f, 0, true}}, c);
	CHECK(now.hold);
	CHECK(std::strcmp(now.reason, "orb-buffer") == 0);
}

void test_wave_straight_line() {
	Cfg c; // delay 0 -> alternate every frame
	InputLane lane;
	bool last = false;
	for (std::uint64_t s = 1; s <= 10; ++s) {
		const Decision d = step(lane, s, Mode::Wave, 0.f, 0.f, 0.f, {}, c);
		if (s > 1) {
			CHECK(d.hold != last);
		}
		CHECK(std::strcmp(d.reason, "wave") == 0);
		last = d.hold;
	}
}

void test_wave_outside_corridor_presses_toward_center() {
	Cfg c;
	InputLane lane;
	const Decision below = step(lane, 1, Mode::Wave, -5.f, 0.f, 0.f, {}, c);
	CHECK(below.hold); // below center -> climb
	const Decision above = step(lane, 2, Mode::Wave, 5.f, 0.f, 0.f, {}, c);
	CHECK(!above.hold); // above center -> dive
}

void test_wave_cadence_delay() {
	Cfg c;
	c.wave_delay = 3; // cadence = 4 frames between flips
	InputLane lane;
	CHECK(!step(lane, 1, Mode::Wave, 0.f, 0.f, 0.f, {}, c).hold);
	CHECK(!step(lane, 3, Mode::Wave, 0.f, 0.f, 0.f, {}, c).hold);
	CHECK(step(lane, 4, Mode::Wave, 0.f, 0.f, 0.f, {}, c).hold);
	CHECK(step(lane, 5, Mode::Wave, 0.f, 0.f, 0.f, {}, c).hold);
	CHECK(!step(lane, 8, Mode::Wave, 0.f, 0.f, 0.f, {}, c).hold);
}

void test_ship_stabilization() {
	Cfg c;
	c.ship_delay = 0;
	InputLane lane;
	Decision d = step(lane, 1, Mode::Ship, 0.f, 0.f, -3.f, {}, c);
	CHECK(d.hold); // falling -> hold immediately (no gap suppression on first flip)
	CHECK(std::strcmp(d.reason, "ship") == 0);
	d = step(lane, 2, Mode::Ship, 0.f, 0.f, 3.f, {}, c);
	CHECK(!d.hold); // rising -> release (delay 0 -> gap 1, elapsed)
	d = step(lane, 3, Mode::Ship, 0.f, 0.f, 0.f, {}, c);
	CHECK(!d.hold); // drift inside corridor: keep last state
}

void test_ship_delay_respects_gap() {
	Cfg c;
	c.ship_delay = 5;
	InputLane lane;
	CHECK(step(lane, 1, Mode::Ship, 0.f, 0.f, -3.f, {}, c).hold);
	CHECK(step(lane, 2, Mode::Ship, 0.f, 0.f, 3.f, {}, c).hold); // gap not elapsed
	CHECK(!step(lane, 7, Mode::Ship, 0.f, 0.f, 3.f, {}, c).hold); // 7-1 >= 6
}

void test_disabled_modes_idle() {
	Cfg c;
	c.wave_enabled = false;
	c.ship_enabled = false;
	c.orb_enabled = false;
	InputLane lane;
	const Decision w = step(lane, 1, Mode::Wave, 0.f, 0.f, 0.f, {}, c);
	CHECK(!w.hold && std::strcmp(w.reason, "idle") == 0);
	const Decision s = step(lane, 1, Mode::Ship, 0.f, 0.f, 0.f, {}, c);
	CHECK(!s.hold && std::strcmp(s.reason, "idle") == 0);
}

void test_per_feature_disable() {
	Cfg wave_only;
	wave_only.ship_enabled = false;
	wave_only.orb_enabled = false;
	InputLane lane1;
	// Ship mode disabled while wave mode is on: the ship branch goes idle.
	const Decision w = step(lane1, 1, Mode::Ship, 0.f, 0.f, 0.f, {}, wave_only);
	CHECK(!w.hold && std::strcmp(w.reason, "idle") == 0);

	Cfg ship_only;
	ship_only.wave_enabled = false;
	ship_only.orb_enabled = false;
	InputLane lane2;
	const Decision s = step(lane2, 1, Mode::Ship, 0.f, 0.f, -3.f, {}, ship_only);
	CHECK(s.hold && std::strcmp(s.reason, "ship") == 0);

	Cfg no_orb;
	no_orb.orb_enabled = false;
	InputLane lane3;
	// Orb feature off: present orb is ignored, the mode branch decides instead.
	const Decision d = step(lane3, 1, Mode::Wave, 0.f, 0.f, 0.f, {{0.f, 0, true}}, no_orb);
	CHECK(d.hold && std::strcmp(d.reason, "wave") == 0);
}

void test_reset() {
	Cfg c;
	InputLane lane;
	(void)step(lane, 1, Mode::Wave, 0.f, 0.f, 0.f, {}, c);
	lane.reset();
	const Decision d = step(lane, 1, Mode::Wave, 0.f, 0.f, 0.f, {}, c);
	CHECK(d.hold); // fresh lane starts spamming immediately inside the corridor
}

} // namespace

// Scenario trace for the Python reference model: prints the world inputs each
// step so the reference re-decides from identical data (no RNG coupling).
// Orb presence: tta >= -1 present (>=0 upcoming, -1 just passed); tta <= -2
// absent until the next spawn.
int run_scenario_trace(unsigned seed, int steps) {
	std::mt19937 rng(seed);
	std::uniform_real_distribution<float> uni(-1.f, 1.f);
	std::uniform_int_distribution<int> coin(0, 1);

	Cfg cfg;
	InputLane lane;
	float y = 0.f, center = 0.f, vy = 0.f;
	Mode mode = coin(rng) ? Mode::Wave : Mode::Ship;
	int orb_tta = -1;
	bool orb_ring = true;

	for (int s = 1; s <= steps; ++s) {
		if (s % 7 == 0) {
			mode = coin(rng) ? Mode::Wave : Mode::Ship;
		}
		if (orb_tta < -2 || (orb_tta < 0 && coin(rng) == 1)) {
			orb_tta = 3 + coin(rng) * 3;
			orb_ring = coin(rng) == 1;
		}
		vy += (mode == Mode::Ship ? 0.2f : 0.4f) * uni(rng);
		y += vy * 0.5f;

		View v;
		v.mode = mode;
		v.player_y = y;
		v.corridor_center = center;
		v.vy = vy;
		if (orb_tta >= -1) {
			v.orbs.push_back({0.f, orb_tta, orb_ring});
		}

		const Decision d = lane.on_step(static_cast<std::uint64_t>(s), v, cfg);

		std::printf("%d %s %.6f %.6f %d %d %d %s\n",
		            s, mode == Mode::Wave ? "wave" : "ship", y, vy,
		            orb_tta, orb_ring ? 1 : 0, d.hold ? 1 : 0, d.reason);
		--orb_tta;
	}
	return 0;
}

int main(int argc, char** argv) {
	if (argc == 4 && std::strcmp(argv[1], "--trace") == 0) {
		return run_scenario_trace(static_cast<unsigned>(std::atoi(argv[2])), std::atoi(argv[3]));
	}

	test_orb_selection();
	test_orb_priority_over_modes();
	test_orb_tap_releases_next_frame();
	test_orb_rescue_and_rearm();
	test_wave_straight_line();
	test_wave_outside_corridor_presses_toward_center();
	test_wave_cadence_delay();
	test_ship_stabilization();
	test_ship_delay_respects_gap();
	test_disabled_modes_idle();
	test_per_feature_disable();
	test_reset();

	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
