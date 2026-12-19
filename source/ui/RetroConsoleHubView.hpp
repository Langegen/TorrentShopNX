#pragma once

#include <borealis.hpp>
#include <atomic>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "../GameData.hpp"
#include "../catalog/filter_manager.hpp"
#include "../catalog/retro_catalog_manager.h"
#include "RetroCatalogView.hpp"
#include "ThemeManager.hpp"

namespace ui {

class HubSidebarPanel;
class HubSidebarRow;
class HubHeroBanner;

class RetroConsoleHubView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("retro_console_hub_view.xml");

    explicit RetroConsoleHubView(const catalog::RetroConsoleInfo& consoleInfo);
    ~RetroConsoleHubView() override;

    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;

private:
    struct HubSectionEntry {
        std::string id;
        std::string title;
        std::string description;
        std::string iconId;
        std::string artResPath;
        NVGcolor color{};
        bool isMain = true;
        RetroCatalogMode mode = RetroCatalogMode::StandaloneOnly;
        catalog::FilterSortState filterState;
        std::vector<size_t> gameIndices;
        std::vector<Game> previewGames;
    };

    void loadCatalogAsync(bool forceRefresh);
    void buildSections();
    void buildSidebar();
    void selectSection(const std::string& id, bool immediate);
    void updateBanner(bool animateCrossfade);
    void rebuildPreviewCards(bool animateFade);
    void flushPreviewCards(bool animateFade);
    void updateRightNavigationRoutes();
    void returnFocusToSidebar();

    void updateHeaderStats();
    void updateEmulatorBadge();
    void triggerEmulatorAction();
    void openQuickSearch();
    void openSectionCatalog(const HubSectionEntry& sec);

    catalog::RetroConsoleInfo consoleInfo_;
    std::shared_ptr<const std::vector<Game>> loadedGames_;
    std::vector<HubSectionEntry> sections_;
    std::unordered_map<std::string, HubSidebarRow*> sidebarRows_;
    std::vector<HubSidebarRow*> sidebarOrder_;
    std::string selectedId_ = "all_games";

    HubSidebarPanel* sidebarPanel_ = nullptr;
    HubHeroBanner* banner_ = nullptr;
    brls::Box* previewContentHost_ = nullptr;
    std::vector<brls::View*> previewCards_;
    class EmptyState* emptyState_ = nullptr;

    uint64_t previewDebounceGen_ = 0;
    size_t debounceDelayId_ = 0;
    bool previewCardsPending_ = false;
    bool loading_ = false;

    std::shared_ptr<bool> previewImageToken_;
    std::shared_ptr<std::atomic<bool>> alive_;
    int themeSub_ = 0;

    BRLS_BIND(brls::Label, titleLabel, "titleLabel");
    BRLS_BIND(brls::Box, emuBadge, "emuBadge");
    BRLS_BIND(brls::Label, emuBadgeText, "emuBadgeText");
    BRLS_BIND(brls::Label, statsHint, "statsHint");
    BRLS_BIND(brls::Box, loadingBox, "loadingBox");
    BRLS_BIND(brls::Label, loadingLabel, "loadingLabel");
    BRLS_BIND(brls::ProgressSpinner, progressSpinner, "progressSpinner");
    BRLS_BIND(brls::Box, emptyHolder, "emptyHolder");
    BRLS_BIND(brls::Box, mainBody, "mainBody");
    BRLS_BIND(brls::Box, leftHost, "leftHost");
    BRLS_BIND(brls::Box, rightPanel, "rightPanel");
};

} // namespace ui
