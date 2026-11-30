// Geode hook layer: adapts Geometry Dash state into sb::View, applies
// sb::Decision as real clicks. Requires the Geode SDK to compile
// (not built by the off-platform test target).
#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>

#include <cmath>

#include "engine.hpp"
#include "menu_model.hpp"

using namespace geode::prelude;

namespace {

sb::Cfg load_cfg() {
	sb::Cfg c;
	auto* mod = Mod::get();
	c.wave_enabled = mod->getSettingValue<bool>("wave-enabled");
	c.wave_delay = static_cast<int>(mod->getSettingValue<int64_t>("wave-delay"));
	c.wave_look = static_cast<int>(mod->getSettingValue<int64_t>("wave-look"));
	c.ship_enabled = mod->getSettingValue<bool>("ship-enabled");
	c.ship_delay = static_cast<int>(mod->getSettingValue<int64_t>("ship-delay"));
	c.ship_look = static_cast<int>(mod->getSettingValue<int64_t>("ship-look"));
	c.orb_enabled = mod->getSettingValue<bool>("orb-enabled");
	c.orb_delay = static_cast<int>(mod->getSettingValue<int64_t>("orb-delay"));
	c.orb_lookahead = static_cast<int>(mod->getSettingValue<int64_t>("orb-lookahead"));
	c.hud_enabled = mod->getSettingValue<bool>("hud-enabled");
	return c;
}

sb::InputLane& lane() {
	static sb::InputLane lane;
	return lane;
}

std::uint64_t& step_counter() {
	static std::uint64_t step = 0;
	return step;
}

// Straight-flight y estimate: GD exposes no corridor center in game state,
// so track the player's y with a slow EMA while velocity is near zero and
// freeze it while maneuvering. Re-seeded on death and on the first step of
// an attempt so the estimate cannot carry stale values across attempts.
float& corridor_estimate() {
	static float y = 0.f;
	return y;
}

constexpr float kDriftV = 0.5f;
constexpr float kEmaWeight = 0.1f;

} // namespace

// Combined lane runs once per physics step from the shared base layer.
class $modify(SBCombinedBase, GJBaseGameLayer) {
	void postUpdate(float dt) {
		SBCombinedBase::postUpdate(dt);

		if (m_gameState.m_isDead) {
			step_counter() = 0;
			lane().reset();
			corridor_estimate() = m_player1->getPositionY();
			return;
		}
		const bool first_step = step_counter() == 0;
		++step_counter();

		const sb::Cfg cfg = load_cfg();
		sb::View view;
		PlayerObject* p1 = m_player1;
		view.mode = m_gameState.m_currentMode == GJGameMode::Wave ? sb::Mode::Wave : sb::Mode::Ship;
		view.player_y = p1->getPositionY();
		view.vy = p1->m_yVelocity;
		view.on_ground = p1->m_isOnGround;
		float& corr = corridor_estimate();
		if (first_step) {
			corr = view.player_y;
		} else if (std::fabs(view.vy) <= kDriftV) {
			corr += kEmaWeight * (view.player_y - corr);
		}
		view.corridor_center = corr;

		// Nearest unactivated orb/pad becomes the single candidate; tta is
		// approximated from x distance over x speed. The pure core owns all
		// decisions from here. Skipped entirely when orb buffering is off.
		GameObject* nearest = nullptr;
		float best_dx = 1e9f;
		if (cfg.orb_enabled) {
			for (auto* obj : CCArrayExt<GameObject*>(m_objects)) {
				if (obj->m_hasBeenActivated || !obj->m_isOrbLike) {
					continue;
				}
				const float dx = obj->getPositionX() - p1->getPositionX();
				if (dx >= 0.f && dx < best_dx) {
					best_dx = dx;
					nearest = obj;
				}
			}
		}
		if (nearest) {
			sb::Orb orb;
			orb.dy = nearest->getPositionY() - p1->getPositionY();
			orb.tta = static_cast<int>(best_dx / std::max(1.f, m_gameState.m_playerSpeedX));
			orb.ring = nearest->m_isRing;
			view.orbs.push_back(orb);
		}

		const sb::Decision d = lane().on_step(step_counter(), view, cfg);

		sb::HudSnapshot& snap = sb::hud_snapshot();
		snap.mode = view.mode;
		snap.holding = d.hold;
		snap.reason = d.reason;
		if (!view.orbs.empty()) {
			snap.orb_present = true;
			snap.orb_tta = view.orbs.front().tta;
			snap.orb_ring = view.orbs.front().ring;
		} else {
			snap.orb_present = false;
			snap.orb_tta = -2;
			snap.orb_ring = false;
		}

		if (d.reason == std::string_view("idle")) {
			return;
		}
		if (d.hold != p1->m_isHolding) {
			if (d.hold) {
				p1->pressButton(PlayerButton::Jump);
			} else {
				p1->releaseButton(PlayerButton::Jump);
			}
		}
	}
};
