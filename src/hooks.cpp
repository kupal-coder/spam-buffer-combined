// Geode hook layer: adapts Geometry Dash state into sb::View, applies
// sb::Decision as real clicks. Requires the Geode SDK to compile (not built
// by the off-platform test target).
#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/binding/PlayLayer.hpp>

#include <algorithm>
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
	c.fp_enabled = mod->getSettingValue<bool>("fp-enabled");
	c.fp_cps = static_cast<int>(mod->getSettingValue<int64_t>("fp-cps"));
	c.fp_slower_cps = static_cast<int>(mod->getSettingValue<int64_t>("fp-slower-cps"));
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

bool is_ring_type(GameObjectType type) {
	switch (type) {
		case GameObjectType::YellowJumpRing:
		case GameObjectType::PinkJumpRing:
		case GameObjectType::GravityRing:
		case GameObjectType::GreenRing:
		case GameObjectType::DropRing:
		case GameObjectType::RedJumpRing:
		case GameObjectType::CustomRing:
		case GameObjectType::DashRing:
		case GameObjectType::GravityDashRing:
			return true;
		default:
			return false;
	}
}

bool is_orb_type(GameObjectType type) {
	switch (type) {
		case GameObjectType::YellowJumpPad:
		case GameObjectType::PinkJumpPad:
		case GameObjectType::GravityPad:
		case GameObjectType::RedJumpPad:
		case GameObjectType::SpiderPad:
			return true;
		default:
			return is_ring_type(type);
	}
}

} // namespace

// Per-physics-step hook: PlayLayer::postUpdate runs once per physics tick.
// (GJBaseGameLayer::postUpdate is inline in 2.2091 bindings and cannot be
// hooked, and GJBaseGameLayer has no hookable step function.)
class $modify(SBCombinedBase, PlayLayer) {
	void postUpdate(float dt) {
		PlayLayer::postUpdate(dt);

		PlayerObject* p1 = m_player1;
		if (!p1) {
			return;
		}
		const sb::Cfg cfg = load_cfg();
		if (p1->m_isDead) {
			step_counter() = 0;
			lane().reset();
			corridor_estimate() = p1->getPositionY();
			return;
		}
		// The lane decides in wave (dart), ship, and FP mode; stay silent
		// elsewhere unless FP is enabled, which runs in every game mode.
		const bool is_wave = p1->m_isDart;
		const bool is_ship = p1->m_isShip;
		if (!cfg.fp_enabled && !is_wave && !is_ship) {
			return;
		}
		const bool first_step = step_counter() == 0;
		++step_counter();

		sb::View view;
		view.mode = cfg.fp_enabled ? sb::Mode::Fp : (is_wave ? sb::Mode::Wave : sb::Mode::Ship);
		view.player_y = p1->getPositionY();
		view.vy = static_cast<float>(p1->m_yVelocity);
		view.wave_rate = std::fabs(view.vy);
		view.frame_time = dt;
		view.on_ground = p1->m_isOnGround;
		float& corr = corridor_estimate();
		if (first_step) {
			corr = view.player_y;
		} else if (std::fabs(view.vy) <= kDriftV) {
			corr += kEmaWeight * (view.player_y - corr);
		}
		view.corridor_center = corr;

		// Nearest unactivated orb/pad becomes the single candidate; tta is
		// approximated from x distance over player speed. The pure core owns
		// all decisions from here. Skipped when orb buffering is off.
		GameObject* nearest = nullptr;
		float best_dx = 1e9f;
		if (cfg.orb_enabled) {
			const float px = p1->getPositionX();
			for (auto* obj : CCArrayExt<GameObject*>(m_objects)) {
				if (obj->m_isActivated || !is_orb_type(obj->m_objectType)) {
					continue;
				}
				const float dx = obj->getPositionX() - px;
				if (dx >= 0.f && dx < best_dx) {
					best_dx = dx;
					nearest = obj;
				}
			}
		}
		if (nearest) {
			sb::Orb orb;
			orb.dy = nearest->getPositionY() - p1->getPositionY();
			orb.tta = static_cast<int>(best_dx / std::max(1.f, p1->m_playerSpeed));
			orb.ring = is_ring_type(nearest->m_objectType);
			view.orbs.push_back(orb);
		}

		const sb::Decision d = lane().on_step(step_counter(), view, cfg);

		sb::HudSnapshot& snap = sb::hud_snapshot();
		snap.mode = view.mode;
		snap.holding = d.hold;
		snap.reason = d.reason;
		snap.state = d.state;
		snap.slope = d.slope;
		snap.cps = view.mode == sb::Mode::Fp
			             ? (std::fabs(view.player_y - view.corridor_center)
				                    > static_cast<float>(cfg.wave_look) * 0.5f && cfg.fp_slower_cps > 0
				                ? cfg.fp_slower_cps
				                : cfg.fp_cps)
			             : 0;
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
		const bool holding = p1->buttonDown(PlayerButton::Jump);
		if (d.hold != holding) {
			if (d.hold) {
				p1->pushButton(PlayerButton::Jump);
			} else {
				p1->releaseButton(PlayerButton::Jump);
			}
		}
	}
};
