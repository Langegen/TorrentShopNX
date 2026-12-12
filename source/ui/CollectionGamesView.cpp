#include "CollectionGamesView.hpp"
#include "EmptyState.hpp"
#include "GameDetailView.hpp"
#include "FavoritesManager.hpp"
#include "FilterSortDialog.hpp"
#include "style/HeaderHints.hpp"
#include "TouchFastScrollbar.hpp"
#include "VirtualKeyboard.hpp"
#include "../catalog/filter_manager.hpp"
#include "../utils/log.h"
#include "../installer/installed_ports.h"

#include <cstdio>
#include <algorithm>

extern std::vector<Game> g_games;

namespace ui {

// COLLECTIONGAMEROWCELL IMPLEMENTATION
int CollectionGameRowCell::s_lastFocusedColumn = 0;

CollectionGameRowCell::CollectionGameRowCell() {
    this->inflateFromXMLRes("xml/collection_grid_cell.xml");

    brls::Box* cards[] = { card0, card1, card2, card3, card4, card5 };
    for (int i = 0; i < 6; ++i) {
        if (cards[i]) {
            cards[i]->getFocusEvent()->subscribe([i](brls::View* v) {
                if (v->isFocused()) {
                    s_lastFocusedColumn = i;
                }
            });
        }
    }
}

CollectionGameRowCell::~CollectionGameRowCell() {
    if (imageToken) *imageToken = false;
}

CollectionGameRowCell* CollectionGameRowCell::create() {
    return new CollectionGameRowCell();
}

void CollectionGameRowCell::prepareForReuse() {
    brls::RecyclerCell::prepareForReuse();

    if (imageToken) {
        *imageToken = false;
        imageToken.reset();
    }

    brls::Box* cards[] = { card0, card1, card2, card3, card4, card5 };
    brls::Label* titles[] = { title0, title1, title2, title3, title4, title5 };

    for (int i = 0; i < 6; ++i) {
        if (cards[i]) {
            if (cards[i]->isFocused()) {
                cards[i]->onFocusLost();
            }
            cards[i]->setHighlighted(false);
            cards[i]->setHighlightProgress(0.0f);
        }
        if (titles[i]) {
            titles[i]->setAnimated(false);
        }
    }
}

brls::View* CollectionGameRowCell::getDefaultFocus() {
    brls::Box* cards[] = { card0, card1, card2, card3, card4, card5 };
    if (s_lastFocusedColumn >= 0 && s_lastFocusedColumn < 6) {
        if (cards[s_lastFocusedColumn] &&
            cards[s_lastFocusedColumn]->getVisibility() == brls::Visibility::VISIBLE) {
            return cards[s_lastFocusedColumn];
        }
    }
    for (auto* card : cards) {
        if (card && card->getVisibility() == brls::Visibility::VISIBLE) return card;
    }
    return nullptr;
}

// COLLECTIONGAMESVIEW IMPLEMENTATION
CollectionGamesView::CollectionGamesView(const catalog::CollectionInfo& info,
                                         const catalog::FilterSortState& initialFilter,
                                         const std::string& filterBadgeLabel)
    : info_(info),
      filterState_(initialFilter),
      filterBadgeLabel_(filterBadgeLabel),
      alive_flag_(std::make_shared<std::atomic<bool>>(true)) {
}

CollectionGamesView::~CollectionGamesView() {
    *alive_flag_ = false;
}

void CollectionGamesView::updateHeaderTitle() {
    if (!headerTitle) return;
    std::string base = brls::getStr("app/collections/collection_prefix", info_.getName());
    headerTitle->setSingleLine(true);
    headerTitle->setText(filterBadgeLabel_.empty() ? base : (base + " \xC2\xB7 " + filterBadgeLabel_));
}

void CollectionGamesView::onContentAvailable() {
    updateHeaderTitle();
    statsHint->setText(brls::getStr("app/collections/games_count", "..."));

    if (headerTitle) {
        headerTitle->addGestureRecognizer(new brls::TapGestureRecognizer(headerTitle, [this]() {
            auto alive = alive_flag_;
            ui::openTextInput([this, alive](std::string query) {
                if (!alive->load()) return;
                filterState_.searchQuery = query;
                filterBadgeLabel_.clear();
                updateHeaderTitle();
                rebuildDisplay();
            }, "app/actions/search"_i18n, "app/collections/search_hint"_i18n, 64, filterState_.searchQuery);
        }));
    }

    if (statsHint) {
        statsHint->addGestureRecognizer(new brls::TapGestureRecognizer(statsHint, [this]() {
            auto catalog = getCatalogSnapshot();
            FilterSortDialog::show(filterState_, *catalog, [this](const catalog::FilterSortState& newState) {
                filterState_ = newState;
                filterBadgeLabel_.clear();
                updateHeaderTitle();
                rebuildDisplay();
            }, [this]() {
                resetFilters();
            });
        }));
    }

    this->registerAction("app/actions/search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View* view) {
        auto alive = alive_flag_;
        ui::openTextInput([this, alive](std::string query) {
            if (!alive->load()) return;
            filterState_.searchQuery = query;
            filterBadgeLabel_.clear();
            updateHeaderTitle();
            rebuildDisplay();
        }, "app/actions/search"_i18n, "app/collections/search_hint"_i18n, 64, filterState_.searchQuery);
        return true;
    });

    this->registerAction("app/homebrew/hint_sort"_i18n, brls::ControllerButton::BUTTON_Y, [this](brls::View* view) {
        if (filterState_.sort == catalog::SortOption::DEFAULT) {
            filterState_.sort = catalog::SortOption::TITLE_ASC;
            brls::Application::notify("app/filter/sort_title_asc"_i18n);
        } else if (filterState_.sort == catalog::SortOption::TITLE_ASC) {
            filterState_.sort = catalog::SortOption::SIZE_DESC;
            brls::Application::notify("app/filter/sort_size_desc"_i18n);
        } else if (filterState_.sort == catalog::SortOption::SIZE_DESC) {
            filterState_.sort = catalog::SortOption::YEAR_DESC;
            brls::Application::notify("app/filter/sort_year_desc"_i18n);
        } else {
            filterState_.sort = catalog::SortOption::DEFAULT;
            brls::Application::notify("app/filter/sort_default"_i18n);
        }
        rebuildDisplay();
        return true;
    });

    this->registerAction("", brls::ControllerButton::BUTTON_RB, [this](brls::View* view) {
        auto catalog = getCatalogSnapshot();
        FilterSortDialog::show(filterState_, *catalog, [this](const catalog::FilterSortState& newState) {
            filterState_ = newState;
            filterBadgeLabel_.clear();
            updateHeaderTitle();
            rebuildDisplay();
        }, [this]() {
            resetFilters();
        });
        return true;
    }, true /* hidden */);

    this->registerAction("", brls::ControllerButton::BUTTON_LB, [this](brls::View* view) {
        resetFilters();
        return true;
    }, true /* hidden */);

    recycler->registerCell("Row", []() { return CollectionGameRowCell::create(); });
    recycler->setDataSource(new GamesDataSource(this));
    TouchFastScrollbar::attach(recycler, [this](float t) -> std::string {
        if (displayIdx_.empty()) return "";
        const size_t pos = std::min(displayIdx_.size() - 1,
            static_cast<size_t>(t * static_cast<float>(displayIdx_.size() - 1)));
        const int orig = displayIdx_[pos];
        if (orig < 0 || static_cast<size_t>(orig) >= matchedGames_.size()) return "";
        const std::string& rawTitle = !matchedGames_[orig].title.empty()
            ? matchedGames_[orig].title
            : (static_cast<size_t>(orig) < entries_.size() ? entries_[orig].title : std::string());
        if (filterState_.sort == catalog::SortOption::TITLE_ASC ||
            filterState_.sort == catalog::SortOption::TITLE_DESC) {
            return extractSortInitial(cleanTitle(rawTitle));
        }
        if (filterState_.sort == catalog::SortOption::YEAR_DESC && !matchedGames_[orig].year.empty()) {
            return matchedGames_[orig].year;
        }
        return std::to_string(pos + 1);
    });
    recycler->setVisibility(brls::Visibility::GONE);

    loadAndShow();
}

void CollectionGamesView::loadAndShow() {
    if (loading_) return;
    loading_ = true;

    loadingLabel->setText("app/common/loading"_i18n);
    loadingLabel->setVisibility(brls::Visibility::VISIBLE);
    recycler->setVisibility(brls::Visibility::GONE);

    std::shared_ptr<std::atomic<bool>> flag = alive_flag_;
    catalog::CollectionInfo info = info_;

    brls::async([this, flag, info]() {
        auto catalog = getCatalogSnapshot();
        std::vector<catalog::CollectionEntry> entries;
        bool from_cache = true;
        bool ok = catalog::CollectionsManager::instance().loadCollection(info, entries, from_cache);

        if (!flag->load()) return;

        std::vector<Game> matchedGames(entries.size());
        catalog::CollectionMatchIndex matchIndex;

        if (ok && !entries.empty()) {
            if (info.id == "ports_homebrew") {
                // Direct O(1) matching from catalog snapshot (where isHomebrewGame is true)
                size_t entryIdx = 0;
                for (const auto& g : *catalog) {
                    if (isHomebrewGame(g) && entryIdx < entries.size()) {
                        matchedGames[entryIdx] = g;
                        entryIdx++;
                    }
                }
            } else {
                matchIndex = catalog::buildMatchIndex(*catalog);
                for (size_t i = 0; i < entries.size(); ++i) {
                    if (!flag->load()) return;
                    const Game* matched = catalog::matchWithIndex(matchIndex, entries[i]);
                    if (matched) {
                        matchedGames[i] = *matched;
                    }
                }
            }
        }

        if (!flag->load()) return;

        brls::sync([this, flag, ok, catalog, entries = std::move(entries),
                    matchedGames = std::move(matchedGames),
                    matchIndex = std::move(matchIndex), from_cache]() mutable {
            if (!flag->load()) return;
            loading_ = false;

            if (!ok) {
                showEmpty(true);
                return;
            }

            catalogSnapshot_ = catalog;
            entries_ = std::move(entries);
            matchedGames_ = std::move(matchedGames);
            matchedComputed_.assign(entries_.size(), true);
            matchIndex_ = std::move(matchIndex);

            if (entries_.empty()) {
                showEmpty(false);
                return;
            }

            loadingLabel->setVisibility(brls::Visibility::GONE);
            recycler->setVisibility(brls::Visibility::VISIBLE);

            rebuildDisplay();

            util::logLine("CollectionGamesView: loaded " + std::to_string(entries_.size()) +
                          " entries for " + info_.id +
                          (from_cache ? " (cache)" : " (network)"));
        });
    });
}

void CollectionGamesView::ensureAllMatches() {
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (!matchedComputed_[i]) {
            const Game* matched = catalog::matchWithIndex(matchIndex_, entries_[i]);
            if (matched) {
                matchedGames_[i] = *matched;
            }
            matchedComputed_[i] = true;
        }
    }
}

void CollectionGamesView::rebuildDisplay() {
    ensureAllMatches();

    displayIdx_.clear();
    displayIdx_.reserve(entries_.size());

    auto& fm = catalog::FavoritesManager::instance();

    for (size_t i = 0; i < entries_.size(); ++i) {
        Game effectiveGame = matchedGames_[i];
        if (effectiveGame.title.empty()) {
            effectiveGame.title = entries_[i].title;
            effectiveGame.title_id = entries_[i].title_id;
        }

        bool isFav = filterState_.onlyFavorites ? fm.isFavorite(effectiveGame) : false;

        // Check if game passes the filter state
        if (catalog::matchesGameFilter(effectiveGame, filterState_, isFav)) {
            displayIdx_.push_back(static_cast<int>(i));
        }
    }

    if (filterState_.sort != catalog::SortOption::DEFAULT) {
        // compareGames() only looks at sort_key, sizes, years and stats, so
        // the per-compare Game copies with the entry title filled in were
        // wasted work.
        catalog::sortGamesBy(displayIdx_, filterState_.sort, [this](int i) { return &matchedGames_[i]; });
    }

    std::string countStr;
    if (displayIdx_.size() != entries_.size()) {
        countStr = brls::getStr("app/collections/shown_of", std::to_string(displayIdx_.size()), std::to_string(entries_.size()));
    } else {
        countStr = brls::getStr("app/collections/games_count", std::to_string(displayIdx_.size()));
    }
    statsHint->setText(ui::style::headerMeta(countStr, {
        ui::style::buttonHint(brls::ControllerButton::BUTTON_LB, "app/header_hint/reset"_i18n),
        ui::style::buttonHint(brls::ControllerButton::BUTTON_RB, "app/header_hint/filter"_i18n)
    }));

    if (recycler && recycler->getVisibility() == brls::Visibility::VISIBLE) {
        CollectionGameRowCell::s_lastFocusedColumn = 0;
        recycler->setDefaultCellFocus(brls::IndexPath(0, 0));
        recycler->resetScrollToTop();
        recycler->reloadData();
        brls::Application::giveFocus(recycler);
    }
}

void CollectionGamesView::resetFilters() {
    filterState_.reset();
    filterBadgeLabel_.clear();
    updateHeaderTitle();
    rebuildDisplay();
    brls::Application::notify("app/catalog/filters_reset"_i18n);
}

// DATASOURCE IMPLEMENTATION
int CollectionGamesView::GamesDataSource::numberOfRows(brls::RecyclerFrame* recycler, int section) {
    return (static_cast<int>(parent_->displayIdx_.size()) + 5) / 6;
}

brls::RecyclerCell* CollectionGamesView::GamesDataSource::cellForRow(
    brls::RecyclerFrame* recycler, brls::IndexPath index) {
    CollectionGameRowCell* rowCell =
        dynamic_cast<CollectionGameRowCell*>(recycler->dequeueReusableCell("Row"));
    if (!rowCell) return nullptr;

    if (rowCell->imageToken) *(rowCell->imageToken) = false;
    rowCell->imageToken = std::make_shared<bool>(true);

    int row = index.row;

    struct CardRefs {
        brls::Box* card;
        brls::Image* cover;
        brls::Label* meta;
        brls::Label* lang;
        brls::Label* stats;
        brls::Label* title;
        brls::Label* size;
        brls::Box* statsBox;
        brls::Label* seeds;
        brls::Label* leeches;
    } cards[6];

    try {
        cards[0] = { rowCell->card0, rowCell->cover0, rowCell->meta0, rowCell->lang0, rowCell->stats0, rowCell->title0, rowCell->size0, rowCell->statsBox0, rowCell->seeds0, rowCell->leeches0 };
        cards[1] = { rowCell->card1, rowCell->cover1, rowCell->meta1, rowCell->lang1, rowCell->stats1, rowCell->title1, rowCell->size1, rowCell->statsBox1, rowCell->seeds1, rowCell->leeches1 };
        cards[2] = { rowCell->card2, rowCell->cover2, rowCell->meta2, rowCell->lang2, rowCell->stats2, rowCell->title2, rowCell->size2, rowCell->statsBox2, rowCell->seeds2, rowCell->leeches2 };
        cards[3] = { rowCell->card3, rowCell->cover3, rowCell->meta3, rowCell->lang3, rowCell->stats3, rowCell->title3, rowCell->size3, rowCell->statsBox3, rowCell->seeds3, rowCell->leeches3 };
        cards[4] = { rowCell->card4, rowCell->cover4, rowCell->meta4, rowCell->lang4, rowCell->stats4, rowCell->title4, rowCell->size4, rowCell->statsBox4, rowCell->seeds4, rowCell->leeches4 };
        cards[5] = { rowCell->card5, rowCell->cover5, rowCell->meta5, rowCell->lang5, rowCell->stats5, rowCell->title5, rowCell->size5, rowCell->statsBox5, rowCell->seeds5, rowCell->leeches5 };
    } catch (const std::exception& e) {
        brls::Logger::error("CollectionGamesDataSource: EXCEPTION resolving BRLS_BIND variables: {}", e.what());
        return rowCell;
    } catch (...) {
        brls::Logger::error("CollectionGamesDataSource: UNKNOWN EXCEPTION resolving BRLS_BIND variables");
        return rowCell;
    }

    for (int i = 0; i < 6; ++i) {
        size_t slot = static_cast<size_t>(row * 6 + i);
        if (slot < parent_->displayIdx_.size()) {
            try {
                brls::Box* cardBox = cards[i].card;
                if (!cardBox) continue;

                int idx = parent_->displayIdx_[slot];
                const auto& entry = parent_->entries_[idx];

                cardBox->setVisibility(brls::Visibility::VISIBLE);
                cardBox->setFocusable(true);

                // One line with an ellipsis; scrolls in full while the card is focused
                brls::Label* titleLabel = cards[i].title;
                titleLabel->setText(entry.title);

                cardBox->getFocusEvent()->clear();
                cardBox->getFocusLostEvent()->clear();

                cardBox->getFocusEvent()->subscribe([titleLabel, row, i](brls::View* v) {
                    if (v->isFocused()) {
                        CollectionGameRowCell::s_lastFocusedColumn = i;
                        net::ImageDownloader::instance().setFocusedPosition(row, i);
                    }
                    titleLabel->setAnimated(true);
                });
                cardBox->getFocusLostEvent()->subscribe([titleLabel](brls::View*) {
                    titleLabel->setAnimated(false);
                });

                // Metacritic badge (top-right of the cover)
                brls::Label* metaLabel = cards[i].meta;
                if (metaLabel) {
                    if (entry.has_metacritic) {
                        char buf[16];
                        std::snprintf(buf, sizeof(buf), " %.0f ", entry.metacritic);
                        metaLabel->setText(buf);
                        NVGcolor color = entry.metacritic >= 75.0 ? nvgRGB(0x66, 0xCC, 0x33)
                                       : entry.metacritic >= 50.0 ? nvgRGB(0xFF, 0xCC, 0x33)
                                                                  : nvgRGB(0xFF, 0x33, 0x00);
                        metaLabel->setBackgroundColor(color);
                        metaLabel->setVisibility(brls::Visibility::VISIBLE);
                    } else {
                        metaLabel->setVisibility(brls::Visibility::GONE);
                    }
                }

                // Fast indexed match (O(1) by title_id or single normalized scan)
                if (!parent_->matchedComputed_[idx]) {
                    const Game* matched = catalog::matchWithIndex(parent_->matchIndex_, entry);
                    if (matched) {
                        parent_->matchedGames_[idx] = *matched;
                    }
                    parent_->matchedComputed_[idx] = true;
                }

                bool hasMatch = parent_->matchedComputed_[idx] &&
                                !parent_->matchedGames_[idx].title.empty();

                brls::Label* statsLabel = cards[i].stats;
                if (statsLabel) {
                    statsLabel->setVisibility(brls::Visibility::GONE);
                }

                brls::Label* sizeLabel = cards[i].size;
                if (sizeLabel) {
                    std::string sizeText = hasMatch ? parent_->matchedGames_[idx].size : "";
                    // Port installed by the auto-installer (manifest list is cached in memory).
                    if (hasMatch && isHomebrewGame(parent_->matchedGames_[idx]) &&
                        installer::InstalledPorts::instance().isInstalled(parent_->matchedGames_[idx].topic_id,
                                                                          parent_->matchedGames_[idx].title)) {
                        sizeText = "app/detail/in_library"_i18n + (sizeText.empty() ? "" : " · " + sizeText);
                    }
                    sizeLabel->setText(sizeText);
                }

                brls::Box* statsBox = cards[i].statsBox;
                if (statsBox) {
                    if (hasMatch) {
                        const auto statsData = catalog::GameStatsManager::instance().getAnyStats(parent_->matchedGames_[idx].topic_id);
                        if (statsData && (statsData->seeds > 0 || statsData->leeches > 0)) {
                            statsBox->setVisibility(brls::Visibility::VISIBLE);
                            if (cards[i].seeds) cards[i].seeds->setText(std::to_string(statsData->seeds));
                            if (cards[i].leeches) cards[i].leeches->setText(std::to_string(statsData->leeches));
                        } else {
                            statsBox->setVisibility(brls::Visibility::GONE);
                        }
                    } else {
                        statsBox->setVisibility(brls::Visibility::GONE);
                    }
                }

                brls::Label* langLabel = cards[i].lang;
                if (langLabel) {
                    if (hasMatch) {
                        GameLangBadge badge = getGameLangBadge(parent_->matchedGames_[idx], getActiveBadgeLocale(), brls::Application::getLocale());
                        if (!badge.text.empty()) {
                            langLabel->setVisibility(brls::Visibility::VISIBLE);
                            langLabel->setText("  " + badge.text + "  ");
                            langLabel->setBackgroundColor(badge.color);
                        } else {
                            langLabel->setVisibility(brls::Visibility::GONE);
                        }
                    } else {
                        langLabel->setVisibility(brls::Visibility::GONE);
                    }
                }

                std::string coverUrl = hasMatch ? parent_->matchedGames_[idx].cover : "";
                if (i == 0 && parent_->coverLogBudget_ > 0) {
                    parent_->coverLogBudget_--;
                    util::logLine("collections: covers row=" + std::to_string(row) +
                                  " url=" + (coverUrl.empty() ? "(none)" : coverUrl));
                }
                setImageFromHTTPS(cards[i].cover, coverUrl,
                                  rowCell->imageToken, "romfs:/img/cover_blank.png",
                                  false, "", row, i);

                Game matchedCopy;
                if (hasMatch) matchedCopy = parent_->matchedGames_[idx];

                if (hasMatch) {
                    cardBox->registerAction("app/actions/toggle_favorite"_i18n, brls::ControllerButton::BUTTON_Y, [matchedCopy](brls::View* view) {
                        bool fav = catalog::FavoritesManager::instance().toggleFavorite(matchedCopy);
                        brls::Application::notify(fav ? "app/favorites/added"_i18n : "app/favorites/removed"_i18n);
                        return true;
                    });
                } else {
                    cardBox->registerAction("", brls::ControllerButton::BUTTON_Y, [](brls::View*) { return false; });
                }

                cardBox->registerClickAction([matchedCopy, hasMatch](brls::View*) {
                    if (hasMatch) {
                        brls::Application::pushActivity(new GameDetailView(matchedCopy));
                    } else {
                        brls::Application::notify("app/collections/not_found_in_catalog"_i18n);
                    }
                    return true;
                });
            } catch (const std::exception& e) {
                brls::Logger::error("CollectionGamesDataSource: EXCEPTION in card setup {}: {}", i, e.what());
            } catch (...) {
                brls::Logger::error("CollectionGamesDataSource: UNKNOWN EXCEPTION in card setup {}", i);
            }
        } else {
            try {
                if (cards[i].card) {
                    cards[i].card->setVisibility(brls::Visibility::INVISIBLE);
                    cards[i].card->setFocusable(false);
                    cards[i].card->getFocusEvent()->clear();
                    cards[i].card->getFocusLostEvent()->clear();
                    cards[i].card->registerClickAction([](brls::View*) { return false; });
                    cards[i].card->registerAction("", brls::ControllerButton::BUTTON_Y, [](brls::View*) { return false; });
                }
            } catch (...) {}
        }
    }

    return rowCell;
}

} // namespace ui

namespace ui {

// Empty collection or a failed download of its list
void CollectionGamesView::showEmpty(bool failed) {
    if (loadingLabel) loadingLabel->setVisibility(brls::Visibility::GONE);
    if (recycler) recycler->setVisibility(brls::Visibility::GONE);
    if (!emptyHolder) return;
    emptyHolder->clearViews();
    auto* state = new EmptyState();
    if (failed) {
        state->setContent(DashboardIcon::Kind::CloudError, "app/empty/load_failed_title"_i18n, "app/empty/load_failed_sub"_i18n);
    } else {
        state->setContent(DashboardIcon::Kind::GameCards, "app/empty/collection_title"_i18n, "app/empty/collection_sub"_i18n);
    }
    emptyHolder->addView(state);
    emptyHolder->setVisibility(brls::Visibility::VISIBLE);
    brls::Application::giveFocus(state->actionView());
}

} // namespace ui
