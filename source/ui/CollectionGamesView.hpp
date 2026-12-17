#pragma once

#include <borealis.hpp>
#include <atomic>
#include <memory>
#include <vector>
#include "../GameData.hpp"
#include "../catalog/collections_manager.h"
#include "../catalog/filter_manager.hpp"
#include "SectionHeaderCell.hpp"

namespace ui {

class CollectionGameRowCell : public brls::RecyclerCell {
public:
    CollectionGameRowCell();
    ~CollectionGameRowCell();
    std::shared_ptr<bool> imageToken;
    static CollectionGameRowCell* create();
    void prepareForReuse() override;
    brls::View* getDefaultFocus() override;

    static int s_lastFocusedColumn;

    BRLS_BIND(brls::Box, card0, "card0");
    BRLS_BIND(brls::Image, cover0, "cover0");
    BRLS_BIND(brls::Label, meta0, "meta0");
    BRLS_BIND(brls::Label, lang0, "lang0");
    BRLS_BIND(brls::Label, stats0, "stats0");
    BRLS_BIND(brls::Label, title0, "title0");
    BRLS_BIND(brls::Label, size0, "size0");
    BRLS_BIND(brls::Box, statsBox0, "statsBox0");
    BRLS_BIND(brls::Label, seeds0, "seeds0");
    BRLS_BIND(brls::Label, leeches0, "leeches0");

    BRLS_BIND(brls::Box, card1, "card1");
    BRLS_BIND(brls::Image, cover1, "cover1");
    BRLS_BIND(brls::Label, meta1, "meta1");
    BRLS_BIND(brls::Label, lang1, "lang1");
    BRLS_BIND(brls::Label, stats1, "stats1");
    BRLS_BIND(brls::Label, title1, "title1");
    BRLS_BIND(brls::Label, size1, "size1");
    BRLS_BIND(brls::Box, statsBox1, "statsBox1");
    BRLS_BIND(brls::Label, seeds1, "seeds1");
    BRLS_BIND(brls::Label, leeches1, "leeches1");

    BRLS_BIND(brls::Box, card2, "card2");
    BRLS_BIND(brls::Image, cover2, "cover2");
    BRLS_BIND(brls::Label, meta2, "meta2");
    BRLS_BIND(brls::Label, lang2, "lang2");
    BRLS_BIND(brls::Label, stats2, "stats2");
    BRLS_BIND(brls::Label, title2, "title2");
    BRLS_BIND(brls::Label, size2, "size2");
    BRLS_BIND(brls::Box, statsBox2, "statsBox2");
    BRLS_BIND(brls::Label, seeds2, "seeds2");
    BRLS_BIND(brls::Label, leeches2, "leeches2");

    BRLS_BIND(brls::Box, card3, "card3");
    BRLS_BIND(brls::Image, cover3, "cover3");
    BRLS_BIND(brls::Label, meta3, "meta3");
    BRLS_BIND(brls::Label, lang3, "lang3");
    BRLS_BIND(brls::Label, stats3, "stats3");
    BRLS_BIND(brls::Label, title3, "title3");
    BRLS_BIND(brls::Label, size3, "size3");
    BRLS_BIND(brls::Box, statsBox3, "statsBox3");
    BRLS_BIND(brls::Label, seeds3, "seeds3");
    BRLS_BIND(brls::Label, leeches3, "leeches3");

    BRLS_BIND(brls::Box, card4, "card4");
    BRLS_BIND(brls::Image, cover4, "cover4");
    BRLS_BIND(brls::Label, meta4, "meta4");
    BRLS_BIND(brls::Label, lang4, "lang4");
    BRLS_BIND(brls::Label, stats4, "stats4");
    BRLS_BIND(brls::Label, title4, "title4");
    BRLS_BIND(brls::Label, size4, "size4");
    BRLS_BIND(brls::Box, statsBox4, "statsBox4");
    BRLS_BIND(brls::Label, seeds4, "seeds4");
    BRLS_BIND(brls::Label, leeches4, "leeches4");

    BRLS_BIND(brls::Box, card5, "card5");
    BRLS_BIND(brls::Image, cover5, "cover5");
    BRLS_BIND(brls::Label, meta5, "meta5");
    BRLS_BIND(brls::Label, lang5, "lang5");
    BRLS_BIND(brls::Label, stats5, "stats5");
    BRLS_BIND(brls::Label, title5, "title5");
    BRLS_BIND(brls::Label, size5, "size5");
    BRLS_BIND(brls::Box, statsBox5, "statsBox5");
    BRLS_BIND(brls::Label, seeds5, "seeds5");
    BRLS_BIND(brls::Label, leeches5, "leeches5");
};

class CollectionGamesView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("collection_games_view.xml");

    CollectionGamesView(const catalog::CollectionInfo& info,
                        const catalog::FilterSortState& initialFilter = {},
                        const std::string& filterBadgeLabel = "");
    ~CollectionGamesView() override;
    void onContentAvailable() override;

private:
    void loadAndShow();
    void rebuildDisplay();
    void ensureAllMatches();
    void resetFilters();
    void updateHeaderTitle();
    size_t totalDisplayCount() const;

    struct CollectionSection {
        std::string title;
        std::string subtitle;
        SectionHeaderStyle style = SectionHeaderStyle::Primary;
        std::vector<int> indices;
    };

    catalog::CollectionInfo info_;
    catalog::FilterSortState filterState_;
    std::string filterBadgeLabel_;
    std::shared_ptr<const std::vector<Game>> catalogSnapshot_;
    std::vector<catalog::CollectionEntry> entries_;
    std::vector<Game> matchedGames_;
    std::vector<bool> matchedComputed_;
    catalog::CollectionMatchIndex matchIndex_;
    std::vector<CollectionSection> sections_;
    bool loading_ = false;
    int coverLogBudget_ = 3;
    std::shared_ptr<std::atomic<bool>> alive_flag_;

    BRLS_BIND(brls::RecyclerFrame, recycler, "recycler");
    BRLS_BIND(brls::Label, headerTitle, "headerTitle");
    BRLS_BIND(brls::Label, statsHint, "statsHint");
    BRLS_BIND(brls::Label, loadingLabel, "loadingLabel");
    BRLS_BIND(brls::Box, emptyHolder, "emptyHolder");
    class EmptyState* emptyState_ = nullptr;
    void showEmpty(bool failed);

    class GamesDataSource : public brls::RecyclerDataSource {
    public:
        GamesDataSource(CollectionGamesView* parent) : parent_(parent) {}

        int numberOfSections(brls::RecyclerFrame* recycler) override;
        int numberOfRows(brls::RecyclerFrame* recycler, int section) override;
        std::string titleForHeader(brls::RecyclerFrame* recycler, int section) override;
        float heightForHeader(brls::RecyclerFrame* recycler, int section) override;
        brls::RecyclerCell* cellForHeader(brls::RecyclerFrame* recycler, int section) override;
        brls::RecyclerCell* cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override;
        float heightForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override { return 320; }

    private:
        CollectionGamesView* parent_;
    };
};

} // namespace ui