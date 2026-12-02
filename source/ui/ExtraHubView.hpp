#pragma once

#include <borealis.hpp>
#include <atomic>
#include <memory>

#include "HubTabPane.hpp"
#include "SectionTabBar.hpp"

namespace ui {

class HomebrewPane;
class RetroPane;
class PcPane;

// Unified single-activity hub for "Homebrew, Retro & PC".
// Hosts the 56px topbar (SectionTabBar + statsHint) and lazily creates / swaps
// the 3 Master-Detail tab panes without destroying the Activity on L/R.
class ExtraHubView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("extra_hub_view.xml");

    explicit ExtraHubView(SectionTab initialTab = SectionTab::Homebrew);
    ~ExtraHubView() override;

    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;
    void onResume() override;

    void switchToTab(SectionTab tab, bool animate = true);

private:
    HubTabPane* ensurePane(SectionTab tab);
    HubTabPane* activePane() const;
    void syncChrome();

    SectionTab activeTab_;
    SectionTabBar* tabBar_ = nullptr;
    HomebrewPane* hbPane_ = nullptr;
    RetroPane* retroPane_ = nullptr;
    PcPane* pcPane_ = nullptr;

    int themeSub_ = -1;
    std::shared_ptr<std::atomic<bool>> alive_;

    BRLS_BIND(brls::Box, tabsBox, "tabsBox");
    BRLS_BIND(brls::Label, statsHint, "statsHint");
    BRLS_BIND(brls::Box, bodyHost, "bodyHost");
};

} // namespace ui
