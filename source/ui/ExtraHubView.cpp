#include "ExtraHubView.hpp"

#include "HubComponents.hpp"
#include "PcCategoriesView.hpp"
#include "RetroConsolesView.hpp"
#include "ThemeManager.hpp"
#include "homebrew/HomebrewGlue.hpp"
#include "homebrew/HomebrewView.hpp"
#include "style/UiTokens.hpp"

using namespace brls::literals;

namespace ui {

ExtraHubView::ExtraHubView(SectionTab initialTab)
    : activeTab_(initialTab), alive_(std::make_shared<std::atomic<bool>>(true)) {}

ExtraHubView::~ExtraHubView() {
    alive_->store(false);
    ThemeManager::instance().unsubscribe(themeSub_);
}

void ExtraHubView::onContentAvailable() {
    if (tabsBox) {
        tabsBox->clearViews();
        tabBar_ = new SectionTabBar(activeTab_, [this](SectionTab tab) {
            switchToTab(tab, true);
        });
        tabsBox->addView(tabBar_);
    }

    registerAction("", brls::ControllerButton::BUTTON_LB, [this](brls::View*) {
        if (activeTab_ == SectionTab::PcGames) switchToTab(SectionTab::Retro, true);
        else if (activeTab_ == SectionTab::Homebrew) switchToTab(SectionTab::PcGames, true);
        return true;
    }, true);

    registerAction("", brls::ControllerButton::BUTTON_RB, [this](brls::View*) {
        if (activeTab_ == SectionTab::Retro) switchToTab(SectionTab::PcGames, true);
        else if (activeTab_ == SectionTab::PcGames) switchToTab(SectionTab::Homebrew, true);
        return true;
    }, true);

    registerAction("", brls::ControllerButton::BUTTON_LT, [this](brls::View*) {
        if (auto* p = activePane()) p->handleLT();
        return true;
    }, true);

    registerAction("", brls::ControllerButton::BUTTON_RT, [this](brls::View*) {
        if (auto* p = activePane()) p->handleRT();
        return true;
    }, true);

    themeSub_ = ThemeManager::instance().subscribe([this, flag = alive_]() {
        if (!flag->load()) return;
        if (tabBar_) tabBar_->refreshTheme();
        if (hbPane_) hbPane_->onThemeChanged();
        if (retroPane_) retroPane_->onThemeChanged();
        if (pcPane_) pcPane_->onThemeChanged();
        syncChrome();
    });

    switchToTab(activeTab_, false);
}

HubTabPane* ExtraHubView::ensurePane(SectionTab tab) {
    HubHostCallbacks cb;
    cb.onMetaChanged = [this]() { syncChrome(); };
    cb.onHomebrewBadgeChanged = [this](int count) {
        if (tabBar_) tabBar_->setHomebrewUpdatesCount(count);
    };

    HubTabPane* pane = nullptr;
    switch (tab) {
        case SectionTab::Homebrew:
            if (!hbPane_) {
                hbPane_ = new HomebrewPane(cb);
                hbPane_->setVisibility(brls::Visibility::GONE);
                if (bodyHost) bodyHost->addView(hbPane_);
            }
            pane = hbPane_;
            break;
        case SectionTab::Retro:
            if (!retroPane_) {
                retroPane_ = new RetroPane(cb);
                retroPane_->setVisibility(brls::Visibility::GONE);
                if (bodyHost) bodyHost->addView(retroPane_);
            }
            pane = retroPane_;
            break;
        case SectionTab::PcGames:
            if (!pcPane_) {
                pcPane_ = new PcPane(cb);
                pcPane_->setVisibility(brls::Visibility::GONE);
                if (bodyHost) bodyHost->addView(pcPane_);
            }
            pane = pcPane_;
            break;
    }
    return pane;
}

HubTabPane* ExtraHubView::activePane() const {
    switch (activeTab_) {
        case SectionTab::Homebrew: return hbPane_;
        case SectionTab::Retro:    return retroPane_;
        case SectionTab::PcGames:  return pcPane_;
    }
    return nullptr;
}

void ExtraHubView::switchToTab(SectionTab tab, bool animate) {
    hb::haptic(1);
    HubTabPane* oldPane = activePane();
    if (oldPane && oldPane != ensurePane(tab)) {
        if (hubIsDescendantOf(brls::Application::getCurrentFocus(), oldPane)) {
            brls::Application::giveFocus(nullptr);
        }
        oldPane->onDeactivated();
        oldPane->setVisibility(brls::Visibility::GONE);
    }

    activeTab_ = tab;
    if (tabBar_) tabBar_->setActiveTab(tab);

    HubTabPane* next = ensurePane(tab);
    if (next) {
        next->setVisibility(brls::Visibility::VISIBLE);
        next->onActivated();
        if (animate) {
            next->alpha.stop();
            next->alpha.reset(0.0f);
            next->alpha.addStep(1.0f, 150, brls::EasingFunction::quadraticOut);
            next->alpha.start();
        }
        if (brls::View* focus = next->defaultFocusView()) {
            brls::Application::giveFocus(focus);
        }
    }

    syncChrome();
}

void ExtraHubView::syncChrome() {
    HubTabPane* pane = activePane();
    if (!pane) return;

    if (statsHint) {
        statsHint->setText(pane->headerStats());
    }
    if (tabBar_ && hbPane_) {
        tabBar_->setHomebrewUpdatesCount(hbPane_->updatesAvailableCount());
    }

    auto bindBtn = [this](brls::ControllerButton btn, const std::string& label, std::function<void()> fn, bool hidden = false) {
        if (!label.empty()) {
            registerAction(label, btn, [fn](brls::View*) {
                fn();
                return true;
            }, hidden);
        } else {
            registerAction("", btn, [](brls::View*) { return true; }, true);
        }
    };

    bindBtn(brls::ControllerButton::BUTTON_X, pane->searchHintLabel(), [this]() {
        if (auto* p = activePane()) p->handleSearch();
    });
    bindBtn(brls::ControllerButton::BUTTON_Y, pane->secondaryHintLabel(), [this]() {
        if (auto* p = activePane()) p->handleSecondary();
    });
    // Refresh stays in headerMeta so the Switch footer never exceeds 5 hints.
    bindBtn(brls::ControllerButton::BUTTON_BACK, pane->refreshHintLabel(), [this]() {
        if (auto* p = activePane()) p->handleRefresh();
    }, true);
    bindBtn(brls::ControllerButton::BUTTON_START, pane->startHintLabel(), [this]() {
        if (auto* p = activePane()) p->handleStart();
    });

    brls::Application::getGlobalHintsUpdateEvent()->fire();
}

void ExtraHubView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    if (auto* p = activePane()) {
        p->onActivated();
    }
    syncChrome();
}

void ExtraHubView::onResume() {
    brls::Activity::onResume();
    if (auto* p = activePane()) {
        p->onResumePane();
    }
    syncChrome();
}

} // namespace ui
