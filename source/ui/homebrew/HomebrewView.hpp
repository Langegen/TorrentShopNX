#pragma once

// Homebrew store: Master-Detail pane (left category sidebar + right 4-column card grid).
// HomebrewPane is hosted by ExtraHubView (the unified 3-tab hub) and by
// HomebrewView (standalone Activity wrapper used by pctest/homebrew_ui).

#include <borealis.hpp>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "../HubTabPane.hpp"
#include "../SectionHeaderCell.hpp"
#include "../../catalog/homebrew_installer.hpp"
#include "../../catalog/homebrew_view_model.hpp"

namespace ui {

class EmptyState;
class HubSidebarPanel;
class HubSidebarRow;

class HomebrewCardBox : public brls::Box {
public:
    HomebrewCardBox();

    brls::Image* icon = nullptr;
    brls::Label* badge = nullptr;
    brls::Label* title = nullptr;
    brls::Label* sub = nullptr;

    void onFocusGained() override;
    void onFocusLost() override;
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    float scale_ = 1.0f;
    float glow_ = 0.0f;
};

class HomebrewRowCell : public brls::RecyclerCell {
public:
    static constexpr int kColumns = 4;
    HomebrewRowCell();
    ~HomebrewRowCell() override;
    static HomebrewRowCell* create();
    void prepareForReuse() override;
    brls::View* getDefaultFocus() override;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override;

    HomebrewCardBox* cards[kColumns]{};
    std::shared_ptr<bool> imageToken;
    static int s_lastFocusedColumn;
};

class HomebrewPane : public HubTabPane {
public:
    explicit HomebrewPane(HubHostCallbacks callbacks = {});
    ~HomebrewPane() override;

    void onActivated() override;
    void onResumePane() override;
    void onThemeChanged() override;

    std::string headerStats() const override;
    brls::View* defaultFocusView() override;

    void handleSearch() override;
    void handleSecondary() override;
    void handleRefresh() override;
    void handleStart() override;
    void handleLT() override;
    void handleRT() override;

    std::string searchHintLabel() const override;
    std::string secondaryHintLabel() const override;
    std::string refreshHintLabel() const override;
    std::string startHintLabel() const override;
    int updatesAvailableCount() const;

    void rebuild(bool keepFocus);
    void loadCatalog(bool force);

private:
    class DataSource;
    friend class DataSource;

    void buildSidebar();
    void updateSidebarCounts();
    void updateToolbar();
    void updateNavigationRoutes();
    void returnFocusToSidebar();
    void setCategory(homebrew::Category c);
    void showEmpty();
    void updateAll();

    HubSidebarPanel* sidebarPanel_ = nullptr;
    std::unordered_map<int, HubSidebarRow*> categoryRows_;
    HubSidebarRow* sysmodulesRow_ = nullptr;
    std::vector<HubSidebarRow*> sidebarOrder_;

    brls::Box* rightCol_ = nullptr;
    brls::Box* toolbarBox_ = nullptr;
    brls::Box* toolbarTitleSlot_ = nullptr;
    brls::Box* toolbarActionsSlot_ = nullptr;
    brls::Box* updateAllBtn_ = nullptr;
    brls::Box* emptyHolder_ = nullptr;
    EmptyState* emptyState_ = nullptr;
    brls::RecyclerFrame* recycler_ = nullptr;

    std::shared_ptr<const homebrew::PackageList> packages_;
    std::shared_ptr<const homebrew::InstalledMap> installed_;
    std::vector<homebrew::ViewItem> items_;
    struct Section {
        std::string title;
        std::string subtitle;
        SectionHeaderStyle style = SectionHeaderStyle::Primary;
        std::vector<homebrew::ViewItem> items;
    };
    std::vector<Section> sections_;
    std::array<int, homebrew::kCategoryCount> counts_{};

    homebrew::Category category_ = homebrew::Category::All;
    homebrew::SortMode sort_ = homebrew::SortMode::Popular;
    std::string query_;
    std::string focusedName_;
    uint64_t seenGeneration_ = 0;
    bool loading_ = false;
    bool loadFailed_ = false;
    bool updatingAll_ = false;
    std::string updateAllStatus_;

    std::shared_ptr<std::atomic<bool>> alive_;
};

class HomebrewView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("homebrew_view.xml");

    HomebrewView();
    ~HomebrewView() override = default;
    void onContentAvailable() override;
    void willAppear(bool resetState) override;
    void onResume() override;

private:
    void syncChrome();

    BRLS_BIND(brls::Box, tabsBox, "tabsBox");
    BRLS_BIND(brls::Label, statsHint, "statsHint");
    BRLS_BIND(brls::Box, bodyHost, "bodyHost");

    HomebrewPane* pane_ = nullptr;
};

}  // namespace ui
