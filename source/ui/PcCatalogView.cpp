#include "PcCatalogView.hpp"
#include "CatalogView.hpp"
#include "EmptyState.hpp"
#include "style/HeaderHints.hpp"
#include "GameDetailView.hpp"
#include "FavoritesManager.hpp"
#include "FilterSortDialog.hpp"
#include "ThemeManager.hpp"
#include "TouchFastScrollbar.hpp"
#include "VirtualKeyboard.hpp"
#include "../catalog/pc_catalog_manager.h"
#include "../catalog/game_stats_manager.h"
#include "../catalog/filter_manager.hpp"
#include "../net/image_downloader.h"
#include "../utils/i18n_plural.h"
#include "../utils/log.h"
#include "../config/config.h"
#include <algorithm>

namespace ui {

class PcCatalogDataSource : public brls::RecyclerDataSource {
public:
    explicit PcCatalogDataSource(PcCatalogView* parent) : parent_(parent) {}

    int numberOfSections(brls::RecyclerFrame* recycler) override {
        if (!parent_) return 1;
        return std::max(1, static_cast<int>(parent_->sections_.size()));
    }

    int numberOfRows(brls::RecyclerFrame* recycler, int section) override {
        if (!parent_ || section < 0 || section >= static_cast<int>(parent_->sections_.size())) return 0;
        const auto& games = parent_->sections_[static_cast<size_t>(section)].games;
        if (games.empty()) return 0;
        return (static_cast<int>(games.size()) + 5) / 6;
    }

    std::string titleForHeader(brls::RecyclerFrame* recycler, int section) override {
        if (!parent_ || section < 0 || section >= static_cast<int>(parent_->sections_.size())) return "";
        return parent_->sections_[static_cast<size_t>(section)].title;
    }

    float heightForHeader(brls::RecyclerFrame* recycler, int section) override {
        const std::string title = titleForHeader(recycler, section);
        return SectionHeaderCell::preferredHeight(!title.empty(), section == 0);
    }

    brls::RecyclerCell* cellForHeader(brls::RecyclerFrame* recycler, int section) override {
        auto* header = dynamic_cast<SectionHeaderCell*>(recycler->dequeueReusableCell("SectionHeader"));
        if (!header) header = new SectionHeaderCell();
        const std::string title = titleForHeader(recycler, section);
        if (parent_ && !title.empty() && section >= 0 && section < static_cast<int>(parent_->sections_.size())) {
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

    brls::RecyclerCell* cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath indexPath) override {
        GameRowCell* rowCell = dynamic_cast<GameRowCell*>(recycler->dequeueReusableCell("Row"));
        if (!rowCell) return nullptr;

        if (rowCell->imageToken) *(rowCell->imageToken) = false;
        rowCell->imageToken = std::make_shared<bool>(true);

        int row = indexPath.row;
        int globalRow = row;
        for (size_t s = 0; s < indexPath.section && s < parent_->sections_.size(); ++s) {
            globalRow += static_cast<int>((parent_->sections_[s].games.size() + 5) / 6);
        }
        const std::vector<const Game*>* sectionGames =
            (indexPath.section < parent_->sections_.size()) ? &parent_->sections_[indexPath.section].games : nullptr;

        struct CardViews {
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
        } catch (...) {
            return rowCell;
        }

        for (int i = 0; i < 6; ++i) {
            size_t gameIdx = static_cast<size_t>(row * 6 + i);
            if (sectionGames && gameIdx < sectionGames->size()) {
                brls::Box* cardBox = cards[i].card;
                if (!cardBox) continue;

                const auto& game = *(*sectionGames)[gameIdx];

                cardBox->setVisibility(brls::Visibility::VISIBLE);
                cardBox->setFocusable(true);

                brls::Label* titleLabel = cards[i].title;
                titleLabel->setText(cleanTitle(game.title));
                cards[i].size->setText(game.size);

                cardBox->getFocusEvent()->clear();
                cardBox->getFocusLostEvent()->clear();

                cardBox->getFocusEvent()->subscribe([this, titleLabel, sec = indexPath.section, row, globalRow, i](brls::View* v) {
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

                const auto statsData = catalog::GameStatsManager::instance().getAnyStats(game.topic_id);
                if (statsData) {
                    int seeds = statsData->seeds;
                    int leeches = statsData->leeches;
                    if (seeds >= 0 || leeches >= 0) {
                        cards[i].statsBox->setVisibility(brls::Visibility::VISIBLE);
                        cards[i].seeds->setText(std::to_string(std::max(0, seeds)));
                        cards[i].leeches->setText(std::to_string(std::max(0, leeches)));
                    } else {
                        cards[i].statsBox->setVisibility(brls::Visibility::GONE);
                    }
                } else {
                    cards[i].statsBox->setVisibility(brls::Visibility::GONE);
                }

                setImageFromHTTPS(cards[i].cover, game.cover, rowCell->imageToken, "romfs:/img/cover_blank.png", false, "", globalRow, i);

                cards[i].card->registerAction("app/actions/toggle_favorite"_i18n, brls::ControllerButton::BUTTON_Y, [game](brls::View* view) {
                    bool fav = catalog::FavoritesManager::instance().toggleFavorite(game);
                    brls::Application::notify(fav ? "app/favorites/added"_i18n : "app/favorites/removed"_i18n);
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
            }
        }

        return rowCell;
    }

private:
    PcCatalogView* parent_ = nullptr;
};

PcCatalogView::PcCatalogView(const std::string& subforum_id,
                             const std::string& category_title,
                             const catalog::FilterSortState& initialFilter,
                             const std::string& filterBadgeLabel)
    : subforum_id_(subforum_id),
      category_title_(category_title),
      filterState_(initialFilter),
      filterBadgeLabel_(filterBadgeLabel) {
}

PcCatalogView::~PcCatalogView() {
    if (alive_) *alive_ = false;
}

size_t PcCatalogView::totalGamesCount() const {
    size_t total = 0;
    for (const auto& s : sections_) total += s.games.size();
    return total;
}

void PcCatalogView::updateHeaderTitle() {
    if (!headerTitle) return;
    std::string base = !category_title_.empty() ? category_title_ : brls::getStr("app/pc/all_catalog");
    headerTitle->setSingleLine(true);
    std::string badge = filterBadgeLabel_;
    if (badge.empty() && catalog::hasEffectiveSearchQuery(filterState_.searchQuery)) {
        std::string q = filterState_.searchQuery;
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.front()))) q.erase(q.begin());
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.back()))) q.pop_back();
        badge = q;
    }
    headerTitle->setText(badge.empty() ? base : (base + " \xC2\xB7 " + badge));
}

void PcCatalogView::onContentAvailable() {
    if (headerTitle) {
        updateHeaderTitle();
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

    // Populate all games for this category (async if not yet loaded in memory)
    if (!catalog::PcCatalogManager::instance().isLoaded()) {
        if (emptyHolder && recycler) {
            if (!emptyState_) {
                emptyState_ = new EmptyState();
                emptyHolder->addView(emptyState_);
            }
            emptyState_->setContent(DashboardIcon::Kind::Download, "app/pc/updating_catalog"_i18n, "app/common/loading"_i18n);
            emptyHolder->setVisibility(brls::Visibility::VISIBLE);
            recycler->setVisibility(brls::Visibility::GONE);
        }
        auto alive = alive_;
        brls::async([this, alive]() {
            catalog::PcCatalogManager::instance().loadCatalog(false);
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                if (subforum_id_.empty()) {
                    const auto& all = catalog::PcCatalogManager::instance().getAllGames();
                    allGames_.reserve(all.size());
                    for (const auto& g : all) allGames_.push_back(&g);
                } else {
                    allGames_ = catalog::PcCatalogManager::instance().getGamesForSubforum(subforum_id_);
                }
                if (subforum_id_ == "635" && filterState_.sort == catalog::SortOption::DEFAULT) {
                    filterState_.sort = catalog::SortOption::DATE_DESC;
                }
                filterCatalog();
            });
        });
    } else {
        if (subforum_id_.empty()) {
            const auto& all = catalog::PcCatalogManager::instance().getAllGames();
            allGames_.reserve(all.size());
            for (const auto& g : all) allGames_.push_back(&g);
        } else {
            allGames_ = catalog::PcCatalogManager::instance().getGamesForSubforum(subforum_id_);
        }
    }

    // Special case for "Новинки" (subforum 635): sort by date by default
    if (subforum_id_ == "635" && filterState_.sort == catalog::SortOption::DEFAULT) {
        filterState_.sort = catalog::SortOption::DATE_DESC;
    }

    if (statsHint) {
        statsHint->addGestureRecognizer(new brls::TapGestureRecognizer(statsHint, [this]() {
            std::vector<Game> copy;
            copy.reserve(allGames_.size());
            for (const auto* g : allGames_) copy.push_back(*g);
            FilterSortDialog::show(filterState_, copy, [this](const catalog::FilterSortState& newState) {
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
        std::vector<Game> copy;
        copy.reserve(allGames_.size());
        for (const auto* g : allGames_) copy.push_back(*g);
        FilterSortDialog::show(filterState_, copy, [this](const catalog::FilterSortState& newState) {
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
    }, true);

    this->registerAction("", brls::ControllerButton::BUTTON_LT, [this](brls::View* view) {
        jumpToNextLetter(false);
        return true;
    }, true);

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

    recycler->registerCell("Row", []() { return new NoLineRowCell<GameRowCell>(); });
    recycler->registerCell("SectionHeader", []() { return new SectionHeaderCell(); });
    recycler->setDataSource(new PcCatalogDataSource(this));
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

    if (catalog::PcCatalogManager::instance().isLoaded()) {
        filterCatalog();
    }
}

void PcCatalogView::willAppear(bool resetState) {
    Activity::willAppear(resetState);
}

void PcCatalogView::willDisappear(bool resetState) {
    Activity::willDisappear(resetState);
}

void PcCatalogView::onResume() {
    Activity::onResume();
}

void PcCatalogView::filterCatalog() {
    sections_.clear();

    const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);
    std::vector<catalog::ScoredSearchItem<const Game*>> exactScored;
    std::vector<catalog::ScoredSearchItem<const Game*>> similarScored;

    for (const auto* gamePtr : allGames_) {
        if (!gamePtr) continue;
        const Game& game = *gamePtr;

        bool isFav = catalog::FavoritesManager::instance().isFavorite(game.topic_id);
        if (!catalog::matchesNonSearchFilters(game, filterState_, isFav)) {
            continue;
        }

        if (hasSearch) {
            auto match = catalog::evaluateGameSearch(game, filterState_.searchQuery);
            if (match.tier == catalog::search::SearchMatchTier::Exact) {
                exactScored.push_back({gamePtr, match.score});
            } else if (match.tier == catalog::search::SearchMatchTier::Similar) {
                similarScored.push_back({gamePtr, match.score});
            }
        } else {
            exactScored.push_back({gamePtr, 0});
        }
    }

    std::vector<const Game*> exactGames;
    std::vector<const Game*> similarGames;
    catalog::finalizeSearchBuckets(
        exactScored, similarScored, exactGames, similarGames,
        filterState_.sort, hasSearch, catalog::SortOption::DEFAULT,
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
        if (shownCount != allGames_.size()) {
            countStr = brls::getStr("app/catalog/shown_of", std::to_string(shownCount), std::to_string(allGames_.size()));
        } else {
            countStr = brls::getStr("app/catalog/games_count", std::to_string(shownCount));
        }
        statsHint->setText(ui::style::headerMeta(countStr, {
            ui::style::buttonHint(brls::ControllerButton::BUTTON_LT, brls::ControllerButton::BUTTON_RT, "app/header_hint/jump_az"_i18n),
            filterState_.isDefault() ? std::string() : ui::style::buttonHint(brls::ControllerButton::BUTTON_LB, "app/header_hint/reset"_i18n),
            ui::style::buttonHint(brls::ControllerButton::BUTTON_RB, "app/header_hint/filter"_i18n)
        }));
    }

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

void PcCatalogView::resetFilters() {
    filterState_.reset();
    if (subforum_id_ == "635") {
        filterState_.sort = catalog::SortOption::DATE_DESC;
    }
    filterBadgeLabel_.clear();
    updateHeaderTitle();
    filterCatalog();
}

void PcCatalogView::jumpToNextLetter(bool forward) {
    if (sections_.empty() || !recycler) return;

    const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);
    if (hasSearch && filterState_.sort == catalog::SortOption::DEFAULT) {
        if (sections_.size() >= 2) {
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
            brls::Application::clearNotifications();
            brls::Application::notify(sections_[nextSec].title);
        }
        return;
    }

    size_t sec = focusedSection_;
    if (sec >= sections_.size()) sec = 0;
    const auto& games = sections_[sec].games;
    if (games.empty()) return;

    size_t currentIdx = static_cast<size_t>(std::max(0, focusedRow_ * 6 + focusedCol_));
    if (currentIdx >= games.size()) currentIdx = 0;

    auto getFirstChar = [](const std::string& title) -> char32_t {
        std::string cleaned = cleanTitle(title);
        cleaned = normalizeTitleForSort(cleaned);
        if (cleaned.empty()) return 0;
        return static_cast<char32_t>(static_cast<unsigned char>(std::toupper(cleaned[0])));
    };

    char32_t currentChar = getFirstChar(games[currentIdx]->title);

    if (forward) {
        for (size_t i = currentIdx + 1; i < games.size(); ++i) {
            char32_t c = getFirstChar(games[i]->title);
            if (c != currentChar && c != 0) {
                int targetRow = static_cast<int>(i / 6);
                int targetCol = static_cast<int>(i % 6);
                focusedSection_ = sec;
                focusedRow_ = targetRow;
                focusedCol_ = targetCol;
                GameRowCell::s_lastFocusedColumn = targetCol;
                recycler->selectRowAt(brls::IndexPath(sec, targetRow), true);
                return;
            }
        }
    } else {
        if (currentIdx == 0) return;
        for (int i = static_cast<int>(currentIdx) - 1; i >= 0; --i) {
            char32_t c = getFirstChar(games[i]->title);
            if (c != currentChar && c != 0) {
                while (i > 0 && getFirstChar(games[i - 1]->title) == c) {
                    --i;
                }
                int targetRow = i / 6;
                int targetCol = i % 6;
                focusedSection_ = sec;
                focusedRow_ = targetRow;
                focusedCol_ = targetCol;
                GameRowCell::s_lastFocusedColumn = targetCol;
                recycler->selectRowAt(brls::IndexPath(sec, targetRow), true);
                return;
            }
        }
    }
}

} // namespace ui
