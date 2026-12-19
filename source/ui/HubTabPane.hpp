#pragma once

#include <borealis.hpp>
#include <functional>
#include <string>

namespace ui {

struct HubHostCallbacks {
    std::function<void()> onMetaChanged;
    std::function<void(int)> onHomebrewBadgeChanged;
};

// Base interface for the 3 tab panes inside ExtraHubView (Homebrew, Retro, PC).
// Each pane is a full-size Box added into ExtraHubView's bodyHost.
class HubTabPane : public brls::Box {
public:
    explicit HubTabPane(HubHostCallbacks callbacks = {})
        : hostCallbacks_(std::move(callbacks)) {
        this->setWidthPercentage(100.0f);
        this->setHeight(0.0f);
        this->setGrow(1.0f);
        this->setShrink(1.0f);
        this->setAxis(brls::Axis::ROW);
        this->setAlignItems(brls::AlignItems::STRETCH);
    }
    ~HubTabPane() override = default;

    void setHostCallbacks(HubHostCallbacks callbacks) { hostCallbacks_ = std::move(callbacks); }

    virtual void onActivated() {}
    virtual void onDeactivated() {}
    virtual void onResumePane() {}
    virtual void onThemeChanged() {}

    virtual std::string headerStats() const { return ""; }
    virtual brls::View* defaultFocusView() { return nullptr; }

    virtual void handleSearch() {}
    virtual void handleSecondary() {} // Y
    virtual void handleRefresh() {}   // Minus (-)
    virtual void handleStart() {}     // Plus (+)
    virtual void handleLT() {}
    virtual void handleRT() {}

    virtual std::string searchHintLabel() const { return ""; }
    virtual std::string secondaryHintLabel() const { return ""; }
    virtual std::string refreshHintLabel() const { return ""; }
    virtual std::string startHintLabel() const { return ""; }

protected:
    bool isPaneVisibleOnTopActivity() {
        if (this->getVisibility() != brls::Visibility::VISIBLE) return false;
        const auto& stack = brls::Application::getActivitiesStack();
        if (stack.empty()) return false;
        brls::Activity* parent = this->getParentActivity();
        return parent && stack.back() == parent;
    }

    void notifyMetaChanged() {
        if (hostCallbacks_.onMetaChanged) hostCallbacks_.onMetaChanged();
    }
    void notifyHomebrewBadgeChanged(int count) {
        if (hostCallbacks_.onHomebrewBadgeChanged) hostCallbacks_.onHomebrewBadgeChanged(count);
    }

    HubHostCallbacks hostCallbacks_;
};

} // namespace ui
