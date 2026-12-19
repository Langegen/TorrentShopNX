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
#include "../catalog/pc_catalog_manager.h"

namespace ui {

class HubSidebarPanel;
class HubSidebarRow;
class HubHeroBanner;

struct PcEntryMeta {
    std::string id;        // "all_catalog" or subforum id ("635", "50", ...)
    std::string iconId;    // VectorIcons key ("all_catalog", "new_release", sf.slug)
    std::string title;     // clean sidebar title
    std::string heroTitle; // full title for Hero & PcCatalogView
    std::string desc;
    NVGcolor color{};
    int knownCount = 0;
    bool isMain = false;
    bool isRetro = false;
};

struct PcPreviewData {
    bool loaded = false;
    int totalCount = -1;
    std::vector<Game> topGames;
};

class PcPane : public HubTabPane {
public:
    explicit PcPane(HubHostCallbacks callbacks = {});
    ~PcPane() override;

    void onActivated() override;
    void onResumePane() override;
    void onThemeChanged() override;

    std::string headerStats() const override;
    brls::View* defaultFocusView() override;

    void handleSearch() override;
    void handleSecondary() override; // Open New Releases
    void handleRefresh() override;   // Update PC bases

    std::string searchHintLabel() const override;
    std::string secondaryHintLabel() const override;
    std::string refreshHintLabel() const override;

private:
    void buildEntries();
    void buildSidebar();
    void selectItem(const std::string& id, bool immediate);
    void updateBanner(bool animateCrossfade);
    void rebuildPreviewCards(bool animateFade);
    void flushPreviewCards(bool animateFade);
    void updateRightNavigationRoutes();
    void returnFocusToSidebar();
    void openCatalogFor(const std::string& id);
    void loadPreviewAsync(const std::string& id);
    void startBackgroundCatalogLoad();
    void showUpdateDialog();
    void loadCatalogWithProgress();
    void openAutorunDialog();
    void refreshAutorunUi();
    const PcEntryMeta* findEntry(const std::string& id) const;

    HubSidebarPanel* sidebarPanel_ = nullptr;
    std::unordered_map<std::string, HubSidebarRow*> sidebarRows_;
    std::vector<HubSidebarRow*> sidebarOrder_;

    brls::Box* rightPanel_ = nullptr;
    HubHeroBanner* banner_ = nullptr;
    brls::Box* previewContentHost_ = nullptr;
    std::vector<brls::View*> previewCards_;

    std::vector<PcEntryMeta> entries_;
    std::unordered_map<std::string, PcPreviewData> previewCache_;
    std::unordered_set<std::string> previewLoading_;
    std::string selectedId_;
    bool catalogLoadingBg_ = false;
    bool prewarmed_ = false;

    uint64_t previewDebounceGen_ = 0;
    size_t debounceDelayId_ = 0;
    bool previewCardsPending_ = false;
    bool pendingSidebarRefresh_ = false;
    bool pendingPreviewRefresh_ = false;
    std::shared_ptr<bool> previewImageToken_;
    std::shared_ptr<std::atomic<bool>> alive_;
};

// Compatibility Activity wrapper.
class PcCategoriesView : public brls::Activity {
public:
    PcCategoriesView() = default;
    ~PcCategoriesView() override = default;
    brls::View* createContentView() override;
    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;
    void onResume() override;

private:
    void syncChrome();

    brls::Box* tabsBox_ = nullptr;
    brls::Label* statsHint_ = nullptr;
    PcPane* pane_ = nullptr;
};

} // namespace ui
