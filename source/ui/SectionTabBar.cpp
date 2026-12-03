#include "SectionTabBar.hpp"
#include "HubComponents.hpp"
#include "ThemeManager.hpp"
#include "homebrew/HomebrewGlue.hpp"
#include "style/UiTokens.hpp"

namespace ui {

SectionTabBar::SectionTabBar(SectionTab activeTab,
                             std::function<void(SectionTab)> onSwitch)
    : activeTab_(activeTab), onSwitch_(std::move(onSwitch)) {
    this->setAxis(brls::Axis::ROW);
    this->setAlignItems(brls::AlignItems::CENTER);
    this->setHeight(38.0f);
    this->setFocusable(false);

    rebuild();
}

void SectionTabBar::setActiveTab(SectionTab tab) {
    if (activeTab_ == tab) return;
    activeTab_ = tab;
    rebuild();
}

void SectionTabBar::setHomebrewUpdatesCount(int count) {
    if (homebrewUpdates_ == count) return;
    homebrewUpdates_ = count;
    rebuild();
}

void SectionTabBar::refreshTheme() {
    rebuild();
}

void SectionTabBar::rebuild() {
    this->clearViews();

    const auto accent = ThemeManager::instance().getAccentColor();
    const auto cardBg = ThemeManager::instance().getCardBgColor();
    const auto cardBorder = ThemeManager::instance().getCardBorderColor();
    const auto textSec = style::textSecondary();

    auto triggerTab = [this](SectionTab target) {
        if (target == activeTab_) return;
        if (onSwitch_) {
            onSwitch_(target);
            return;
        }
        if (target == SectionTab::Homebrew) hb::showHomebrewSection();
        else if (target == SectionTab::Retro) hb::showRetroSection();
        else hb::showPcSection();
    };

    // 1. [L] bumper glyph
    auto* hintL = new brls::Label();
    hintL->setText(brls::Hint::getKeyIcon(brls::ControllerButton::BUTTON_LB));
    hintL->setFontSize(18.0f);
    hintL->setMarginRight(8.0f);
    hintL->setFocusable(false);
    hintL->setTextColor(activeTab_ != SectionTab::Retro ? style::textPrimary() : textSec);
    if (activeTab_ == SectionTab::PcGames) {
        hintL->addGestureRecognizer(new brls::TapGestureRecognizer(hintL, [triggerTab] {
            triggerTab(SectionTab::Retro);
        }));
    } else if (activeTab_ == SectionTab::Homebrew) {
        hintL->addGestureRecognizer(new brls::TapGestureRecognizer(hintL, [triggerTab] {
            triggerTab(SectionTab::PcGames);
        }));
    }
    this->addView(hintL);

    // 2. Pill container
    auto* pillBox = new brls::Box();
    pillBox->setAxis(brls::Axis::ROW);
    pillBox->setAlignItems(brls::AlignItems::CENTER);
    pillBox->setHeight(38.0f);
    pillBox->setCornerRadius(19.0f);
    pillBox->setBackgroundColor(cardBg);
    pillBox->setBorderThickness(1.0f);
    pillBox->setBorderColor(cardBorder);
    pillBox->setPadding(3.0f, 3.0f, 3.0f, 3.0f);
    pillBox->setFocusable(false);

    auto addTabPill = [&](SectionTab tab, const std::string& labelText, int badgeCount) {
        const bool active = (activeTab_ == tab);
        auto* tabBox = new brls::Box();
        tabBox->setAxis(brls::Axis::ROW);
        tabBox->setHeight(32.0f);
        tabBox->setCornerRadius(16.0f);
        tabBox->setPadding(0.0f, 16.0f, 0.0f, 16.0f);
        tabBox->setAlignItems(brls::AlignItems::CENTER);
        tabBox->setJustifyContent(brls::JustifyContent::CENTER);
        tabBox->setFocusable(false);

        auto* lbl = new brls::Label();
        lbl->setFontSize(16.0f);
        lbl->setSingleLine(true);
        lbl->setIsWrapping(false);
        lbl->setMaxLines(1);
        lbl->setAutoAnimate(false);
        lbl->setText(labelText);
        tabBox->addView(lbl);

        if (badgeCount > 0) {
            auto* dot = new brls::Box();
            dot->setCornerRadius(8.0f);
            dot->setPadding(1.0f, 6.0f, 1.0f, 6.0f);
            dot->setMarginLeft(7.0f);
            dot->setAlignItems(brls::AlignItems::CENTER);
            dot->setJustifyContent(brls::JustifyContent::CENTER);
            NVGcolor badgeBg = active ? hubWithAlpha(hubTextOn(accent), 46) : nvgRGB(214, 120, 0);
            NVGcolor badgeFg = active ? hubTextOn(accent) : nvgRGB(255, 255, 255);
            dot->setBackgroundColor(badgeBg);

            auto* bLbl = new brls::Label();
            bLbl->setFontSize(12.0f);
            bLbl->setSingleLine(true);
            bLbl->setIsWrapping(false);
            bLbl->setMaxLines(1);
            bLbl->setAutoAnimate(false);
            bLbl->setTextColor(badgeFg);
            bLbl->setText("↑" + std::to_string(badgeCount));
            dot->addView(bLbl);
            tabBox->addView(dot);
        }

        if (active) {
            tabBox->setBackgroundColor(accent);
            lbl->setTextColor(hubTextOn(accent));
        } else {
            tabBox->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
            lbl->setTextColor(textSec);
            tabBox->addGestureRecognizer(new brls::TapGestureRecognizer(tabBox, [triggerTab, tab] {
                triggerTab(tab);
            }));
        }
        pillBox->addView(tabBox);
    };

    addTabPill(SectionTab::Retro, brls::getStr("app/homebrew/tab_retro"), 0);
    addTabPill(SectionTab::PcGames, brls::getStr("app/homebrew/tab_pc"), 0);
    addTabPill(SectionTab::Homebrew, brls::getStr("app/homebrew/title"), homebrewUpdates_);

    this->addView(pillBox);

    // 3. [R] bumper glyph
    auto* hintR = new brls::Label();
    hintR->setText(brls::Hint::getKeyIcon(brls::ControllerButton::BUTTON_RB));
    hintR->setFontSize(18.0f);
    hintR->setMarginLeft(8.0f);
    hintR->setFocusable(false);
    hintR->setTextColor(activeTab_ != SectionTab::Homebrew ? style::textPrimary() : textSec);
    if (activeTab_ == SectionTab::Retro) {
        hintR->addGestureRecognizer(new brls::TapGestureRecognizer(hintR, [triggerTab] {
            triggerTab(SectionTab::PcGames);
        }));
    } else if (activeTab_ == SectionTab::PcGames) {
        hintR->addGestureRecognizer(new brls::TapGestureRecognizer(hintR, [triggerTab] {
            triggerTab(SectionTab::Homebrew);
        }));
    }
    this->addView(hintR);
}

} // namespace ui
