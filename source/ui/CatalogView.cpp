#include "CatalogView.hpp"
#include "EmptyState.hpp"
#include "style/HeaderHints.hpp"
#include "GameDetailView.hpp"
#include "FavoritesManager.hpp"
#include "FilterSortDialog.hpp"
#include "ThemeManager.hpp"
#include "TouchFastScrollbar.hpp"
#include "VirtualKeyboard.hpp"
#include "../catalog/filter_manager.hpp"
#include "../utils/i18n_plural.h"
#include "../utils/log.h"
#include <sstream>
#include <set>
#include <algorithm>
#include "../config/config.h"

extern std::vector<Game> g_games;

namespace ui {

CatalogView* g_activeCatalogView = nullptr;
std::shared_ptr<bool> g_catalogViewAliveToken;

int GameRowCell::s_lastFocusedColumn = 0;

// GAMEROWCELL IMPLEMENTATION
GameRowCell::GameRowCell() {
    this->inflateFromXMLRes("xml/catalog_cell.xml");
    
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

GameRowCell::~GameRowCell() {
    if (imageToken) *imageToken = false;
}

GameRowCell* GameRowCell::create() {
    brls::Logger::info("GameRowCell: create() called");
    GameRowCell* cell = new GameRowCell();
    brls::Logger::info("GameRowCell: create() done");
    return cell;
}

void GameRowCell::prepareForReuse() {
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

brls::View* GameRowCell::getDefaultFocus() {
    brls::Box* cards[] = { card0, card1, card2, card3, card4, card5 };
    if (s_lastFocusedColumn >= 0 && s_lastFocusedColumn < 6) {
        if (cards[s_lastFocusedColumn] && cards[s_lastFocusedColumn]->getVisibility() == brls::Visibility::VISIBLE) {
            return cards[s_lastFocusedColumn];
        }
    }
    for (auto* card : cards) {
        if (card && card->getVisibility() == brls::Visibility::VISIBLE) return card;
    }
    return nullptr;
}

// CATALOGVIEW IMPLEMENTATION
CatalogView::CatalogView(const std::string& searchQuery) {
    filterState_.sort = catalog::SortOption::DEFAULT;
    if (!searchQuery.empty()) {
        filterState_.searchQuery = searchQuery;
    }
}

CatalogView::CatalogView(const catalog::FilterSortState& initialFilter, const std::string& filterBadgeLabel)
    : filterState_(initialFilter), filterBadgeLabel_(filterBadgeLabel) {
}

size_t CatalogView::totalGamesCount() const {
    size_t total = 0;
    for (const auto& s : sections_) total += s.games.size();
    return total;
}

void CatalogView::updateHeaderTitle() {
    if (!headerTitle) return;
    headerTitle->setSingleLine(true);
    std::string badge = filterBadgeLabel_;
    if (badge.empty() && catalog::hasEffectiveSearchQuery(filterState_.searchQuery)) {
        std::string q = filterState_.searchQuery;
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.front()))) q.erase(q.begin());
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.back()))) q.pop_back();
        badge = q;
    }
    headerTitle->setText(badge.empty()
        ? "app/catalog/title"_i18n
        : ("app/catalog/title"_i18n + " \xC2\xB7 " + badge));
}

void CatalogView::onContentAvailable() {
    brls::Logger::info("CatalogView: onContentAvailable start");

    updateHeaderTitle();

    const bool hasFilters = !filterState_.searchQuery.empty() ||
                            !filterState_.genre.empty() ||
                            !filterState_.genres.empty() ||
                            filterState_.lang != catalog::LanguageFilter::ALL ||
                            !filterState_.langs.empty() ||
                            filterState_.onlyFavorites ||
                            filterState_.onlyRomsets ||
                            filterState_.onlyPortable ||
                            !filterState_.year.empty() ||
                            !filterState_.years.empty() ||
                            filterState_.players != catalog::PlayersFilter::ALL ||
                            !filterState_.playersList.empty();

    catalogSnapshot_ = getCatalogSnapshot();

    if (!hasFilters) {
        // Pre-populate with non-homebrew games, sorted alphabetically by default
        sections_.clear();
        std::vector<const Game*> allOfficial;
        allOfficial.reserve(catalogSnapshot_->size());
        for (const auto& g : *catalogSnapshot_) {
            if (!isHomebrewGame(g)) {
                allOfficial.push_back(&g);
            }
        }

        catalog::SortOption sortOpt = (filterState_.sort == catalog::SortOption::DEFAULT)
            ? catalog::SortOption::TITLE_ASC
            : filterState_.sort;

        catalog::sortGamesBy(allOfficial, sortOpt, [](const Game* g) { return g; });
        if (!allOfficial.empty()) {
            sections_.push_back({"", "", SectionHeaderStyle::Primary, std::move(allOfficial)});
        }

        std::string countStr = brls::getStr("app/catalog/games_count", std::to_string(totalGamesCount()));
        statsHint->setText(ui::style::headerMeta(countStr, {
            ui::style::buttonHint(brls::ControllerButton::BUTTON_LT, brls::ControllerButton::BUTTON_RT, "app/header_hint/jump_az"_i18n),
            ui::style::buttonHint(brls::ControllerButton::BUTTON_LB, "app/header_hint/reset"_i18n),
            ui::style::buttonHint(brls::ControllerButton::BUTTON_RB, "app/header_hint/filter"_i18n)}));
    }

    if (headerTitle) {
        headerTitle->addGestureRecognizer(new brls::TapGestureRecognizer(headerTitle, [this]() {
            auto alive = alive_;
            ui::openTextInput([this, alive](std::string query) {
                if (!alive->load()) return;
                filterState_.searchQuery = query;
                filterBadgeLabel_.clear();
                updateHeaderTitle();
                filterCatalog();
            }, "app/actions/search"_i18n, "app/catalog/search_hint"_i18n, 64, filterState_.searchQuery);
        }));
    }

    if (statsHint) {
        statsHint->addGestureRecognizer(new brls::TapGestureRecognizer(statsHint, [this]() {
            auto catalog = getCatalogSnapshot();
            std::vector<Game> officialGames;
            officialGames.reserve(catalog->size());
            for (const auto& g : *catalog) {
                if (!isHomebrewGame(g)) officialGames.push_back(g);
            }
            FilterSortDialog::show(filterState_, officialGames, [this](const catalog::FilterSortState& newState) {
                filterState_ = newState;
                filterBadgeLabel_.clear();
                updateHeaderTitle();
                filterCatalog();
            }, [this]() {
                resetFilters();
            });
        }));
    }

    // Register search/filter action keys
    this->registerAction("app/actions/search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View* view) {
        auto alive = alive_;
        ui::openTextInput([this, alive](std::string query) {
            if (!alive->load()) return;
            filterState_.searchQuery = query;
            filterBadgeLabel_.clear();
            updateHeaderTitle();
            filterCatalog();
        }, "app/actions/search"_i18n, "app/catalog/search_hint"_i18n, 64, filterState_.searchQuery);
        return true;
    });

    this->registerAction("", brls::ControllerButton::BUTTON_RB, [this](brls::View* view) {
        auto catalog = getCatalogSnapshot();
        std::vector<Game> officialGames;
        officialGames.reserve(catalog->size());
        for (const auto& g : *catalog) {
            if (!isHomebrewGame(g)) officialGames.push_back(g);
        }
        FilterSortDialog::show(filterState_, officialGames, [this](const catalog::FilterSortState& newState) {
            filterState_ = newState;
            filterBadgeLabel_.clear();
            updateHeaderTitle();
            filterCatalog();
        }, [this]() {
            resetFilters();
        });
        return true;
    }, true);

    this->registerAction("", brls::ControllerButton::BUTTON_LB, [this](brls::View* view) {
        resetFilters();
        return true;
    }, true);

    this->registerAction("", brls::ControllerButton::BUTTON_RT, [this](brls::View* view) {
        jumpToNextLetter(true);
        return true;
    }, true /* hidden */);

    this->registerAction("", brls::ControllerButton::BUTTON_LT, [this](brls::View* view) {
        jumpToNextLetter(false);
        return true;
    }, true /* hidden */);

    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_RIGHT_BRACKET, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View* view) {
        jumpToNextLetter(true);
        return true;
    });

    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_LEFT_BRACKET, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View* view) {
        jumpToNextLetter(false);
        return true;
    });

    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_PAGE_DOWN, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View* view) {
        jumpToNextLetter(true);
        return true;
    });

    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_PAGE_UP, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View* view) {
        jumpToNextLetter(false);
        return true;
    });

    // Configure recycler
    brls::Logger::info("CatalogView: registering recycler cell");
    recycler->registerCell("Row", []() { return new NoLineRowCell<GameRowCell>(); });
    recycler->registerCell("SectionHeader", []() { return new SectionHeaderCell(); });
    brls::Logger::info("CatalogView: cell registered");
    brls::Logger::info("CatalogView: sections populated, count=%d", (int)totalGamesCount());
    brls::Logger::info("CatalogView: recycler layouted? creating DataSource...");
    auto* ds = new CatalogDataSource(this);
    brls::Logger::info("CatalogView: DataSource created, calling setDataSource");
    GameRowCell::s_lastFocusedColumn = 0;
    recycler->setDefaultCellFocus(brls::IndexPath(0, 0));
    recycler->setDataSource(ds);
    TouchFastScrollbar::attach(recycler, [this](float t) -> std::string {
        const size_t total = totalGamesCount();
        if (total == 0) return "";
        size_t target = std::min(total - 1, static_cast<size_t>(t * static_cast<float>(total - 1)));
        const size_t globalOneBased = target + 1;
        const Game* found = nullptr;
        for (const auto& sec : sections_) {
            if (target < sec.games.size()) {
                found = sec.games[target];
                break;
            }
            target -= sec.games.size();
        }
        if (!found) return "";
        const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);
        if (hasSearch && filterState_.sort == catalog::SortOption::DEFAULT) {
            return std::to_string(globalOneBased);
        }
        const catalog::SortOption effectiveSort = (filterState_.sort == catalog::SortOption::DEFAULT)
            ? catalog::SortOption::TITLE_ASC
            : filterState_.sort;
        if (effectiveSort == catalog::SortOption::TITLE_ASC ||
            effectiveSort == catalog::SortOption::TITLE_DESC) {
            return extractSortInitial(cleanTitle(found->title));
        }
        if (effectiveSort == catalog::SortOption::YEAR_DESC && !found->year.empty()) {
            return found->year;
        }
        return std::to_string(globalOneBased);
    });
    brls::Logger::info("CatalogView: data source set, constructor done");
    // RecyclerFrame will call reloadData() on its first onLayout()
    if (hasFilters) {
        filterCatalog();
    }
}

void CatalogView::filterCatalog() {
    sections_.clear();
    auto& fm = catalog::FavoritesManager::instance();
    size_t totalNonHomebrew = 0;
    catalogSnapshot_ = getCatalogSnapshot();

    const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);
    std::vector<catalog::ScoredSearchItem<const Game*>> exactScored;
    std::vector<catalog::ScoredSearchItem<const Game*>> similarScored;

    for (const auto& game : *catalogSnapshot_) {
        if (isHomebrewGame(game)) continue;
        ++totalNonHomebrew;
        bool isFav = filterState_.onlyFavorites ? fm.isFavorite(game) : false;
        if (!catalog::matchesNonSearchFilters(game, filterState_, isFav)) {
            continue;
        }
        if (hasSearch) {
            auto match = catalog::evaluateGameSearch(game, filterState_.searchQuery);
            if (match.tier == catalog::search::SearchMatchTier::Exact) {
                exactScored.push_back({&game, match.score});
            } else if (match.tier == catalog::search::SearchMatchTier::Similar) {
                similarScored.push_back({&game, match.score});
            }
        } else {
            exactScored.push_back({&game, 0});
        }
    }

    std::vector<const Game*> exactGames;
    std::vector<const Game*> similarGames;
    catalog::finalizeSearchBuckets(
        exactScored, similarScored, exactGames, similarGames,
        filterState_.sort, hasSearch, catalog::SortOption::TITLE_ASC,
        [](const Game* g) { return g; });

    if (hasSearch) {
        if (!exactGames.empty()) {
            sections_.push_back({"app/search/exact_matches"_i18n, "", SectionHeaderStyle::Primary, std::move(exactGames)});
        }
        if (!similarGames.empty()) {
            const bool noExact = sections_.empty();
            sections_.push_back({
                "app/search/similar_matches"_i18n,
                noExact ? "app/search/no_exact_matches"_i18n : "",
                noExact ? SectionHeaderStyle::Warning : SectionHeaderStyle::Secondary,
                std::move(similarGames)
            });
        }
    } else if (!exactGames.empty()) {
        sections_.push_back({"", "", SectionHeaderStyle::Primary, std::move(exactGames)});
    }

    const size_t shownCount = totalGamesCount();
    if (statsHint) {
        std::string countStr;
        if (shownCount != totalNonHomebrew) {
            countStr = brls::getStr("app/catalog/shown_of", std::to_string(shownCount), std::to_string(totalNonHomebrew));
        } else {
            countStr = brls::getStr("app/catalog/games_count", std::to_string(shownCount));
        }
        statsHint->setText(ui::style::headerMeta(countStr, {
            ui::style::buttonHint(brls::ControllerButton::BUTTON_LT, brls::ControllerButton::BUTTON_RT, "app/header_hint/jump_az"_i18n),
            ui::style::buttonHint(brls::ControllerButton::BUTTON_LB, "app/header_hint/reset"_i18n),
            ui::style::buttonHint(brls::ControllerButton::BUTTON_RB, "app/header_hint/filter"_i18n)}));
    }

    // Nothing matches the search or filters: offer to reset them
    if (emptyHolder && recycler) {
        const bool empty = (shownCount == 0);
        if (empty && !emptyState_) {
            emptyState_ = new EmptyState();
            emptyState_->setContent(DashboardIcon::Kind::Search, "app/empty/search_title"_i18n,
                                    "app/empty/search_sub"_i18n, "app/empty/reset_filters"_i18n,
                                    [this]() { resetFilters(); });
            emptyHolder->addView(emptyState_);
        }
        emptyHolder->setVisibility(empty ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        recycler->setVisibility(empty ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
        if (empty) {
            const auto& stack = brls::Application::getActivitiesStack();
            if (!stack.empty() && stack.back() == this && emptyState_->actionView()) {
                brls::Application::giveFocus(emptyState_->actionView());
            }
            return;
        }
    }

    focusedSection_ = 0;
    focusedRow_ = 0;
    focusedCol_ = 0;
    GameRowCell::s_lastFocusedColumn = 0;
    // Safely shift focus to recycler before reloading cells
    if (recycler) {
        recycler->setDefaultCellFocus(brls::IndexPath(0, 0));
        recycler->resetScrollToTop();
        recycler->reloadData();
        const auto& stack = brls::Application::getActivitiesStack();
        if (!stack.empty() && stack.back() == this) {
            brls::Application::giveFocus(this->recycler);
        }
    }
}

void CatalogView::resetFilters() {
    filterState_.reset();
    filterBadgeLabel_.clear();
    updateHeaderTitle();
    filterCatalog();
    brls::Application::notify("app/catalog/filters_reset"_i18n);
}

// DATASOURCE IMPLEMENTATION
int CatalogView::CatalogDataSource::numberOfSections(brls::RecyclerFrame* recycler) {
    return std::max(1, static_cast<int>(parent_->sections_.size()));
}

int CatalogView::CatalogDataSource::numberOfRows(brls::RecyclerFrame* recycler, int section) {
    if (section < 0 || section >= static_cast<int>(parent_->sections_.size())) return 0;
    return static_cast<int>((parent_->sections_[static_cast<size_t>(section)].games.size() + 5) / 6);
}

std::string CatalogView::CatalogDataSource::titleForHeader(brls::RecyclerFrame* recycler, int section) {
    if (section < 0 || section >= static_cast<int>(parent_->sections_.size())) return "";
    return parent_->sections_[static_cast<size_t>(section)].title;
}

float CatalogView::CatalogDataSource::heightForHeader(brls::RecyclerFrame* recycler, int section) {
    const std::string title = titleForHeader(recycler, section);
    return SectionHeaderCell::preferredHeight(!title.empty(), section == 0);
}

brls::RecyclerCell* CatalogView::CatalogDataSource::cellForHeader(brls::RecyclerFrame* recycler, int section) {
    auto* header = dynamic_cast<SectionHeaderCell*>(recycler->dequeueReusableCell("SectionHeader"));
    if (!header) header = new SectionHeaderCell();
    const std::string title = titleForHeader(recycler, section);
    if (!title.empty() && section >= 0 && section < static_cast<int>(parent_->sections_.size())) {
        const auto& sec = parent_->sections_[static_cast<size_t>(section)];
        header->configure(sec.title, util::pluralize("app/plural/games", static_cast<long long>(sec.games.size())),
                          sec.style, section == 0, sec.subtitle);
        header->setVisibility(brls::Visibility::VISIBLE);
        header->setHeight(heightForHeader(recycler, section));
    } else {
        header->setVisibility(brls::Visibility::GONE);
        header->setHeight(0.0f);
    }
    return header;
}

brls::RecyclerCell* CatalogView::CatalogDataSource::cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) {
    brls::RecyclerCell* genericCell = recycler->dequeueReusableCell("Row");
    
    GameRowCell* rowCell = dynamic_cast<GameRowCell*>(genericCell);

    if (!rowCell) {
        return genericCell;
    }

    if (rowCell->imageToken) *(rowCell->imageToken) = false;
    rowCell->imageToken = std::make_shared<bool>(true);

    int row = index.row;
    int globalRow = row;
    for (size_t s = 0; s < index.section && s < parent_->sections_.size(); ++s) {
        globalRow += static_cast<int>((parent_->sections_[s].games.size() + 5) / 6);
    }
    const std::vector<const Game*>* sectionGames =
        (index.section < parent_->sections_.size()) ? &parent_->sections_[index.section].games : nullptr;
    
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
    } cards[6];
    
    try {
        cards[0] = { rowCell->card0, rowCell->cover0, rowCell->lang0, rowCell->stats0, rowCell->title0, rowCell->size0, rowCell->statsBox0, rowCell->seeds0, rowCell->leeches0 };
        cards[1] = { rowCell->card1, rowCell->cover1, rowCell->lang1, rowCell->stats1, rowCell->title1, rowCell->size1, rowCell->statsBox1, rowCell->seeds1, rowCell->leeches1 };
        cards[2] = { rowCell->card2, rowCell->cover2, rowCell->lang2, rowCell->stats2, rowCell->title2, rowCell->size2, rowCell->statsBox2, rowCell->seeds2, rowCell->leeches2 };
        cards[3] = { rowCell->card3, rowCell->cover3, rowCell->lang3, rowCell->stats3, rowCell->title3, rowCell->size3, rowCell->statsBox3, rowCell->seeds3, rowCell->leeches3 };
        cards[4] = { rowCell->card4, rowCell->cover4, rowCell->lang4, rowCell->stats4, rowCell->title4, rowCell->size4, rowCell->statsBox4, rowCell->seeds4, rowCell->leeches4 };
        cards[5] = { rowCell->card5, rowCell->cover5, rowCell->lang5, rowCell->stats5, rowCell->title5, rowCell->size5, rowCell->statsBox5, rowCell->seeds5, rowCell->leeches5 };
    } catch (const std::exception& e) {
        brls::Logger::error("CatalogDataSource: EXCEPTION resolving BRLS_BIND variables: {}", e.what());
        return rowCell;
    } catch (...) {
        brls::Logger::error("CatalogDataSource: UNKNOWN EXCEPTION resolving BRLS_BIND variables");
        return rowCell;
    }

    for (int i = 0; i < 6; ++i) {
        size_t gameIdx = static_cast<size_t>(row * 6 + i);
        if (sectionGames && gameIdx < sectionGames->size()) {
            try {
                brls::Box* cardBox = cards[i].card;
                if (!cardBox) continue;

                const auto& game = *(*sectionGames)[gameIdx];
                
                cardBox->setVisibility(brls::Visibility::VISIBLE);
                cardBox->setFocusable(true);
                
                // One line with an ellipsis; scrolls in full while the card is focused
                brls::Label* titleLabel = cards[i].title;
                titleLabel->setText(cleanTitle(game.title));
                cards[i].size->setText(game.size);

                // Clear subscriptions from recycled cell before adding new ones
                cardBox->getFocusEvent()->clear();
                cardBox->getFocusLostEvent()->clear();

                cardBox->getFocusEvent()->subscribe([this, titleLabel, sec = index.section, row, globalRow, i](brls::View* v) {
                    if (v->isFocused()) {
                        parent_->focusedSection_ = sec;
                        parent_->focusedRow_ = row;
                        parent_->focusedCol_ = i;
                        GameRowCell::s_lastFocusedColumn = i;
                        net::ImageDownloader::instance().setFocusedPosition(globalRow, i);
                    }
                    titleLabel->setAnimated(true);
                });
                cardBox->getFocusLostEvent()->subscribe([titleLabel](brls::View*) {
                    titleLabel->setAnimated(false);
                });
                
                GameLangBadge badge = getGameLangBadge(game, getActiveBadgeLocale(), brls::Application::getLocale());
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
                
                setImageFromHTTPS(cards[i].cover, game.cover, rowCell->imageToken, "romfs:/img/cover_blank.png", false, "", globalRow, i);
                
                // The lambdas keep the catalog snapshot alive and point into it
                // instead of copying the whole Game into each one.
                const Game* gamePtr = &game;
                auto snapshot = parent_->catalogSnapshot_;
                cardBox->registerAction("app/actions/toggle_favorite"_i18n, brls::ControllerButton::BUTTON_Y, [gamePtr, snapshot](brls::View* view) {
                    bool fav = catalog::FavoritesManager::instance().toggleFavorite(*gamePtr);
                    util::triggerHapticFeedback(3);
                    brls::Application::notify(fav ? "app/favorites/added"_i18n : "app/favorites/removed"_i18n);
                    return true;
                });

                cardBox->registerClickAction([gamePtr, snapshot](brls::View* view) {
                    util::triggerHapticFeedback(2);
                    brls::Application::pushActivity(new GameDetailView(*gamePtr));
                    return true;
                });
            } catch (const std::exception& e) {
                brls::Logger::error("CatalogDataSource: EXCEPTION in card setup {}: {}", i, e.what());
            } catch (...) {
                brls::Logger::error("CatalogDataSource: UNKNOWN EXCEPTION in card setup {}", i);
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

static std::string getGameInitial(const std::string& title) {
    return extractSortInitial(cleanTitle(title));
}

void CatalogView::jumpToNextLetter(bool forward) {
    if (sections_.empty()) return;

    const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);
    if (hasSearch && filterState_.sort == catalog::SortOption::DEFAULT) {
        if (sections_.size() >= 2 && recycler) {
            const size_t nextSec = forward
                ? ((focusedSection_ + 1) % sections_.size())
                : ((focusedSection_ + sections_.size() - 1) % sections_.size());
            focusedSection_ = nextSec;
            focusedRow_ = 0;
            focusedCol_ = 0;
            GameRowCell::s_lastFocusedColumn = 0;
            recycler->setDefaultCellFocus(brls::IndexPath(nextSec, 0));
            recycler->selectRowAt(brls::IndexPath(nextSec, 0), false);
            brls::Application::giveFocus(recycler);
            util::triggerHapticFeedback(2);
            brls::Application::clearNotifications();
            brls::Application::notify(sections_[nextSec].title);
        }
        return;
    }

    size_t sec = focusedSection_;
    if (sec >= sections_.size()) sec = 0;
    const auto& games = sections_[sec].games;
    if (games.empty()) return;

    int currentIdx = std::clamp(focusedRow_ * 6 + focusedCol_, 0, static_cast<int>(games.size()) - 1);
    std::string currentInitial = getGameInitial(games[currentIdx]->title);
    int targetIdx = -1;

    if (forward) {
        for (size_t i = currentIdx + 1; i < games.size(); ++i) {
            std::string init = getGameInitial(games[i]->title);
            if (init != currentInitial) {
                targetIdx = static_cast<int>(i);
                break;
            }
        }
        if (targetIdx == -1 && currentIdx > 0) {
            targetIdx = 0;
        }
    } else {
        size_t firstOfCurrent = currentIdx;
        while (firstOfCurrent > 0 && getGameInitial(games[firstOfCurrent - 1]->title) == currentInitial) {
            firstOfCurrent--;
        }
        if (currentIdx > static_cast<int>(firstOfCurrent) + 5) {
            targetIdx = static_cast<int>(firstOfCurrent);
        } else if (firstOfCurrent > 0) {
            std::string prevInitial = getGameInitial(games[firstOfCurrent - 1]->title);
            size_t firstOfPrev = firstOfCurrent - 1;
            while (firstOfPrev > 0 && getGameInitial(games[firstOfPrev - 1]->title) == prevInitial) {
                firstOfPrev--;
            }
            targetIdx = static_cast<int>(firstOfPrev);
        } else {
            targetIdx = static_cast<int>(games.size() - 1);
            std::string lastInitial = getGameInitial(games[targetIdx]->title);
            while (targetIdx > 0 && getGameInitial(games[targetIdx - 1]->title) == lastInitial) {
                targetIdx--;
            }
        }
    }

    if (targetIdx >= 0 && targetIdx < static_cast<int>(games.size())) {
        int targetRow = targetIdx / 6;
        int targetCol = targetIdx % 6;
        focusedSection_ = sec;
        focusedRow_ = targetRow;
        focusedCol_ = targetCol;
        GameRowCell::s_lastFocusedColumn = targetCol;

        if (recycler) {
            recycler->setDefaultCellFocus(brls::IndexPath(sec, targetRow));
            recycler->selectRowAt(brls::IndexPath(sec, targetRow), false);
            brls::Application::giveFocus(recycler);
        }

        std::string targetInit = getGameInitial(games[targetIdx]->title);
        std::string toast = "[" + targetInit + "]";
        util::triggerHapticFeedback(2);
        brls::Application::clearNotifications();
        brls::Application::notify(toast);
    }
}

void CatalogView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    g_activeCatalogView = this;
    g_catalogViewAliveToken = std::make_shared<bool>(true);
}

void CatalogView::willDisappear(bool resetState) {
    brls::Activity::willDisappear(resetState);
    // Invalidate the token so any pending brls::sync lambdas skip filterCatalog()
    if (g_catalogViewAliveToken) *g_catalogViewAliveToken = false;
    if (g_activeCatalogView == this) {
        g_activeCatalogView = nullptr;
    }
}

void CatalogView::onResume() {
    brls::Activity::onResume();
    g_activeCatalogView = this;
    g_catalogViewAliveToken = std::make_shared<bool>(true);
    if (catalogSnapshot_ != getCatalogSnapshot()) {
        filterCatalog();
    } else if (recycler && brls::Application::getCurrentFocus() == nullptr) {
        brls::Application::giveFocus(this->recycler);
    }
}


} // namespace ui
