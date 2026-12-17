#include "RetroCatalogView.hpp"
#include "EmptyState.hpp"
#include "style/HeaderHints.hpp"
#include "style/UiTokens.hpp"
#include "TouchFastScrollbar.hpp"
#include "VirtualKeyboard.hpp"
#include "../utils/string_utils.h"
#include "../utils/i18n_plural.h"
#include "ui/ThemeManager.hpp"
#include "GameDetailView.hpp"
#include "FilterSortDialog.hpp"
#include "FavoritesManager.hpp"
#include "EmulatorInstallDialog.hpp"
#include "RetroEmulatorsView.hpp"
#include "../catalog/retro_emulator_manager.h"
#include "../catalog/retro_catalog_normalizer.hpp"
#include "../catalog/game_stats_manager.h"
#include "../catalog/installed_retro_games.h"
#include "../config/config.h"
#include "../utils/log.h"
#include <algorithm>

namespace ui {

int RetroGridRowCell::s_lastFocusedColumn = 0;

// === RETRO GRID ROW CELL (6 Columns) ===
RetroGridRowCell::RetroGridRowCell() {
    this->inflateFromXMLRes("xml/retro_grid_cell.xml");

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

RetroGridRowCell::~RetroGridRowCell() {
    if (imageToken) *imageToken = false;
}

RetroGridRowCell* RetroGridRowCell::create() {
    return new RetroGridRowCell();
}

void RetroGridRowCell::prepareForReuse() {
    brls::RecyclerCell::prepareForReuse();

    if (imageToken) {
        *imageToken = false;
        imageToken.reset();
    }

    brls::Box* cards[] = { card0, card1, card2, card3, card4, card5 };
    brls::Label* titles[] = { title0, title1, title2, title3, title4, title5 };

    for (int i = 0; i < 6; ++i) {
        if (cards[i]) {
            cards[i]->setHighlighted(false);
            cards[i]->setHighlightProgress(0.0f);
        }
        if (titles[i]) {
            titles[i]->setAnimated(false);
            titles[i]->setTextColor(ThemeManager::instance().getTextPrimaryColor());
        }
    }
}

brls::View* RetroGridRowCell::getDefaultFocus() {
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

// === RETRO LIST ROW CELL (1 Row per Game) ===
RetroListRowCell::RetroListRowCell() {
    this->inflateFromXMLRes("xml/retro_list_cell.xml");
}

RetroListRowCell::~RetroListRowCell() {
    if (imageToken) *imageToken = false;
}

RetroListRowCell* RetroListRowCell::create() {
    return new RetroListRowCell();
}

void RetroListRowCell::prepareForReuse() {
    brls::RecyclerCell::prepareForReuse();

    if (imageToken) {
        *imageToken = false;
        imageToken.reset();
    }

    this->setHighlighted(false);
    this->setHighlightProgress(0.0f);
    this->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
    if (title) {
        title->setTextColor(ThemeManager::instance().getTextPrimaryColor());
    }
}

brls::View* RetroListRowCell::getDefaultFocus() {
    return this;
}

// === RETRO CATALOG VIEW ===
RetroCatalogView::RetroCatalogView(const catalog::RetroConsoleInfo& consoleInfo,
                                   const catalog::FilterSortState& initialFilter,
                                   const std::string& filterBadgeLabel)
    : RetroCatalogView(consoleInfo, nullptr, RetroCatalogMode::All, initialFilter, filterBadgeLabel) {
}

RetroCatalogView::RetroCatalogView(const catalog::RetroConsoleInfo& consoleInfo,
                                   std::shared_ptr<const std::vector<Game>> preloadedGames,
                                   RetroCatalogMode mode,
                                   const catalog::FilterSortState& initialFilter,
                                   const std::string& filterBadgeLabel)
    : consoleInfo_(consoleInfo),
      mode_(mode),
      preloadedGames_(std::move(preloadedGames)),
      filterState_(initialFilter),
      filterBadgeLabel_(filterBadgeLabel),
      alive_flag_(std::make_shared<std::atomic<bool>>(true)) {
}

RetroCatalogView::~RetroCatalogView() {
    *alive_flag_ = false;
}

void RetroCatalogView::updateHeaderTitle() {
    if (!titleLabel) return;
    titleLabel->setSingleLine(true);
    std::string badge = filterBadgeLabel_;
    if (badge.empty() && catalog::hasEffectiveSearchQuery(filterState_.searchQuery)) {
        std::string q = filterState_.searchQuery;
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.front()))) q.erase(q.begin());
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.back()))) q.pop_back();
        badge = q;
    }
    titleLabel->setText(badge.empty()
        ? consoleInfo_.name
        : (consoleInfo_.name + " \xC2\xB7 " + badge));
}

void RetroCatalogView::updateEmulatorBadge() {
    if (!emuBadge || !emuBadgeText) return;

    if (consoleInfo_.route == catalog::RetroRoute::Tico) {
        bool ticoInstalled = catalog::RetroEmulatorManager::instance().isInstalled("tico");
        emuBadge->setVisibility(brls::Visibility::VISIBLE);
        bool isLight = ThemeManager::instance().isCurrentThemeLight();
        std::string coreName = consoleInfo_.tico_recommended_core.empty() ? "Core" : consoleInfo_.tico_recommended_core;

        if (ticoInstalled) {
            if (isLight) {
                emuBadge->setBackgroundColor(nvgRGBA(124, 77, 255, 35));
                emuBadgeText->setTextColor(nvgRGB(100, 50, 220));
            } else {
                emuBadge->setBackgroundColor(nvgRGBA(124, 77, 255, 45));
                emuBadgeText->setTextColor(nvgRGB(180, 150, 255));
            }
            emuBadgeText->setText("Tico • " + coreName + "app/retro/emu_ready_badge"_i18n);
        } else {
            if (isLight) {
                emuBadge->setBackgroundColor(nvgRGBA(234, 88, 12, 35));
                emuBadgeText->setTextColor(nvgRGB(194, 65, 12));
            } else {
                emuBadge->setBackgroundColor(nvgRGBA(255, 152, 0, 40));
                emuBadgeText->setTextColor(nvgRGB(255, 183, 77));
            }
            emuBadgeText->setText("Tico • " + coreName + "app/retro/emu_not_installed_badge"_i18n);
        }
        return;
    }

    if (consoleInfo_.recommended_emulator_id.empty()) return;

    const auto* emuPkg = catalog::RetroEmulatorManager::instance().findPackage(consoleInfo_.recommended_emulator_id);
    if (!emuPkg) return;

    bool installed = catalog::RetroEmulatorManager::instance().isInstalled(consoleInfo_.recommended_emulator_id);
    emuBadge->setVisibility(brls::Visibility::VISIBLE);

    bool isLight = ThemeManager::instance().isCurrentThemeLight();

    if (installed) {
        if (isLight) {
            emuBadge->setBackgroundColor(nvgRGBA(38, 166, 91, 35));
            emuBadgeText->setTextColor(nvgRGB(22, 128, 61));
        } else {
            emuBadge->setBackgroundColor(nvgRGBA(38, 166, 91, 45));
            emuBadgeText->setTextColor(nvgRGB(46, 204, 113));
        }
        emuBadgeText->setText("app/retro/emu_prefix"_i18n + emuPkg->name + "app/retro/emu_ready_badge"_i18n);
    } else {
        if (isLight) {
            emuBadge->setBackgroundColor(nvgRGBA(234, 88, 12, 35));
            emuBadgeText->setTextColor(nvgRGB(194, 65, 12));
        } else {
            emuBadge->setBackgroundColor(nvgRGBA(255, 152, 0, 40));
            emuBadgeText->setTextColor(nvgRGB(255, 183, 77));
        }
        emuBadgeText->setText("app/retro/emu_prefix"_i18n + emuPkg->name + "app/retro/emu_not_installed_badge"_i18n);
    }
}

void RetroCatalogView::triggerEmulatorAction() {
    auto alive = alive_flag_;
    if (consoleInfo_.route == catalog::RetroRoute::Tico) {
        catalog::EmulatorPackage ticoPkg;
        if (catalog::RetroEmulatorManager::instance().getPackageCopy("tico", ticoPkg)) {
            bool ticoInstalled = catalog::RetroEmulatorManager::instance().isInstalled("tico");
            if (ticoInstalled) {
                brls::Application::pushActivity(new RetroEmulatorsView());
            } else {
                showEmulatorInstallDialog(ticoPkg, [this, alive](bool ok) {
                    if (ok && alive && alive->load()) {
                        brls::Application::notify("app/retro/emu_ready_notify"_i18n);
                        updateEmulatorBadge();
                    }
                });
            }
            return;
        }
    }

    if (consoleInfo_.recommended_emulator_id.empty()) return;
    catalog::EmulatorPackage emuPkg;
    if (!catalog::RetroEmulatorManager::instance().getPackageCopy(consoleInfo_.recommended_emulator_id, emuPkg)) return;

    bool isNowInstalled = catalog::RetroEmulatorManager::instance().isInstalled(emuPkg.id);
    if (isNowInstalled) {
        brls::Application::pushActivity(new RetroEmulatorsView());
    } else {
        showEmulatorInstallDialog(emuPkg, [this, alive, emuPkg](bool ok) {
            if (!ok || !alive || !alive->load()) return;
            brls::Application::notify("app/retro/emu_ready_notify"_i18n);
            updateEmulatorBadge();
            handlePostEmulatorInstallFlow(emuPkg, [this, alive]() {
                if (alive && alive->load()) updateEmulatorBadge();
            });
        });
    }
}

void RetroCatalogView::onContentAvailable() {
    if (titleLabel) {
        updateHeaderTitle();
        titleLabel->addGestureRecognizer(new brls::TapGestureRecognizer(titleLabel, [this]() {
            auto alive = alive_flag_;
            ui::openTextInput([this, alive](std::string query) {
                if (!alive->load()) return;
                filterState_.searchQuery = query;
                filterBadgeLabel_.clear();
                updateHeaderTitle();
                filterCatalog();
            }, "app/actions/search"_i18n, "app/retro/search_by_title"_i18n, 64, filterState_.searchQuery);
        }));
    }
    if (statsHint) {
        statsHint->setText("app/retro/loading_db"_i18n);
        statsHint->addGestureRecognizer(new brls::TapGestureRecognizer(statsHint, [this]() {
            FilterSortDialogOptions opts{1, true};
            FilterSortDialog::show(filterState_, gamesForCurrentMode(), [this](const catalog::FilterSortState& newState) {
                filterState_ = newState;
                filterBadgeLabel_.clear();
                updateHeaderTitle();
                filterCatalog();
            }, [this]() {
                resetFilters();
            }, opts);
        }));
    }

    // Register search/filter action keys
    this->registerAction("app/actions/search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View* view) {
        auto alive = alive_flag_;
        ui::openTextInput([this, alive](std::string query) {
            if (!alive->load()) return;
            filterState_.searchQuery = query;
            filterBadgeLabel_.clear();
            updateHeaderTitle();
            filterCatalog();
        }, "app/actions/search"_i18n, "app/retro/search_by_title"_i18n, 64, filterState_.searchQuery);
        return true;
    });

    this->registerAction("", brls::ControllerButton::BUTTON_RB, [this](brls::View* view) {
        FilterSortDialogOptions opts{1, true};
        FilterSortDialog::show(filterState_, gamesForCurrentMode(), [this](const catalog::FilterSortState& newState) {
            filterState_ = newState;
            filterBadgeLabel_.clear();
            updateHeaderTitle();
            filterCatalog();
        }, [this]() {
            resetFilters();
        }, opts);
        return true;
    }, true);

    this->registerAction("", brls::ControllerButton::BUTTON_LB, [this](brls::View* view) {
        resetFilters();
        return true;
    }, true);

    this->registerAction("", brls::ControllerButton::BUTTON_RT, [this](brls::View*) {
        jumpToNextLetter(true);
        return true;
    }, true);
    this->registerAction("", brls::ControllerButton::BUTTON_LT, [this](brls::View*) {
        jumpToNextLetter(false);
        return true;
    }, true);
    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_RIGHT_BRACKET, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View*) {
        jumpToNextLetter(true);
        return true;
    });
    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_LEFT_BRACKET, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View*) {
        jumpToNextLetter(false);
        return true;
    });
    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_PAGE_DOWN, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View*) {
        jumpToNextLetter(true);
        return true;
    });
    this->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_PAGE_UP, brls::BRLS_KBD_MODIFIER_NONE}, [this](brls::View*) {
        jumpToNextLetter(false);
        return true;
    });

    this->registerAction("app/retro/action_fav"_i18n, brls::ControllerButton::BUTTON_Y, [this](brls::View* view) {
        if (focusedSection_ < sections_.size() && sections_[focusedSection_].games &&
            focusedGameIndex_ < sections_[focusedSection_].games->size()) {
            const auto& game = (*sections_[focusedSection_].games)[focusedGameIndex_];
            bool fav = catalog::FavoritesManager::instance().toggleFavorite(game);
            brls::Application::notify(fav ? ("app/retro/fav_added"_i18n + cleanRetroTitle(game.title))
                                          : ("app/retro/fav_removed"_i18n + cleanRetroTitle(game.title)));
        }
        return true;
    });

    // L3 Toggle: Grid vs List view (hidden from bottom bar, already in statsHint)
    this->registerAction("", brls::ControllerButton::BUTTON_LSB, [this](brls::View* view) {
        toggleViewMode();
        return true;
    }, true);

    // (-) Refresh catalog from GitHub (hidden from bottom bar, already in statsHint)
    this->registerAction("", brls::ControllerButton::BUTTON_BACK, [this](brls::View* view) {
        refreshCatalog();
        return true;
    }, true);

    // (+) Emulator action (shortened to avoid footer overflow, rich info shown in topbar badge)
    if (!consoleInfo_.recommended_emulator_id.empty()) {
        updateEmulatorBadge();
        if (emuBadge) {
            emuBadge->addGestureRecognizer(new brls::TapGestureRecognizer(emuBadge, [this]() {
                triggerEmulatorAction();
            }));
        }
        this->registerAction("app/retro/action_emulator"_i18n, brls::ControllerButton::BUTTON_START, [this](brls::View* view) {
            triggerEmulatorAction();
            return true;
        });
    }

    // Register recycler cells
    recycler->registerCell("GridRow", []() { return new NoLineRowCell<RetroGridRowCell>(); });
    recycler->registerCell("ListRow", []() { return RetroListRowCell::create(); });
    recycler->registerCell("SectionHeader", []() { return new SectionHeaderCell(); });
    RetroGridRowCell::s_lastFocusedColumn = 0;
    recycler->setDefaultCellFocus(brls::IndexPath(0, 0));
    recycler->setDataSource(new RetroDataSource(this));
    TouchFastScrollbar::attach(recycler, [this](float t) -> std::string {
        size_t total = 0;
        for (const auto& s : sections_) {
            if (s.games) total += s.games->size();
        }
        if (total == 0) return "";
        size_t target = std::min(total - 1, static_cast<size_t>(t * static_cast<float>(total - 1)));
        const Game* found = nullptr;
        for (const auto& s : sections_) {
            if (!s.games) continue;
            if (target < s.games->size()) {
                found = &(*s.games)[target];
                break;
            }
            target -= s.games->size();
        }
        if (!found) return "";
        const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);
        if (hasSearch && filterState_.sort == catalog::SortOption::DEFAULT) {
            return "";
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
        return "";
    });

    // Fast path when hub preloaded the console database
    if (preloadedGames_ && !preloadedGames_->empty()) {
        allGames_ = *preloadedGames_;
        filterCatalog();
        if (loadingBox) loadingBox->setVisibility(brls::Visibility::GONE);
        if (emptyHolder && sections_.empty()) {
            recycler->setVisibility(brls::Visibility::GONE);
        } else if (recycler && !sections_.empty()) {
            recycler->setVisibility(brls::Visibility::VISIBLE);
            recycler->resetScrollToTop();
            recycler->reloadData();
            brls::Application::giveFocus(recycler);
        }
        return;
    }

    // Asynchronously load console games from cache / network
    std::shared_ptr<std::atomic<bool>> flag = alive_flag_;
    std::string cid = consoleInfo_.id;

    util::logLine("RetroCatalogView: onContentAvailable for " + consoleInfo_.name + " (" + cid + ")");

    brls::async([this, flag, cid]() {
        util::logLine("RetroCatalogView: starting async loadConsoleGames for " + cid);
        std::vector<Game> loaded;
        bool ok = catalog::RetroCatalogManager::instance().loadConsoleGames(
            cid, loaded, true,
            [this, flag](float prog, const std::string& status) {
                if (!flag->load()) return;
                brls::sync([this, flag, prog, status]() {
                    if (!flag->load()) return;
                    if (loadingLabel) loadingLabel->setText(status);
                    if (statsHint) {
                        if (prog > 0.0f && prog < 1.0f) {
                            statsHint->setText(status + " (" + std::to_string(static_cast<int>(prog * 100)) + "%)");
                        } else {
                            statsHint->setText(status);
                        }
                    }
                });
            }
        );

        if (!flag->load()) return;

        brls::sync([this, flag, ok, games = std::move(loaded)]() mutable {
            if (!flag->load()) return;
            util::logLine("RetroCatalogView: loadConsoleGames returned ok=" + std::to_string(ok) + " count=" + std::to_string(games.size()));

            if (!ok || games.empty()) {
                if (loadingBox) loadingBox->setVisibility(brls::Visibility::GONE);
                if (recycler) recycler->setVisibility(brls::Visibility::GONE);
                if (statsHint) statsHint->setText("app/retro/load_error"_i18n);
                if (emptyHolder) {
                    if (!emptyState_) {
                        emptyState_ = new EmptyState();
                        emptyHolder->addView(emptyState_);
                    }
                    emptyState_->setContent(DashboardIcon::Kind::CloudError,
                                            "app/retro/db_load_failed"_i18n,
                                            "app/empty/load_failed_sub"_i18n,
                                            "app/homebrew/retry"_i18n,
                                            [this]() { refreshCatalog(); });
                    emptyHolder->setVisibility(brls::Visibility::VISIBLE);
                    if (emptyState_->actionView()) {
                        brls::Application::giveFocus(emptyState_->actionView());
                    }
                }
                return;
            }

            if (emptyHolder) emptyHolder->setVisibility(brls::Visibility::GONE);
            allGames_ = std::move(games);
            filterCatalog();

            if (loadingBox) loadingBox->setVisibility(brls::Visibility::GONE);
            if (recycler && !sections_.empty()) {
                recycler->setVisibility(brls::Visibility::VISIBLE);
                recycler->resetScrollToTop();
                recycler->reloadData();
                brls::Application::giveFocus(recycler);
            }
        });
    });
}

void RetroCatalogView::toggleViewMode() {
    if (sections_.empty() || !recycler) return;

    isListView_ = !isListView_;

    size_t targetSection = focusedSection_;
    if (targetSection >= sections_.size()) targetSection = 0;

    size_t targetIdx = focusedGameIndex_;
    if (sections_[targetSection].games && targetIdx >= sections_[targetSection].games->size()) targetIdx = 0;

    int targetRow = isListView_ ? static_cast<int>(targetIdx) : static_cast<int>(targetIdx / 6);
    RetroGridRowCell::s_lastFocusedColumn = isListView_ ? 0 : static_cast<int>(targetIdx % 6);

    if (statsHint) {
        updateHeaderStats();
    }

    recycler->setDefaultCellFocus(brls::IndexPath(static_cast<int>(targetSection), targetRow));
    recycler->reloadData();

    auto alive = alive_flag_;
    brls::sync([this, alive, targetSection, targetRow]() {
        if (!alive || !alive->load()) return;
        if (recycler) {
            recycler->selectRowAt(brls::IndexPath(static_cast<int>(targetSection), targetRow), false);
            brls::View* defFocus = recycler->getDefaultFocus();
            if (defFocus) {
                brls::Application::giveFocus(defFocus);
            }
        }
    });
}

void RetroCatalogView::refreshCatalog() {
    if (loadingBox && loadingBox->getVisibility() == brls::Visibility::VISIBLE) {
        return; // Already loading
    }

    if (loadingBox) {
        loadingBox->setVisibility(brls::Visibility::VISIBLE);
        if (progressSpinner) progressSpinner->setVisibility(brls::Visibility::VISIBLE);
    }
    if (loadingLabel) loadingLabel->setText("app/retro/updating_from_github"_i18n);
    if (statsHint) statsHint->setText("app/retro/downloading_db_update"_i18n);

    std::shared_ptr<std::atomic<bool>> flag = alive_flag_;
    std::string cid = consoleInfo_.id;

    brls::async([this, flag, cid]() {
        std::vector<Game> updated;
        bool ok = catalog::RetroCatalogManager::instance().refreshConsoleCatalog(
            cid, updated,
            [this, flag](float prog, const std::string& status) {
                if (!flag->load()) return;
                brls::sync([this, flag, prog, status]() {
                    if (!flag->load()) return;
                    if (loadingLabel) loadingLabel->setText(status);
                    if (statsHint) {
                        if (prog > 0.0f && prog < 1.0f) {
                            statsHint->setText(status + " (" + std::to_string(static_cast<int>(prog * 100)) + "%)");
                        } else {
                            statsHint->setText(status);
                        }
                    }
                });
            }
        );

        if (!flag->load()) return;

        brls::sync([this, flag, ok, games = std::move(updated)]() mutable {
            if (!flag->load()) return;
            if (loadingBox) loadingBox->setVisibility(brls::Visibility::GONE);

            if (!ok || games.empty()) {
                brls::Application::notify("app/retro/update_db_failed"_i18n);
                filterCatalog();
                return;
            }

            allGames_ = std::move(games);
            filterCatalog();

            if (recycler) {
                recycler->reloadData();
            }
            brls::Application::notify("app/retro/db_updated_count"_i18n + std::to_string(allGames_.size()));
        });
    });
}

void RetroCatalogView::filterCatalog() {
    filteredRomsets_.clear();
    filteredStandalone_.clear();
    filteredSimilar_.clear();
    sections_.clear();

    auto& fm = catalog::FavoritesManager::instance();
    auto& installedMgr = catalog::InstalledRetroGames::instance();
    const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);

    auto allowedByMode = [this](const Game& game) -> bool {
        const bool isRom = isRomsetGame(game);
        if (mode_ == RetroCatalogMode::StandaloneOnly && isRom) return false;
        if (mode_ == RetroCatalogMode::CompilationsOnly && !isRom) return false;
        return true;
    };

    if (!hasSearch) {
        for (const auto& game : allGames_) {
            if (!allowedByMode(game)) continue;
            const bool isFav = filterState_.onlyFavorites ? fm.isFavorite(game) : false;
            const bool isInst = filterState_.onlyInstalled ? installedMgr.isAnyVariantInstalled(game) : false;
            if (catalog::matchesNonSearchFilters(game, filterState_, isFav, isInst)) {
                if (isRomsetGame(game)) {
                    filteredRomsets_.push_back(game);
                } else {
                    filteredStandalone_.push_back(game);
                }
            }
        }

        const catalog::SortOption effectiveSort = (filterState_.sort == catalog::SortOption::DEFAULT)
            ? catalog::SortOption::TITLE_ASC
            : filterState_.sort;
        catalog::sortGamesBy(filteredRomsets_, effectiveSort, [](const Game& g) { return &g; });
        catalog::sortGamesBy(filteredStandalone_, effectiveSort, [](const Game& g) { return &g; });

        // Single games first: collections are large and rarely what people look for.
        if (!filteredStandalone_.empty()) {
            sections_.push_back({ "app/retro/sec_standalone"_i18n, "", SectionHeaderStyle::Primary, false, false, false, &filteredStandalone_ });
        }
        if (!filteredRomsets_.empty()) {
            sections_.push_back({ "app/retro/sec_romsets"_i18n, "", SectionHeaderStyle::Primary, true, false, false, &filteredRomsets_ });
        }
    } else {
        std::vector<catalog::ScoredSearchItem<Game>> exactStandaloneScored;
        std::vector<catalog::ScoredSearchItem<Game>> exactRomsetsScored;
        std::vector<catalog::ScoredSearchItem<Game>> similarScored;

        for (const auto& game : allGames_) {
            if (!allowedByMode(game)) continue;
            const bool isFav = filterState_.onlyFavorites ? fm.isFavorite(game) : false;
            const bool isInst = filterState_.onlyInstalled ? installedMgr.isAnyVariantInstalled(game) : false;
            if (!catalog::matchesNonSearchFilters(game, filterState_, isFav, isInst)) {
                continue;
            }
            auto match = catalog::evaluateGameSearch(game, filterState_.searchQuery);
            const bool isRom = isRomsetGame(game);
            if (match.tier == catalog::search::SearchMatchTier::Exact) {
                if (isRom) {
                    exactRomsetsScored.push_back({game, match.score});
                } else {
                    exactStandaloneScored.push_back({game, match.score});
                }
            } else if (match.tier == catalog::search::SearchMatchTier::Similar) {
                const int adjustedScore = match.score + (isRom ? 0 : 20);
                similarScored.push_back({game, adjustedScore});
            }
        }

        std::vector<Game> unusedSimilar;
        catalog::finalizeSearchBuckets(
            exactStandaloneScored, similarScored, filteredStandalone_, filteredSimilar_,
            filterState_.sort, true, catalog::SortOption::DEFAULT,
            [](const Game& g) { return &g; });

        std::vector<catalog::ScoredSearchItem<Game>> emptySim;
        catalog::finalizeSearchBuckets(
            exactRomsetsScored, emptySim, filteredRomsets_, unusedSimilar,
            filterState_.sort, true, catalog::SortOption::DEFAULT,
            [](const Game& g) { return &g; });

        if (!filteredStandalone_.empty()) {
            sections_.push_back({
                "app/search/exact_matches"_i18n, "", SectionHeaderStyle::Primary,
                false, true, false, &filteredStandalone_
            });
        }
        if (!filteredRomsets_.empty()) {
            sections_.push_back({
                filteredStandalone_.empty() ? "app/search/exact_matches"_i18n : "app/retro/sec_romsets"_i18n,
                "", SectionHeaderStyle::Primary,
                true, true, false, &filteredRomsets_
            });
        }
        if (!filteredSimilar_.empty()) {
            const bool noExact = sections_.empty();
            sections_.push_back({
                "app/search/similar_matches"_i18n,
                noExact ? "app/search/no_exact_matches"_i18n : "",
                noExact ? SectionHeaderStyle::Warning : SectionHeaderStyle::Secondary,
                false, true, true, &filteredSimilar_
            });
        }
    }

    updateHeaderStats();

    const bool emptyFiltered = sections_.empty() && !allGames_.empty();
    if (emptyHolder && recycler) {
        if (emptyFiltered) {
            if (!emptyState_) {
                emptyState_ = new EmptyState();
                emptyHolder->addView(emptyState_);
            }
            emptyState_->setContent(DashboardIcon::Kind::Search,
                                    "app/empty/search_title"_i18n,
                                    "app/empty/search_sub"_i18n,
                                    "app/empty/reset_filters"_i18n,
                                    [this]() { resetFilters(); });
            emptyHolder->setVisibility(brls::Visibility::VISIBLE);
            recycler->setVisibility(brls::Visibility::GONE);
            if (emptyState_->actionView()) {
                brls::Application::giveFocus(emptyState_->actionView());
            }
            return;
        }
        emptyHolder->setVisibility(brls::Visibility::GONE);
        recycler->setVisibility(brls::Visibility::VISIBLE);
    }

    if (recycler) {
        focusedSection_ = 0;
        focusedGameIndex_ = 0;
        focusedRow_ = 0;
        focusedCol_ = 0;
        recycler->setDefaultCellFocus(brls::IndexPath(0, 0));
        recycler->reloadData();
        std::shared_ptr<std::atomic<bool>> flag = alive_flag_;
        brls::sync([this, flag]() {
            if (!flag->load()) return;
            if (recycler) {
                brls::View* defFocus = recycler->getDefaultFocus();
                if (defFocus) {
                    brls::Application::giveFocus(defFocus);
                }
            }
        });
    }
}

std::vector<Game> RetroCatalogView::gamesForCurrentMode() const {
    if (mode_ == RetroCatalogMode::All) return allGames_;
    std::vector<Game> out;
    out.reserve(allGames_.size());
    for (const auto& g : allGames_) {
        const bool isRom = isRomsetGame(g);
        if (mode_ == RetroCatalogMode::StandaloneOnly && !isRom) out.push_back(g);
        else if (mode_ == RetroCatalogMode::CompilationsOnly && isRom) out.push_back(g);
    }
    return out;
}

void RetroCatalogView::updateHeaderStats() {
    if (!statsHint) return;
    size_t modeTotal = 0;
    if (mode_ == RetroCatalogMode::All) {
        modeTotal = allGames_.size();
    } else {
        for (const auto& g : allGames_) {
            const bool isRom = isRomsetGame(g);
            if ((mode_ == RetroCatalogMode::StandaloneOnly && !isRom) ||
                (mode_ == RetroCatalogMode::CompilationsOnly && isRom)) {
                ++modeTotal;
            }
        }
    }
    size_t totalFiltered = filteredRomsets_.size() + filteredStandalone_.size() + filteredSimilar_.size();
    std::string countStr = "app/retro/games_prefix"_i18n + std::to_string(totalFiltered);
    if (totalFiltered != modeTotal) {
        countStr += "app/retro/of_prefix"_i18n + std::to_string(modeTotal);
    }
    if (!filteredRomsets_.empty()) {
        countStr += "app/retro/romsets_prefix"_i18n + std::to_string(filteredRomsets_.size()) + ")";
    }
    statsHint->setText(ui::style::headerMeta(countStr, {
        ui::style::buttonHint(brls::ControllerButton::BUTTON_LT, brls::ControllerButton::BUTTON_RT, "app/header_hint/jump_az"_i18n),
        ui::style::buttonHint(brls::ControllerButton::BUTTON_LSB, "app/header_hint/view"_i18n),
        ui::style::buttonHint(brls::ControllerButton::BUTTON_BACK, "app/header_hint/refresh"_i18n),
        filterState_.isDefault() ? std::string() : ui::style::buttonHint(brls::ControllerButton::BUTTON_LB, "app/header_hint/reset"_i18n),
        ui::style::buttonHint(brls::ControllerButton::BUTTON_RB, "app/header_hint/filter"_i18n)}));
}

void RetroCatalogView::jumpToNextLetter(bool forward) {
    if (sections_.empty() || !recycler) return;
    const bool hasSearch = catalog::hasEffectiveSearchQuery(filterState_.searchQuery);
    if (hasSearch && filterState_.sort == catalog::SortOption::DEFAULT) {
        if (sections_.size() >= 2) {
            const size_t nextSec = forward
                ? ((focusedSection_ + 1) % sections_.size())
                : ((focusedSection_ + sections_.size() - 1) % sections_.size());
            focusedSection_ = nextSec;
            focusedGameIndex_ = 0;
            focusedRow_ = 0;
            focusedCol_ = 0;
            RetroGridRowCell::s_lastFocusedColumn = 0;
            recycler->setDefaultCellFocus(brls::IndexPath(static_cast<int>(nextSec), 0));
            recycler->selectRowAt(brls::IndexPath(static_cast<int>(nextSec), 0), false);
            brls::Application::giveFocus(recycler);
            brls::Application::clearNotifications();
            brls::Application::notify(sections_[nextSec].title);
        }
        return;
    }
    size_t sec = focusedSection_;
    if (sec >= sections_.size()) sec = 0;
    const auto* gList = sections_[sec].games;
    if (!gList || gList->empty()) return;

    size_t currentIdx = std::min(focusedGameIndex_, gList->size() - 1);
    auto getFirstChar = [](const std::string& title) -> char32_t {
        std::string cleaned = cleanRetroTitle(title);
        cleaned = normalizeTitleForSort(cleaned);
        if (cleaned.empty()) return 0;
        return static_cast<char32_t>(static_cast<unsigned char>(std::toupper(cleaned[0])));
    };
    const char32_t currentChar = getFirstChar((*gList)[currentIdx].title);

    auto focusIndex = [this, sec](size_t idx) {
        focusedSection_ = sec;
        focusedGameIndex_ = idx;
        if (isListView_) {
            focusedRow_ = static_cast<int>(idx);
            focusedCol_ = 0;
            RetroGridRowCell::s_lastFocusedColumn = 0;
            recycler->selectRowAt(brls::IndexPath(static_cast<int>(sec), static_cast<int>(idx)), true);
        } else {
            focusedRow_ = static_cast<int>(idx / 6);
            focusedCol_ = static_cast<int>(idx % 6);
            RetroGridRowCell::s_lastFocusedColumn = focusedCol_;
            recycler->selectRowAt(brls::IndexPath(static_cast<int>(sec), focusedRow_), true);
        }
    };

    if (forward) {
        for (size_t i = currentIdx + 1; i < gList->size(); ++i) {
            char32_t c = getFirstChar((*gList)[i].title);
            if (c != currentChar && c != 0) {
                focusIndex(i);
                return;
            }
        }
    } else if (currentIdx > 0) {
        for (int i = static_cast<int>(currentIdx) - 1; i >= 0; --i) {
            char32_t c = getFirstChar((*gList)[i].title);
            if (c != currentChar && c != 0) {
                while (i > 0 && getFirstChar((*gList)[i - 1].title) == c) --i;
                focusIndex(static_cast<size_t>(i));
                return;
            }
        }
    }
}

void RetroCatalogView::resetFilters() {
    filterState_.reset();
    filterBadgeLabel_.clear();
    updateHeaderTitle();
    filterCatalog();
    brls::Application::notify("app/catalog/filters_reset"_i18n);
}

void RetroCatalogView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    updateEmulatorBadge();
    // A game may have been downloaded or removed meanwhile: redraw its "on SD" mark.
    if (recycler && !sections_.empty() && recycler->getVisibility() == brls::Visibility::VISIBLE) {
        recycler->reloadData();
    }
}

void RetroCatalogView::willDisappear(bool resetState) {
    brls::Activity::willDisappear(resetState);
}

int RetroCatalogView::RetroDataSource::numberOfSections(brls::RecyclerFrame* recycler) {
    return static_cast<int>(parent_->sections_.size());
}

int RetroCatalogView::RetroDataSource::numberOfRows(brls::RecyclerFrame* recycler, int section) {
    if (section < 0 || section >= static_cast<int>(parent_->sections_.size())) return 0;
    const auto* gList = parent_->sections_[section].games;
    if (!gList) return 0;

    if (parent_->isListView_) {
        return static_cast<int>(gList->size());
    } else {
        return static_cast<int>((gList->size() + 5) / 6);
    }
}

std::string RetroCatalogView::RetroDataSource::titleForHeader(brls::RecyclerFrame* recycler, int section) {
    if (section < 0 || section >= static_cast<int>(parent_->sections_.size())) return "";
    const auto& sec = parent_->sections_[static_cast<size_t>(section)];
    if (!sec.forceHeader && parent_->sections_.size() == 1) {
        return ""; // one kind of release: no header needed
    }
    return sec.title;
}

float RetroCatalogView::RetroDataSource::heightForHeader(brls::RecyclerFrame* recycler, int section) {
    std::string title = titleForHeader(recycler, section);
    return SectionHeaderCell::preferredHeight(!title.empty(), section == 0);
}

brls::RecyclerCell* RetroCatalogView::RetroDataSource::cellForHeader(brls::RecyclerFrame* recycler, int section) {
    auto* header = dynamic_cast<SectionHeaderCell*>(recycler->dequeueReusableCell("SectionHeader"));
    if (!header) header = new SectionHeaderCell();
    std::string title = titleForHeader(recycler, section);
    if (!title.empty() && section >= 0 && section < static_cast<int>(parent_->sections_.size())) {
        const auto& sec = parent_->sections_[static_cast<size_t>(section)];
        const auto* gList = sec.games;
        size_t count = gList ? gList->size() : 0;
        std::string countStr = util::pluralize(sec.isRomset ? "app/plural/torrents" : "app/plural/games", static_cast<long long>(count));
        header->configure(sec.title, countStr, sec.headerStyle, section == 0, sec.subtitle);
        header->setVisibility(brls::Visibility::VISIBLE);
        header->setHeight(heightForHeader(recycler, section));
    } else {
        header->setVisibility(brls::Visibility::GONE);
        header->setHeight(0.0f);
    }
    return header;
}

float RetroCatalogView::RetroDataSource::heightForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) {
    return parent_->isListView_ ? 84.0f : 308.0f;
}

brls::RecyclerCell* RetroCatalogView::RetroDataSource::cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) {
    if (index.section >= parent_->sections_.size()) return nullptr;
    const auto* gList = parent_->sections_[index.section].games;
    if (!gList) return nullptr;
    const auto& games = *gList;

    // 1. LIST VIEW MODE
    if (parent_->isListView_) {
        RetroListRowCell* cell = dynamic_cast<RetroListRowCell*>(recycler->dequeueReusableCell("ListRow"));
        if (!cell) cell = RetroListRowCell::create();

        if (!cell->imageToken) cell->imageToken = std::make_shared<bool>(true);

        if (index.row < 0 || static_cast<size_t>(index.row) >= games.size()) {
            cell->setVisibility(brls::Visibility::INVISIBLE);
            return cell;
        }

        cell->setVisibility(brls::Visibility::VISIBLE);
        size_t gameIdx = static_cast<size_t>(index.row);
        const auto& game = games[gameIdx];
        std::string cleanName = cleanRetroTitle(game.title);

        cell->title->setText(cleanName);
        cell->size->setText(game.size);

        const bool hasGenre = !util::isPlaceholderValue(game.genre);
        std::string metaStr = (util::isPlaceholderValue(game.year) ? "" : (game.year + " · ")) +
                              (hasGenre ? game.genre : parent_->consoleInfo_.name);
        cell->meta->setText(metaStr);

        GameLangBadge badge = getGameLangBadge(game, getActiveBadgeLocale(), brls::Application::getLocale());
        if (!badge.text.empty()) {
            cell->lang->setVisibility(brls::Visibility::VISIBLE);
            cell->lang->setText(badge.text);
            cell->lang->setBackgroundColor(badge.color);
        } else {
            cell->lang->setVisibility(brls::Visibility::GONE);
        }

        // Action Tag styling: on the SD card / Romset / Standalone
        bool isRom = isRomsetGame(game);
        if (catalog::InstalledRetroGames::instance().isAnyVariantInstalled(game)) {
            cell->actionBox->setBackgroundColor(nvgRGBA(38, 166, 91, 40));
            cell->actionLabel->setTextColor(ThemeManager::instance().isCurrentThemeLight() ? nvgRGB(22, 128, 61) : nvgRGB(46, 204, 113));
            cell->actionLabel->setText("app/retro/on_sd"_i18n);
        } else if (isRom) {
            cell->actionBox->setBackgroundColor(nvgRGBA(255, 170, 0, 35));
            cell->actionLabel->setTextColor(nvgRGBA(255, 170, 0, 255));
            cell->actionLabel->setText(ui::style::buttonHint(brls::ControllerButton::BUTTON_A, "app/retro/btn_download_set"_i18n));
        } else {
            cell->actionBox->setBackgroundColor(ThemeManager::instance().getDimAccentColor());
            cell->actionLabel->setTextColor(ThemeManager::instance().getAccentColor());
            cell->actionLabel->setText(ui::style::buttonHint(brls::ControllerButton::BUTTON_A, "app/retro/btn_download_rom"_i18n));
        }

        const auto statsData = catalog::retro::aggregateRetroGameStats(game);
        if (cell->statsBox) {
            if (statsData && (statsData->seeds > 0 || statsData->leeches > 0)) {
                cell->statsBox->setVisibility(brls::Visibility::VISIBLE);
                if (cell->seeds) cell->seeds->setText(std::to_string(statsData->seeds));
                if (cell->leeches) cell->leeches->setText(std::to_string(statsData->leeches));
            } else {
                cell->statsBox->setVisibility(brls::Visibility::GONE);
            }
        }

        cell->cover->setClipsToBounds(false);
        cell->cover->setScalingType(brls::ImageScalingType::FIT);
        int effectivePriority = static_cast<int>(gameIdx);
        for (size_t s = 0; s < index.section && s < parent_->sections_.size(); ++s) {
            if (parent_->sections_[s].games) {
                effectivePriority += static_cast<int>(parent_->sections_[s].games->size());
            }
        }
        setImageFromHTTPS(cell->cover, game.cover, cell->imageToken, "romfs:/img/retro_cover_placeholder.png", false, "", effectivePriority, 0);

        cell->getFocusEvent()->clear();
        cell->getFocusLostEvent()->clear();

        cell->getFocusEvent()->subscribe([this, cell, section = index.section, gameIdx, effectivePriority](brls::View*) {
            parent_->focusedSection_ = section;
            parent_->focusedGameIndex_ = gameIdx;
            net::ImageDownloader::instance().setFocusedPosition(effectivePriority, 0);
            cell->title->setTextColor(ThemeManager::instance().getAccentColor());
            cell->setBackgroundColor(ThemeManager::instance().getDimAccentColor());
        });

        cell->getFocusLostEvent()->subscribe([cell](brls::View*) {
            cell->title->setTextColor(ThemeManager::instance().getTextPrimaryColor());
            cell->setBackgroundColor(nvgRGBA(0, 0, 0, 0));
        });

        std::string cid = parent_->consoleInfo_.id;
        cell->registerClickAction([game, cid](brls::View*) {
            brls::Application::pushActivity(new GameDetailView(game, cid));
            return true;
        });
        cell->registerAction("hints/ok"_i18n, brls::ControllerButton::BUTTON_A, [game, cid](brls::View*) {
            brls::Application::pushActivity(new GameDetailView(game, cid));
            return true;
        });

        return cell;
    }

    // 2. GRID VIEW MODE (6 Columns)
    RetroGridRowCell* rowCell = dynamic_cast<RetroGridRowCell*>(recycler->dequeueReusableCell("GridRow"));
    if (!rowCell) rowCell = RetroGridRowCell::create();

    if (!rowCell->imageToken) rowCell->imageToken = std::make_shared<bool>(true);

    int row = index.row;
    if (row < 0) return rowCell;
    struct CardRefs {
        brls::Box* card;
        brls::Image* cover;
        brls::Label* lang;
        brls::Label* stats;
        brls::Label* title;
        brls::Label* size;
        brls::Label* romBadge;
        brls::Box* statsBox;
        brls::Label* seeds;
        brls::Label* leeches;
    } cards[6] = {
        { rowCell->card0, rowCell->cover0, rowCell->lang0, rowCell->stats0, rowCell->title0, rowCell->size0, rowCell->romBadge0, rowCell->statsBox0, rowCell->seeds0, rowCell->leeches0 },
        { rowCell->card1, rowCell->cover1, rowCell->lang1, rowCell->stats1, rowCell->title1, rowCell->size1, rowCell->romBadge1, rowCell->statsBox1, rowCell->seeds1, rowCell->leeches1 },
        { rowCell->card2, rowCell->cover2, rowCell->lang2, rowCell->stats2, rowCell->title2, rowCell->size2, rowCell->romBadge2, rowCell->statsBox2, rowCell->seeds2, rowCell->leeches2 },
        { rowCell->card3, rowCell->cover3, rowCell->lang3, rowCell->stats3, rowCell->title3, rowCell->size3, rowCell->romBadge3, rowCell->statsBox3, rowCell->seeds3, rowCell->leeches3 },
        { rowCell->card4, rowCell->cover4, rowCell->lang4, rowCell->stats4, rowCell->title4, rowCell->size4, rowCell->romBadge4, rowCell->statsBox4, rowCell->seeds4, rowCell->leeches4 },
        { rowCell->card5, rowCell->cover5, rowCell->lang5, rowCell->stats5, rowCell->title5, rowCell->size5, rowCell->romBadge5, rowCell->statsBox5, rowCell->seeds5, rowCell->leeches5 }
    };

    int effectiveRow = row;
    for (size_t s = 0; s < index.section && s < parent_->sections_.size(); ++s) {
        if (parent_->sections_[s].games) {
            effectiveRow += static_cast<int>((parent_->sections_[s].games->size() + 5) / 6);
        }
    }

    for (int i = 0; i < 6; ++i) {
        size_t gameIdx = static_cast<size_t>(row * 6 + i);
        if (gameIdx < games.size()) {
            brls::Box* cardBox = cards[i].card;
            if (!cardBox) continue;

            const auto& game = games[gameIdx];
            cardBox->setVisibility(brls::Visibility::VISIBLE);
            cardBox->setFocusable(true);

            // One line with an ellipsis; scrolls in full while the card is focused
            brls::Label* titleLabel = cards[i].title;
            titleLabel->setText(cleanRetroTitle(game.title));
            titleLabel->setTextColor(ThemeManager::instance().getTextPrimaryColor());
            cards[i].size->setText(game.size);

            // Badge styling on cover: ROMSET / HACK / Versions count / hidden for clean single game
            bool isRom = isRomsetGame(game);
            if (cards[i].romBadge) {
                if (isRom) {
                    cards[i].romBadge->setVisibility(brls::Visibility::VISIBLE);
                    cards[i].romBadge->setText("  " + "app/retro/badge_romset"_i18n + "  ");
                    cards[i].romBadge->setBackgroundColor(nvgRGBA(234, 88, 12, 225));
                    cards[i].romBadge->setTextColor(nvgRGB(255, 255, 255));
                } else if (catalog::retro::hasHackVariant(game)) {
                    cards[i].romBadge->setVisibility(brls::Visibility::VISIBLE);
                    cards[i].romBadge->setText("  " + "app/retro/badge_hack"_i18n + "  ");
                    cards[i].romBadge->setBackgroundColor(nvgRGBA(147, 51, 234, 225));
                    cards[i].romBadge->setTextColor(nvgRGB(255, 255, 255));
                } else if (game.variants.size() > 1) {
                    cards[i].romBadge->setVisibility(brls::Visibility::VISIBLE);
                    cards[i].romBadge->setText("  " + brls::getStr("app/retro/badge_versions_fmt", std::to_string(game.variants.size())) + "  ");
                    cards[i].romBadge->setBackgroundColor(nvgRGBA(30, 136, 229, 225));
                    cards[i].romBadge->setTextColor(nvgRGB(255, 255, 255));
                } else {
                    cards[i].romBadge->setVisibility(brls::Visibility::GONE);
                }
            }

            const auto statsData = catalog::retro::aggregateRetroGameStats(game);
            if (cards[i].statsBox) {
                if (statsData && (statsData->seeds > 0 || statsData->leeches > 0)) {
                    cards[i].statsBox->setVisibility(brls::Visibility::VISIBLE);
                    if (cards[i].seeds) cards[i].seeds->setText(std::to_string(statsData->seeds));
                    if (cards[i].leeches) cards[i].leeches->setText(std::to_string(statsData->leeches));
                } else {
                    cards[i].statsBox->setVisibility(brls::Visibility::GONE);
                }
            }

            cardBox->getFocusEvent()->clear();
            cardBox->getFocusLostEvent()->clear();

            cardBox->getFocusEvent()->subscribe([this, titleLabel, section = index.section, effectiveRow, i, gameIdx](brls::View* v) {
                if (v->isFocused()) {
                    RetroGridRowCell::s_lastFocusedColumn = i;
                    parent_->focusedSection_ = section;
                    parent_->focusedGameIndex_ = gameIdx;
                    net::ImageDownloader::instance().setFocusedPosition(effectiveRow, i);
                }
                titleLabel->setTextColor(ThemeManager::instance().getAccentColor());
                titleLabel->setAnimated(true);
            });

            cardBox->getFocusLostEvent()->subscribe([titleLabel](brls::View*) {
                titleLabel->setTextColor(ThemeManager::instance().getTextPrimaryColor());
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

            if (catalog::InstalledRetroGames::instance().isAnyVariantInstalled(game)) {
                cards[i].stats->setVisibility(brls::Visibility::VISIBLE);
                cards[i].stats->setText("  " + "app/retro/on_sd"_i18n + "  ");
                cards[i].stats->setBackgroundColor(nvgRGBA(38, 166, 91, 230));
            } else {
                cards[i].stats->setVisibility(brls::Visibility::GONE);
            }

            cards[i].size->setText(game.size);
            cards[i].size->setTextColor(ui::style::textSecondary());

            cards[i].cover->setClipsToBounds(false);
            cards[i].cover->setScalingType(brls::ImageScalingType::FIT);
            setImageFromHTTPS(cards[i].cover, game.cover, rowCell->imageToken, "romfs:/img/retro_cover_placeholder.png", false, "", effectiveRow, i);

            std::string cid = parent_->consoleInfo_.id;
            cardBox->registerClickAction([game, cid](brls::View*) {
                brls::Application::pushActivity(new GameDetailView(game, cid));
                return true;
            });
            cardBox->registerAction("hints/ok"_i18n, brls::ControllerButton::BUTTON_A, [game, cid](brls::View*) {
                brls::Application::pushActivity(new GameDetailView(game, cid));
                return true;
            });
        } else {
            if (cards[i].card) {
                cards[i].card->setVisibility(brls::Visibility::INVISIBLE);
                cards[i].card->setFocusable(false);
            }
        }
    }

    return rowCell;
}

} // namespace ui
