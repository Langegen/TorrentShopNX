#pragma once

#include <borealis.hpp>
#include <atomic>
#include <memory>
#include "../GameData.hpp"
#include "../catalog/filter_manager.hpp"
#include "SectionHeaderCell.hpp"

namespace ui {

class FavoritesView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("favorites_view.xml");

    FavoritesView();
    ~FavoritesView() override { if (alive_) *alive_ = false; }
    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;
    void willDisappear(bool resetState = false) override;

    void filterFavorites();
    void resetFilters();
    void openTagFilterDropdown();
    void openDeleteTagDropdown();

    BRLS_BIND(brls::RecyclerFrame, recycler, "recycler");
    BRLS_BIND(brls::Box, emptyHolder, "emptyHolder");
    BRLS_BIND(brls::Label, tagFilterLabel, "tagFilterLabel");
    BRLS_BIND(brls::Label, statsHint, "statsHint");
    class EmptyState* emptyState_ = nullptr;

private:
    struct FavoriteSection {
        std::string tagId;       // empty for flat mode or untagged section
        std::string title;       // empty in flat mode (no header drawn)
        std::vector<Game> games;
        bool isUntagged = false;
        std::string subtitle;
        SectionHeaderStyle headerStyle = SectionHeaderStyle::Primary;
    };

    catalog::FilterSortState filterState_;
    std::string selectedTagId_;
    std::vector<Game> allFavorites_;
    std::vector<Game> filteredFavorites_;
    std::vector<FavoriteSection> sections_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);

    class FavoritesDataSource : public brls::RecyclerDataSource {
    public:
        FavoritesDataSource(FavoritesView* parent) : parent_(parent) {}
        
        int numberOfSections(brls::RecyclerFrame* recycler) override;
        int numberOfRows(brls::RecyclerFrame* recycler, int section) override;
        brls::RecyclerCell* cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override;
        float heightForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override { return 320; }
        std::string titleForHeader(brls::RecyclerFrame* recycler, int section) override;
        float heightForHeader(brls::RecyclerFrame* recycler, int section) override;
        brls::RecyclerCell* cellForHeader(brls::RecyclerFrame* recycler, int section) override;

    private:
        FavoritesView* parent_;
    };
};

} // namespace ui
