#pragma once

#include <borealis.hpp>
#include <functional>

namespace ui {

enum class SectionTab {
    Retro,
    PcGames,
    Homebrew
};

class SectionTabBar : public brls::Box {
public:
    explicit SectionTabBar(SectionTab activeTab,
                           std::function<void(SectionTab)> onSwitch = nullptr);
    ~SectionTabBar() override = default;

    void setActiveTab(SectionTab tab);
    void setHomebrewUpdatesCount(int count);
    void refreshTheme();

private:
    void rebuild();

    SectionTab activeTab_;
    int homebrewUpdates_ = 0;
    std::function<void(SectionTab)> onSwitch_;
};

} // namespace ui
