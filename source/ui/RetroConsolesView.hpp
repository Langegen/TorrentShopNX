#pragma once

#include <borealis.hpp>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "HubTabPane.hpp"
#include "../GameData.hpp"
#include "../catalog/retro_catalog_manager.h"

namespace ui {

class HubSidebarPanel;
class HubSidebarRow;
class HubHeroBanner;
class HubGamePreviewCard;

struct RetroPreviewData {
    bool loaded = false;
    bool hasCache = false;
    int gameCount = -1;
    std::vector<Game> topGames;
};

class RetroPane : public HubTabPane {
public:
    explicit RetroPane(HubHostCallbacks callbacks = {});
    ~RetroPane() override;

    void onActivated() override;
    void onResumePane() override;
    void onThemeChanged() override;

    std::string headerStats() const override;
    brls::View* defaultFocusView() override;

    void handleSearch() override;
    void handleSecondary() override; // Emulators manager
    void handleRefresh() override;   // Update retro bases

    std::string searchHintLabel() const override;
    std::string secondaryHintLabel() const override;
    std::string refreshHintLabel() const override;

    void refreshData();

private:
    void buildSidebar();
    void selectItem(const std::string& id, bool immediate);
    void updateBanner(bool animateCrossfade);
    void rebuildPreviewCards(bool animateFade);
    void flushPreviewCards(bool animateFade);
    void buildEmulatorSummaryCards();
    void updateRightNavigationRoutes();
    void returnFocusToSidebar();

    void refreshGameCountsAndStatuses();
    void loadConsolePreviewAsync(const std::string& cid);
    void showUpdateDialog();

    HubSidebarPanel* sidebarPanel_ = nullptr;
    std::unordered_map<std::string, HubSidebarRow*> sidebarRows_;
    std::vector<HubSidebarRow*> sidebarOrder_;

    brls::Box* rightPanel_ = nullptr;
    HubHeroBanner* banner_ = nullptr;
    brls::Box* previewContentHost_ = nullptr;
    std::vector<brls::View*> previewCards_;

    std::string selectedId_;
    std::unordered_map<std::string, RetroPreviewData> previewCache_;
    std::unordered_map<std::string, int> readinessCache_; // cid -> 0 ready, 1 warn, 2 auto
    std::unordered_set<std::string> previewLoading_;

    uint64_t previewDebounceGen_ = 0;
    size_t debounceDelayId_ = 0;
    bool previewCardsPending_ = false;
    bool pendingPreviewRefresh_ = false;
    bool prewarmed_ = false;
    std::shared_ptr<bool> previewImageToken_;
    std::shared_ptr<std::atomic<bool>> alive_;
};

// Thin Activity wrapper kept for compatibility if pushed directly.
class RetroConsolesView : public brls::Activity {
public:
    RetroConsolesView() = default;
    ~RetroConsolesView() override = default;
    brls::View* createContentView() override;
    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;
    void onResume() override;

private:
    void syncChrome();

    brls::Box* tabsBox_ = nullptr;
    brls::Label* statsHint_ = nullptr;
    RetroPane* pane_ = nullptr;
};

} // namespace ui
