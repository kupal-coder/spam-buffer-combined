// Geode hook layer: adapts Geometry Dash state into sb::View, applies
// sb::Decision as real clicks. Requires the Geode SDK to compile
// (not built by the off-platform test target).
#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>

#include "engine.hpp"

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

} // namespace

// Combined lane runs once per physics step from the shared base layer.
class $modify(SBCombinedBase, GJBaseGameLayer) {
	void postUpdate(float dt) {
		SBCombinedBase::postUpdate(dt);

		if (m_gameState.m_isDead) {
			step_counter() = 0;
			lane().reset();
			return;
		}
		++step_counter();

		const sb::Cfg cfg = load_cfg();
		sb::View view;
		PlayerObject* p1 = m_player1;
		view.mode = m_gameState.m_currentMode == GJGameMode::Wave ? sb::Mode::Wave : sb::Mode::Ship;
		view.player_y = p1->getPositionY();
		view.corridor_center = p1->getPositionY(); // refined by trajectory pass in later revisions
		view.vy = p1->m_yVelocity;
		view.on_ground = p1->m_isOnGround;

		// Nearest unactivated orb/pad becomes the single candidate; tta is
		// approximated from x distance over x speed. The pure core owns all
		// decisions from here.
		GameObject* nearest = nullptr;
		float best_dx = 1e9f;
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
		if (nearest) {
			sb::Orb orb;
			orb.dy = nearest->getPositionY() - p1->getPositionY();
			orb.tta = static_cast<int>(best_dx / std::max(1.f, m_gameState.m_playerSpeedX));
			orb.ring = nearest->m_isRing;
			view.orbs.push_back(orb);
		}

		const sb::Decision d = lane().on_step(step_counter(), view, cfg);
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
