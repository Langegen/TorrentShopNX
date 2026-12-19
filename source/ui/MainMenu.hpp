#pragma once

#include <borealis.hpp>
#include <cstdint>
#include <memory>
#include <vector>
#include "dashboard/DashboardHeader.hpp"
#include "dashboard/DashboardTile.hpp"
#include "dashboard/DashboardSummaryView.hpp"

class MainMenu : public brls::Activity {
public:
    MainMenu();
    ~MainMenu() override;

    brls::View* createContentView() override;
    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;
    void onResume() override;
    void updateDownloadsBadge(int count);
    void refreshDashboardState();
    void openFileManager();
    void handleExitRequest();

private:
    void setupLayout();
    void updateDashboardVisibility();
    void onTileFocused(int index);
    void onTileClicked(int index);
    void refreshLibraryStats();
    std::shared_ptr<bool> libraryStatsAlive_ = std::make_shared<bool>(true);
    uint64_t libraryStatsGeneration_ = 1;
    uint64_t libraryStatsApplied_ = 0;
    bool libraryStatsInFlight_ = false;
    uint64_t homebrewGeneration_ = static_cast<uint64_t>(-1);
    int homebrewUpdates_ = 0;
    std::chrono::steady_clock::time_point lastLibraryInstall_{};

    brls::Box* rootContainer_ = nullptr;
    brls::AppletFrame* appletFrame_ = nullptr;
    brls::Box* rootBox_ = nullptr;
    ui::DashboardHeader* header_ = nullptr;
    brls::Box* tilesBox_ = nullptr;
    std::vector<ui::DashboardTile*> tiles_;
    ui::DashboardSummaryView* summaryView_ = nullptr;
    brls::RepeatingTimer* refreshTimer_ = nullptr;
    int current_focused_index_ = 0;
    std::string current_locale_;
    int current_font_scale_ = 0;
    std::chrono::steady_clock::time_point last_resume_time_{};
};
