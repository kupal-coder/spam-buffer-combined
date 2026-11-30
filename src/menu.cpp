// Geode menu/HUD layer: renders sb::MenuModel as an in-game overlay with
// feature toggle buttons bound to mod settings, plus a live status readout
// fed by sb::hud_snapshot(). Requires the Geode SDK to compile (not built
// by the off-platform test targets).
#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/binding/CCMenuItemSpriteExtra.hpp>

#include <string>
#include <vector>

#include "menu_model.hpp"

using namespace geode::prelude;

namespace {

constexpr float kLeftX = 12.f;
constexpr float kTopY = 210.f;
constexpr float kRowStep = 26.f;
constexpr float kLabelScale = 0.45f;
constexpr int kHudZOrder = 1000;
constexpr int kMenuTag = 0x53424D4C; // 'SBML', scene-child lookup key

sb::Cfg current_cfg() {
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

class SBMenuLayer : public cocos2d::CCLayer {
public:
	static SBMenuLayer* create() {
		auto* ret = new SBMenuLayer();
		if (ret->init()) {
			ret->autorelease();
			return ret;
		}
		delete ret;
		return nullptr;
	}

	void refresh() {
		if (!m_status) {
			return;
		}
		std::string text;
		for (const std::string& line : sb::hud_lines(sb::hud_snapshot(), current_cfg())) {
			if (!text.empty()) {
				text += "\n";
			}
			text += line;
		}
		m_status->setString(text.c_str());
	}

protected:
	bool init() override {
		if (!cocos2d::CCLayer::init()) {
			return false;
		}

		m_menu = cocos2d::CCMenu::create();
		m_menu->setPosition({0.f, 0.f});
		this->addChild(m_menu);

		m_status = cocos2d::CCLabelBMFont::create("", "chatFont.fnt");
		m_status->setAnchorPoint({0.f, 1.f});
		m_status->setScale(kLabelScale);
		m_status->setPosition({kLeftX, kTopY - kRowStep * 4.f - 8.f});
		this->addChild(m_status);

		this->rebuild();
		return true;
	}

private:
	void rebuild() {
		m_menu->removeAllChildren();
		float y = kTopY;
		for (const sb::MenuItem& item : sb::menu_items(current_cfg())) {
			const std::string text = std::string(item.on ? "[x] " : "[ ] ") + item.label;
			auto* label = cocos2d::CCLabelBMFont::create(text.c_str(), "chatFont.fnt");
			label->setAnchorPoint({0.f, 0.5f});
			label->setScale(kLabelScale);
			auto* button = cocos2d::CCMenuItemSpriteExtra::create(
				label, this, menu_selector(SBMenuLayer::on_toggle));
			button->setTag(static_cast<int>(item.id) + 1); // 0 is the container tag
			button->setPosition({kLeftX, y});
			m_menu->addChild(button);
			y -= kRowStep;
		}
		this->refresh();
	}

	void on_toggle(cocos2d::CCObject* sender) {
		const auto id = static_cast<sb::ToggleId>(static_cast<int>(sender->getTag()));
		auto* mod = Mod::get();
		const char* key = sb::setting_key(id);
		mod->setSettingValue<bool>(key, !mod->getSettingValue<bool>(key));
		this->rebuild();
	}

	cocos2d::CCMenu* m_menu = nullptr;
	cocos2d::CCLabelBMFont* m_status = nullptr;
};

// The scene owns and destroys the overlay on scene changes, so the layer is
// always looked up from the live scene instead of cached in a static pointer.
SBMenuLayer* find_hud_layer(cocos2d::CCScene* scene) {
	return static_cast<SBMenuLayer*>(scene->getChildByTag(kMenuTag));
}

} // namespace

// Menu lifecycle: attach to the running scene while hud-enabled is on,
// detach when off, refresh the status text each physics step.
// (postUpdate is inline in 2.2091 bindings and cannot be hooked.)
class $modify(SBMenuBase, GJBaseGameLayer) {
	void step(float dt) {
		GJBaseGameLayer::step(dt);

		auto* scene = cocos2d::CCScene::get();
		if (!scene) {
			return;
		}
		SBMenuLayer* layer = find_hud_layer(scene);
		if (!Mod::get()->getSettingValue<bool>("hud-enabled")) {
			if (layer) {
				layer->removeFromParent();
			}
			return;
		}
		if (!layer) {
			layer = SBMenuLayer::create();
			if (!layer) {
				return;
			}
			layer->setTag(kMenuTag);
			scene->addChild(layer, kHudZOrder);
		}
		layer->refresh();
	}
};
