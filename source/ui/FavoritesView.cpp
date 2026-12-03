#include "FavoritesView.hpp"
#include "EmptyState.hpp"
#include "CatalogView.hpp"
#include "FavoritesManager.hpp"
#include "FilterSortDialog.hpp"
#include "GameDetailView.hpp"
#include "ThemeManager.hpp"
#include "VirtualKeyboard.hpp"
#include "../utils/log.h"
#include "../catalog/game_stats_manager.h"

extern std::vector<Game> g_games;

namespace ui {

FavoritesView::FavoritesView() {
}

void FavoritesView::onContentAvailable() {
    recycler->registerCell("Row", []() { return GameRowCell::create(); });
    recycler->setDataSource(new FavoritesDataSource(this));

    // Register search/filter action keys
    this->registerAction("app/actions/search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View* view) {
        auto alive = alive_;
        ui::openTextInput([this, alive](std::string query) {
            if (!alive->load()) return;
            filterState_.searchQuery = query;
            filterFavorites();
        }, "app/actions/search"_i18n, "app/catalog/search_hint"_i18n, 64, filterState_.searchQuery);
        return true;
    });

    this->registerAction("", brls::ControllerButton::BUTTON_RB, [this](brls::View* view) {
        FilterSortDialog::show(filterState_, allFavorites_, [this](const catalog::FilterSortState& newState) {
            filterState_ = newState;
            filterFavorites();
        }, [this]() {
            resetFilters();
        });
        return true;
    }, true);

    this->registerAction("", brls::ControllerButton::BUTTON_LB, [this](brls::View* view) {
        resetFilters();
        return true;
    }, true);

    this->registerAction("app/favorites/action_filter_tag"_i18n, brls::ControllerButton::BUTTON_BACK, [this](brls::View* view) {
        openTagFilterDropdown();
        return true;
    });

    filterFavorites();
}

void FavoritesView::willAppear(bool resetState) {
    util::logLine("FavoritesView: willAppear resetState=" + std::to_string(resetState));
    brls::Activity::willAppear(resetState);
    filterFavorites();
    if (resetState) {
        util::logLine("FavoritesView: resetState is true, giving focus to recycler");
        brls::Application::giveFocus(recycler);
    }
}

void FavoritesView::willDisappear(bool resetState) {
    util::logLine("FavoritesView: willDisappear resetState=" + std::to_string(resetState));
    brls::Activity::willDisappear(resetState);
}

void FavoritesView::resetFilters() {
    filterState_.reset();
    selectedTagId_.clear();
    filterFavorites();
    brls::Application::notify("app/catalog/filters_reset"_i18n);
}

void FavoritesView::openTagFilterDropdown() {
    auto& fm = catalog::FavoritesManager::instance();
    const auto allTags = fm.getAllTags();
    const auto customTags = fm.getCustomTags();
    const auto counts = fm.getTagUsageCounts();

    std::vector<std::string> labels;
    std::vector<std::string> tagIds;
    labels.push_back("app/favorites/all_tags"_i18n + " (" + std::to_string(allFavorites_.size()) + ")");
    tagIds.push_back("");

    int initialSel = 0;
    for (const auto& t : allTags) {
        auto it = counts.find(t.id);
        int cnt = (it != counts.end()) ? it->second : 0;
        if (t.id == selectedTagId_) initialSel = static_cast<int>(tagIds.size());
        labels.push_back(t.displayName + " (" + std::to_string(cnt) + ")");
        tagIds.push_back(t.id);
    }

    const int deleteRowIndex = customTags.empty() ? -1 : static_cast<int>(labels.size());
    if (!customTags.empty()) {
        labels.push_back("app/favorites/manage_delete_tag"_i18n);
    }

    auto chosen = std::make_shared<int>(initialSel);
    auto alive = alive_;
    auto* dropdown = new brls::Dropdown(
        "app/favorites/filter_tag_title"_i18n, labels,
        [chosen](int sel) { *chosen = sel; },
        initialSel,
        [this, alive, chosen, tagIds, deleteRowIndex](int) {
            if (!alive || !alive->load()) return;
            const int sel = *chosen;
            if (deleteRowIndex >= 0 && sel == deleteRowIndex) {
                brls::sync([this, alive]() {
                    if (alive && alive->load()) openDeleteTagDropdown();
                });
                return;
            }
            if (sel >= 0 && sel < static_cast<int>(tagIds.size())) {
                selectedTagId_ = tagIds[static_cast<size_t>(sel)];
                filterFavorites();
            }
        });
    brls::Application::pushActivity(new brls::Activity(dropdown));
}

void FavoritesView::openDeleteTagDropdown() {
    const auto customTags = catalog::FavoritesManager::instance().getCustomTags();
    if (customTags.empty()) return;

    auto chosen = std::make_shared<int>(0);
    auto alive = alive_;
    auto* dropdown = new brls::Dropdown(
        "app/favorites/manage_delete_tag"_i18n, customTags,
        [chosen](int sel) { *chosen = sel; },
        0,
        [this, alive, chosen, customTags](int) {
            if (!alive || !alive->load()) return;
            const int sel = *chosen;
            if (sel >= 0 && sel < static_cast<int>(customTags.size())) {
                const std::string& tagToDelete = customTags[static_cast<size_t>(sel)];
                if (catalog::FavoritesManager::instance().deleteCustomTag(tagToDelete)) {
                    if (selectedTagId_ == tagToDelete) {
                        selectedTagId_.clear();
                    }
                    brls::Application::notify(brls::getStr("app/favorites/tag_deleted", tagToDelete));
                    filterFavorites();
                }
            }
        });
    brls::Application::pushActivity(new brls::Activity(dropdown));
}

void FavoritesView::filterFavorites() {
    auto& fm = catalog::FavoritesManager::instance();
    auto snap = getCatalogSnapshot();
    if (snap && !snap->empty()) {
        fm.syncLegacyFavorites(*snap);
    }
    allFavorites_ = fm.getFavorites();

    if (!selectedTagId_.empty()) {
        const auto allTags = fm.getAllTags();
        bool found = false;
        for (const auto& t : allTags) {
            if (t.id == selectedTagId_) {
                found = true;
                break;
            }
        }
        if (!found) selectedTagId_.clear();
    }

    if (tagFilterLabel) {
        if (selectedTagId_.empty()) {
            tagFilterLabel->setVisibility(brls::Visibility::GONE);
        } else {
            tagFilterLabel->setText("• " + catalog::FavoritesManager::getTagDisplayName(selectedTagId_));
            tagFilterLabel->setTextColor(ThemeManager::instance().getAccentColor());
            tagFilterLabel->setVisibility(brls::Visibility::VISIBLE);
        }
    }

    std::vector<Game> filtered;
    filtered.reserve(allFavorites_.size());

    for (const auto& g : allFavorites_) {
        if (!selectedTagId_.empty() && !fm.gameHasTag(g, selectedTagId_)) {
            continue;
        }
        if (catalog::matchesGameFilter(g, filterState_, true)) {
            filtered.push_back(g);
        }
    }

    if (filterState_.sort != catalog::SortOption::DEFAULT) {
        catalog::sortGamesBy(filtered, filterState_.sort, [](const Game& g) { return &g; });
    }

    filteredFavorites_ = std::move(filtered);

    // Nothing to show: say why and how to fill the list
    if (emptyHolder && recycler) {
        const bool empty = filteredFavorites_.empty();
        if (empty) {
            if (!emptyState_) {
                emptyState_ = new EmptyState();
                emptyHolder->addView(emptyState_);
            }
            if (allFavorites_.empty()) {
                emptyState_->setContent(DashboardIcon::Kind::Star, "app/empty/favorites_title"_i18n,
                                        brls::getStr("app/empty/favorites_sub",
                                                     brls::Hint::getKeyIcon(brls::ControllerButton::BUTTON_Y)));
            } else {
                emptyState_->setContent(DashboardIcon::Kind::Search, "app/empty/search_title"_i18n,
                                        "app/empty/search_sub"_i18n, "app/empty/reset_filters"_i18n,
                                        [this]() { resetFilters(); });
            }
        }
        emptyHolder->setVisibility(empty ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        recycler->setVisibility(empty ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
        if (empty) {
            if (emptyState_->actionView()) brls::Application::giveFocus(emptyState_->actionView());
            return;
        }
    }

    if (recycler) {
        GameRowCell::s_lastFocusedColumn = 0;
        recycler->setDefaultCellFocus(brls::IndexPath(0, 0));
        recycler->resetScrollToTop();
        recycler->reloadData();
        brls::Application::giveFocus(this->recycler);
    }
}

int FavoritesView::FavoritesDataSource::numberOfRows(brls::RecyclerFrame* recycler, int section) {
    return (parent_->filteredFavorites_.size() + 5) / 6;
}

brls::RecyclerCell* FavoritesView::FavoritesDataSource::cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) {
    GameRowCell* rowCell = dynamic_cast<GameRowCell*>(recycler->dequeueReusableCell("Row"));
    if (!rowCell) return nullptr;

    int row = index.row;
    
    if (rowCell->imageToken) *(rowCell->imageToken) = false;
    rowCell->imageToken = std::make_shared<bool>(true);

    struct CardRefs {
        brls::Box* card;
        brls::Image* cover;
        brls::Label* lang;
        brls::Label* stats;
        brls::Label* title;
        brls::Label* size;
        brls::Box* statsBox;
        brls::Label* seeds;
        brls::Label* leeches;
    } cards[6] = {
        { rowCell->card0, rowCell->cover0, rowCell->lang0, rowCell->stats0, rowCell->title0, rowCell->size0, rowCell->statsBox0, rowCell->seeds0, rowCell->leeches0 },
        { rowCell->card1, rowCell->cover1, rowCell->lang1, rowCell->stats1, rowCell->title1, rowCell->size1, rowCell->statsBox1, rowCell->seeds1, rowCell->leeches1 },
        { rowCell->card2, rowCell->cover2, rowCell->lang2, rowCell->stats2, rowCell->title2, rowCell->size2, rowCell->statsBox2, rowCell->seeds2, rowCell->leeches2 },
        { rowCell->card3, rowCell->cover3, rowCell->lang3, rowCell->stats3, rowCell->title3, rowCell->size3, rowCell->statsBox3, rowCell->seeds3, rowCell->leeches3 },
        { rowCell->card4, rowCell->cover4, rowCell->lang4, rowCell->stats4, rowCell->title4, rowCell->size4, rowCell->statsBox4, rowCell->seeds4, rowCell->leeches4 },
        { rowCell->card5, rowCell->cover5, rowCell->lang5, rowCell->stats5, rowCell->title5, rowCell->size5, rowCell->statsBox5, rowCell->seeds5, rowCell->leeches5 }
    };

    for (int i = 0; i < 6; ++i) {
        size_t gameIdx = static_cast<size_t>(row * 6 + i);
        if (gameIdx < parent_->filteredFavorites_.size()) {
            const auto& game = parent_->filteredFavorites_[gameIdx];
            
            cards[i].card->setVisibility(brls::Visibility::VISIBLE);
            cards[i].card->setFocusable(true);
            
            // One line with an ellipsis; scrolls in full while the card is focused
            brls::Label* titleLabel = cards[i].title;
            titleLabel->setText(cleanTitle(game.title));
            cards[i].size->setText(game.size);

            // Clear subscriptions from recycled cell
            cards[i].card->getFocusEvent()->clear();
            cards[i].card->getFocusLostEvent()->clear();

            cards[i].card->getFocusEvent()->subscribe([titleLabel, row, i](brls::View* v) {
                if (v->isFocused()) {
                    GameRowCell::s_lastFocusedColumn = i;
                    net::ImageDownloader::instance().setFocusedPosition(row, i);
                }
                titleLabel->setAnimated(true);
            });
            cards[i].card->getFocusLostEvent()->subscribe([titleLabel](brls::View*) {
                titleLabel->setAnimated(false);
            });
            
            GameLangBadge badge = getGameLangBadge(game.interface_lang, brls::Application::getLocale());
            if (!badge.text.empty()) {
                cards[i].lang->setVisibility(brls::Visibility::VISIBLE);
                cards[i].lang->setText("  " + badge.text + "  ");
                cards[i].lang->setBackgroundColor(badge.color);
            } else {
                cards[i].lang->setVisibility(brls::Visibility::GONE);
            }

            cards[i].stats->setVisibility(brls::Visibility::GONE);

            cards[i].size->setText(game.size);
            const auto statsData = catalog::GameStatsManager::instance().getAnyStats(game.topic_id);
            if (cards[i].statsBox) {
                if (statsData && (statsData->seeds > 0 || statsData->leeches > 0)) {
                    cards[i].statsBox->setVisibility(brls::Visibility::VISIBLE);
                    if (cards[i].seeds) cards[i].seeds->setText(std::to_string(statsData->seeds));
                    if (cards[i].leeches) cards[i].leeches->setText(std::to_string(statsData->leeches));
                } else {
                    cards[i].statsBox->setVisibility(brls::Visibility::GONE);
                }
            }
            
            setImageFromHTTPS(cards[i].cover, game.cover, rowCell->imageToken, "romfs:/img/cover_blank.png", false, "", row, i);
            
            cards[i].card->registerAction("app/actions/toggle_favorite"_i18n, brls::ControllerButton::BUTTON_Y, [this, game](brls::View* view) {
                bool fav = catalog::FavoritesManager::instance().toggleFavorite(game);
                brls::Application::notify(fav ? "app/favorites/added"_i18n : "app/favorites/removed"_i18n);
                if (parent_) parent_->filterFavorites();
                return true;
            });

            cards[i].card->registerAction("app/favorites/action_tags"_i18n, brls::ControllerButton::BUTTON_START, [this, game](brls::View* view) {
                ui::openFavoriteTagsDialog(game, [this]() {
                    if (parent_) parent_->filterFavorites();
                });
                return true;
            });

            cards[i].card->registerClickAction([game](brls::View* view) {
                brls::Application::pushActivity(new GameDetailView(game));
                return true;
            });
        } else {
            cards[i].card->setVisibility(brls::Visibility::INVISIBLE);
            cards[i].card->setFocusable(false);
            cards[i].card->getFocusEvent()->clear();
            cards[i].card->getFocusLostEvent()->clear();
            cards[i].card->registerClickAction([](brls::View*) { return false; });
            cards[i].card->registerAction("", brls::ControllerButton::BUTTON_Y, [](brls::View*) { return false; });
            cards[i].card->registerAction("", brls::ControllerButton::BUTTON_START, [](brls::View*) { return false; });
        }
    }
    
    return rowCell;
}

} // namespace ui
