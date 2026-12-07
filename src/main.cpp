#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/Popup.hpp>

#include <array>
#include <cmath>

#include <mutex>
#include <thread>
#include <vector>

using namespace geode::prelude;

namespace {
    // Discord only offers a *toggle*, so remember whether we were the ones who deafened.
    bool s_deafened = false;
    // The keys used to deafen, so undeafening still works if the setting changes meanwhile.
    std::vector<WORD> s_keys;

    // Windows virtual keys for the configured bind, modifiers first. Empty if unusable.
    std::vector<WORD> configuredKeys() {
        auto binds = Mod::get()->getSettingValue<std::vector<Keybind>>("deafen-key");
        if (binds.empty()) return {};

        auto const& bind = binds.front();
        auto key = static_cast<int>(bind.key);
        // cocos key codes match Windows virtual keys in this range
        if (key <= 0 || key > 0xFE) return {};

        std::vector<WORD> keys;
        if (bind.modifiers & KeyboardModifier::Control) keys.push_back(VK_LCONTROL);
        if (bind.modifiers & KeyboardModifier::Shift) keys.push_back(VK_LSHIFT);
        if (bind.modifiers & KeyboardModifier::Alt) keys.push_back(VK_LMENU);
        if (bind.modifiers & KeyboardModifier::Super) keys.push_back(VK_LWIN);
        keys.push_back(static_cast<WORD>(key));
        return keys;
    }

    void sendKey(WORD key, bool down) {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = key;
        input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
        input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
        SendInput(1, &input, sizeof(INPUT));
    }

    void tapNow(std::vector<WORD> const& keys) {
        static std::mutex mutex;
        std::lock_guard lock(mutex);

        for (auto key : keys) sendKey(key, true);
        // Discord can miss a press that is released instantly
        Sleep(30);
        for (auto it = keys.rbegin(); it != keys.rend(); ++it) sendKey(*it, false);
    }

    // Off the main thread so the 30ms hold never stutters the game.
    void tap(std::vector<WORD> keys) {
        std::thread([keys = std::move(keys)] { tapNow(keys); }).detach();
    }

    void deafen() {
        if (s_deafened) return;

        auto keys = configuredKeys();
        if (keys.empty()) return;

        s_keys = keys;
        s_deafened = true;
        log::info("Deafening");
        tap(std::move(keys));
    }

    void undeafen() {
        if (!s_deafened) return;

        s_deafened = false;
        log::info("Undeafening");
        tap(s_keys);
    }
}


// ---------------------------------------------------------------------------
// Settings popup, opened from the pause menu
// ---------------------------------------------------------------------------
class ScoobertPopup : public geode::Popup {
protected:
    Slider* m_slider = nullptr;
    CCLabelBMFont* m_percentLabel = nullptr;
    CCLabelBMFont* m_statusLabel = nullptr;

    static constexpr std::array<char const*, 4> kIds{
        "enabled", "practice", "startpos", "undeafen-on-pause"
    };
    static constexpr std::array<char const*, 4> kNames{
        "Enabled", "Deafen in Practice", "Deafen from StartPos", "Undeafen on Pause"
    };

    CCScale9Sprite* makePanel(float w, float h, CCPoint center) {
        auto panel = CCScale9Sprite::create("square02b_001.png");
        panel->setColor({0, 0, 0});
        panel->setOpacity(90);
        panel->setContentSize({w, h});
        panel->setPosition(center);
        m_mainLayer->addChild(panel);
        return panel;
    }

    bool init() {
        if (!Popup::init(340.f, 290.f)) return false;

        this->setTitle("Scoobert AutoDeafen");
        m_title->setScale(0.8f);

        auto mod = Mod::get();
        float const cx = 170.f;

        // --- percentage row
        float const sliderY = 213.f;
        makePanel(300.f, 58.f, {cx, sliderY});

        auto label = CCLabelBMFont::create("Deafen At", "bigFont.fnt");
        label->setScale(0.45f);
        label->setAnchorPoint({0.f, 0.5f});
        label->setPosition({28.f, sliderY + 14.f});
        m_mainLayer->addChild(label);

        auto pct = static_cast<int>(std::round(mod->getSettingValue<double>("percentage")));
        m_percentLabel = CCLabelBMFont::create(fmt::format("{}%", pct).c_str(), "goldFont.fnt");
        m_percentLabel->setScale(0.6f);
        m_percentLabel->setAnchorPoint({1.f, 0.5f});
        m_percentLabel->setPosition({312.f, sliderY + 14.f});
        m_mainLayer->addChild(m_percentLabel);

        m_slider = Slider::create(this, menu_selector(ScoobertPopup::onSlider), 0.85f);
        m_slider->setPosition({cx, sliderY - 10.f});
        m_slider->setValue((static_cast<float>(pct) - 1.f) / 98.f);
        m_mainLayer->addChild(m_slider);

        // --- toggle rows
        for (size_t i = 0; i < kIds.size(); ++i) {
            float y = 167.f - static_cast<float>(i) * 35.f;
            makePanel(300.f, 30.f, {cx, y});

            auto name = CCLabelBMFont::create(kNames[i], "bigFont.fnt");
            name->setScale(0.42f);
            name->setAnchorPoint({0.f, 0.5f});
            name->setPosition({28.f, y});
            m_mainLayer->addChild(name);

            auto toggler = CCMenuItemToggler::createWithStandardSprites(
                this, menu_selector(ScoobertPopup::onToggle), 0.6f
            );
            toggler->setTag(static_cast<int>(i));
            toggler->toggle(mod->getSettingValue<bool>(kIds[i]));
            toggler->setPosition(m_buttonMenu->convertToNodeSpace(
                m_mainLayer->convertToWorldSpace({312.f - 12.f, y})
            ));
            m_buttonMenu->addChild(toggler);
        }

        // --- footer: status + key button
        m_statusLabel = CCLabelBMFont::create("", "bigFont.fnt");
        m_statusLabel->setScale(0.4f);
        m_statusLabel->setAnchorPoint({0.f, 0.5f});
        m_statusLabel->setPosition({24.f, 24.f});
        m_mainLayer->addChild(m_statusLabel);

        auto keyBtn = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Change Key", "goldFont.fnt", "GJ_button_01.png", 0.7f),
            this, menu_selector(ScoobertPopup::onKey)
        );
        keyBtn->setPosition(m_buttonMenu->convertToNodeSpace(
            m_mainLayer->convertToWorldSpace({262.f, 24.f})
        ));
        m_buttonMenu->addChild(keyBtn);

        this->schedule(schedule_selector(ScoobertPopup::refresh), 0.1f);
        this->refresh(0.f);
        return true;
    }

    void refresh(float) {
        bool on = Mod::get()->getSettingValue<bool>("enabled");
        if (s_deafened) {
            m_statusLabel->setString("Deafened");
            m_statusLabel->setColor({255, 90, 90});
        } else if (on) {
            m_statusLabel->setString("Armed");
            m_statusLabel->setColor({90, 255, 120});
        } else {
            m_statusLabel->setString("Disabled");
            m_statusLabel->setColor({160, 160, 160});
        }
    }

    void onSlider(CCObject* sender) {
        auto value = static_cast<SliderThumb*>(sender)->getValue();
        auto pct = std::clamp(static_cast<int>(std::round(1.f + value * 98.f)), 1, 99);
        Mod::get()->setSettingValue<double>("percentage", static_cast<double>(pct));
        m_percentLabel->setString(fmt::format("{}%", pct).c_str());
    }

    void onToggle(CCObject* sender) {
        auto toggler = static_cast<CCMenuItemToggler*>(sender);
        // the callback fires before the toggler flips its own state
        bool now = !toggler->isToggled();
        auto id = kIds[toggler->getTag()];
        Mod::get()->setSettingValue<bool>(id, now);
        if (std::string_view(id) == "enabled" && !now) undeafen();
    }

    void onKey(CCObject*) {
        openSettingsPopup(Mod::get(), false);
    }

public:
    static ScoobertPopup* create() {
        auto ret = new ScoobertPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// Adds a compact Dracula-themed button to the pause menu.
class $modify(ScoobertPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        CCSprite* dracula = CCSprite::create("dracula.svg");
        if (!dracula) {
            // Fallback for game builds that do not load SVG sprites directly.
            dracula = CCSprite::create();
            auto label = CCLabelBMFont::create("D", "bigFont.fnt");
            label->setColor({255, 75, 105});
            dracula->addChild(label);
        }
        auto sprite = CircleButtonSprite::create(dracula, CircleBaseColor::Green, CircleBaseSize::Medium);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(ScoobertPauseLayer::onScoobertDeafen)
        );
        button->setID("autodeafen-button"_spr);
        // Leave breathing room around adjacent pause-menu buttons.
        button->setScale(0.78f);

        if (auto menu = this->getChildByID("left-button-menu")) {
            menu->addChild(button);
            menu->updateLayout();
        } else {
            // layout ids missing: make our own menu on the left edge
            auto winSize = CCDirector::get()->getWinSize();
            auto fallbackMenu = CCMenu::create();
            fallbackMenu->setPosition({30.f, winSize.height / 2.f});
            button->setPosition({0.f, 0.f});
            fallbackMenu->addChild(button);
            this->addChild(fallbackMenu);
        }
    }

    void onScoobertDeafen(CCObject*) {
        ScoobertPopup::create()->show();
    }
};

class $modify(AutoDeafenPlayLayer, PlayLayer) {
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);

        if (s_deafened || m_isPaused || m_hasCompletedLevel) return;
        if (m_level->isPlatformer()) return;
        if (!m_player1 || m_player1->m_isDead) return;

        auto mod = Mod::get();
        if (!mod->getSettingValue<bool>("enabled")) return;
        if (m_isPracticeMode && !mod->getSettingValue<bool>("practice")) return;
        if (m_isTestMode && !mod->getSettingValue<bool>("startpos")) return;

        if (this->getCurrentPercent() >= mod->getSettingValue<double>("percentage")) {
            deafen();
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);

        // also called for hits that don't kill (noclip, the anticheat spike)
        if (m_player1 && m_player1->m_isDead) undeafen();
    }

    void resetLevel() {
        undeafen();
        PlayLayer::resetLevel();
    }

    void levelComplete() {
        undeafen();
        PlayLayer::levelComplete();
    }

    void pauseGame(bool unfocused) {
        // postUpdate deafens again after unpausing
        if (Mod::get()->getSettingValue<bool>("undeafen-on-pause")) undeafen();
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        undeafen();
        PlayLayer::onQuit();
    }
};

// Closing the game mid-run must not leave you deafened.
$on_game(Exiting) {
    if (!s_deafened) return;
    s_deafened = false;
    tapNow(s_keys);
}
