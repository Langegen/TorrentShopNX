#include "RetroConsoleHubView.hpp"

#include "BannerArtCache.hpp"
#include "EmptyState.hpp"
#include "EmulatorInstallDialog.hpp"
#include "FavoritesManager.hpp"
#include "HubComponents.hpp"
#include "HubGamePreviewCard.hpp"
#include "RetroEmulatorsView.hpp"
#include "VirtualKeyboard.hpp"
#include "style/HeaderHints.hpp"
#include "style/UiTokens.hpp"
#include "../catalog/game_stats_manager.h"
#include "../catalog/genre_taxonomy.hpp"
#include "../catalog/installed_retro_games.h"
#include "../catalog/retro_catalog_normalizer.hpp"
#include "../catalog/retro_emulator_manager.h"
#include "../catalog/retro_readiness.h"
#include "../utils/i18n_plural.h"
#include "../utils/log.h"
#include "../utils/string_utils.h"

#include <algorithm>
#include <unordered_set>

using namespace brls::literals;

namespace ui {

namespace {

constexpr int kDebounceMs = 70;
constexpr size_t kPreviewMaxGames = 5;

struct GenreVisualMeta {
    const char* iconId;
    const char* artRes;
    NVGcolor color;
};

GenreVisualMeta visualForCanonicalGenre(const std::string& genreId) {
    if (genreId == "action")          return {"action-tps",      "img/collections/action_adventure.jpg", nvgRGB(2, 132, 199)};
    if (genreId == "adventure")       return {"adventure",       "img/collections/action_adventure.jpg", nvgRGB(29, 78, 216)};
    if (genreId == "platformer")      return {"platformer",      "img/collections/platformers.jpg",      nvgRGB(3, 105, 161)};
    if (genreId == "arcade")          return {"arcade",          "img/collections/arcade.jpg",           nvgRGB(67, 56, 202)};
    if (genreId == "puzzle")          return {"puzzle",          "img/collections/puzzles.jpg",          nvgRGB(124, 58, 237)};
    if (genreId == "rpg")             return {"rpg",             "img/collections/rpg_jrpg.jpg",         nvgRGB(190, 24, 93)};
    if (genreId == "simulation")      return {"simulators",      "img/collections/simulation_cozy.jpg",  nvgRGB(13, 148, 136)};
    if (genreId == "strategy")        return {"strategy-tbs",    "img/collections/strategy_tactics.jpg", nvgRGB(37, 99, 235)};
    if (genreId == "visual_novel")    return {"visual_novel",    "img/collections/visual_novels.jpg",    nvgRGB(192, 38, 211)};
    if (genreId == "horror")          return {"horror",          "img/collections/horror.jpg",           nvgRGB(147, 51, 234)};
    if (genreId == "shooter")         return {"action-fps",      "img/collections/shooters.jpg",         nvgRGB(225, 29, 72)};
    if (genreId == "party")           return {"party",           "img/collections/party_multiplayer.jpg",nvgRGB(234, 88, 12)};
    if (genreId == "metroidvania")    return {"metroidvania",    "img/collections/metroidvania.jpg",     nvgRGB(8, 145, 178)};
    if (genreId == "card_board")      return {"card_board",      "img/collections/puzzles.jpg",          nvgRGB(91, 33, 182)};
    if (genreId == "roguelike")       return {"roguelike",       "img/collections/roguelike_roguelite.jpg", nvgRGB(194, 65, 12)};
    if (genreId == "point_and_click") return {"point_and_click", "img/collections/action_adventure.jpg", nvgRGB(14, 116, 144)};
    if (genreId == "racing")          return {"racing",          "img/collections/racing.jpg",           nvgRGB(220, 38, 38)};
    if (genreId == "music")           return {"music",           "img/collections/party_multiplayer.jpg",nvgRGB(219, 39, 119)};
    if (genreId == "fighting")        return {"fighting",        "img/collections/shooters.jpg",         nvgRGB(185, 28, 28)};
    if (genreId == "hidden_objects")  return {"hidden-object",   "img/collections/puzzles.jpg",          nvgRGB(109, 40, 217)};
    if (genreId == "stealth")         return {"stealth",         "img/collections/horror.jpg",           nvgRGB(71, 85, 105)};
    if (genreId == "education")       return {"education",       "img/collections/simulation_cozy.jpg",  nvgRGB(22, 163, 74)};
    if (genreId == "sports")          return {"sports",          "img/collections/sports.jpg",           nvgRGB(21, 128, 61)};
    return {"retro_other", "img/collections/all_catalog.jpg", nvgRGB(59, 130, 246)};
}

std::string previewKeyForTitle(const std::string& rawTitle) {
    std::string clean = cleanRetroTitle(rawTitle);
    std::string low = util::toLowerUtf8(clean);
    std::string out;
    out.reserve(low.size());
    for (unsigned char c : low) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::vector<Game> pickTopSectionPreview(const std::vector<Game>& games,
                                        const std::vector<size_t>& indices,
                                        bool preserveOrder) {
    auto& statsMgr = catalog::GameStatsManager::instance();
    statsMgr.ensureLoaded();

    struct Cand {
        size_t gameIdx = 0;
        bool hasCover = false;
        uint8_t rating = 0;
        int64_t downloads = 0;
        int32_t seeds = 0;
        size_t orderPos = 0;
    };

    std::vector<Cand> cands;
    cands.reserve(indices.size());
    for (size_t pos = 0; pos < indices.size(); ++pos) {
        size_t idx = indices[pos];
        if (idx >= games.size()) continue;
        const Game& g = games[idx];
        if (g.title.empty()) continue;
        Cand c;
        c.gameIdx = idx;
        c.hasCover = !g.cover.empty();
        c.rating = g.rating;
        c.orderPos = pos;
        if (auto st = catalog::retro::aggregateRetroGameStats(g)) {
            c.downloads = st->downloads;
            c.seeds = st->seeds;
        }
        cands.push_back(c);
    }

    if (!preserveOrder) {
        auto cmp = [](const Cand& a, const Cand& b) {
            if (a.hasCover != b.hasCover) return a.hasCover > b.hasCover;
            if (a.rating != b.rating) return a.rating > b.rating;
            if (a.downloads != b.downloads) return a.downloads > b.downloads;
            if (a.seeds != b.seeds) return a.seeds > b.seeds;
            return a.orderPos < b.orderPos;
        };
        const size_t cap = std::min<size_t>(cands.size(), 48);
        if (cands.size() > cap) {
            std::partial_sort(cands.begin(), cands.begin() + cap, cands.end(), cmp);
            cands.resize(cap);
        } else {
            std::sort(cands.begin(), cands.end(), cmp);
        }
    }

    std::vector<Game> out;
    out.reserve(kPreviewMaxGames);
    std::unordered_set<std::string> seenTitles;
    std::unordered_set<std::string> seenCovers;
    for (const auto& c : cands) {
        const Game& g = games[c.gameIdx];
        std::string k = previewKeyForTitle(g.title);
        if (!k.empty() && seenTitles.count(k)) continue;
        if (!g.cover.empty() && seenCovers.count(g.cover)) continue;
        if (!k.empty()) seenTitles.insert(std::move(k));
        if (!g.cover.empty()) seenCovers.insert(g.cover);
        out.push_back(g);
        if (out.size() >= kPreviewMaxGames) break;
    }
    return out;
}

} // namespace

RetroConsoleHubView::RetroConsoleHubView(const catalog::RetroConsoleInfo& consoleInfo)
    : consoleInfo_(consoleInfo),
      previewImageToken_(std::make_shared<bool>(true)),
      alive_(std::make_shared<std::atomic<bool>>(true)) {
}

RetroConsoleHubView::~RetroConsoleHubView() {
    alive_->store(false);
    if (debounceDelayId_ != 0) {
        brls::cancelDelay(debounceDelayId_);
        debounceDelayId_ = 0;
    }
    if (previewImageToken_) *previewImageToken_ = false;
    ThemeManager::instance().unsubscribe(themeSub_);
}

void RetroConsoleHubView::onContentAvailable() {
    if (titleLabel) {
        titleLabel->setSingleLine(true);
        titleLabel->setText(consoleInfo_.name);
        titleLabel->addGestureRecognizer(new brls::TapGestureRecognizer(titleLabel, [this]() {
            openQuickSearch();
        }));
    }

    if (leftHost && !sidebarPanel_) {
        sidebarPanel_ = new HubSidebarPanel(348.0f);
        leftHost->addView(sidebarPanel_);
    }

    if (rightPanel && !banner_) {
        rightPanel->clearViews();
        banner_ = new HubHeroBanner();
        rightPanel->addView(banner_);

        previewContentHost_ = new brls::Box();
        previewContentHost_->setAxis(brls::Axis::COLUMN);
        previewContentHost_->setWidthPercentage(100.0f);
        previewContentHost_->setGrow(1.0f);
        previewContentHost_->setShrink(1.0f);
        rightPanel->addView(previewContentHost_);
    }

    updateEmulatorBadge();
    if (emuBadge) {
        emuBadge->addGestureRecognizer(new brls::TapGestureRecognizer(emuBadge, [this]() {
            triggerEmulatorAction();
        }));
    }

    this->registerAction("app/actions/search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View*) {
        openQuickSearch();
        return true;
    });

    this->registerAction("app/retro/action_emulator"_i18n, brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        triggerEmulatorAction();
        return true;
    });

    this->registerAction("app/retro/action_emulator"_i18n, brls::ControllerButton::BUTTON_START, [this](brls::View*) {
        triggerEmulatorAction();
        return true;
    }, true);

    this->registerAction("app/header_hint/refresh"_i18n, brls::ControllerButton::BUTTON_BACK, [this](brls::View*) {
        if (!loading_) loadCatalogAsync(true);
        return true;
    });

    themeSub_ = ThemeManager::instance().subscribe([this, flag = alive_]() {
        if (!flag->load()) return;
        if (sidebarPanel_) sidebarPanel_->applyTheme();
        updateEmulatorBadge();
        updateHeaderStats();
        if (!sections_.empty()) {
            buildSidebar();
            updateBanner(false);
            rebuildPreviewCards(false);
        }
    });

    loadCatalogAsync(false);
}

void RetroConsoleHubView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    updateEmulatorBadge();
    if (!loadedGames_ || loadedGames_->empty()) return;

    // Refresh favorites count & preview cards on return
    auto& fm = catalog::FavoritesManager::instance();
    for (auto& sec : sections_) {
        if (sec.id == "favorites") {
            sec.gameIndices.clear();
            for (size_t i = 0; i < loadedGames_->size(); ++i) {
                if (fm.isFavorite((*loadedGames_)[i])) {
                    sec.gameIndices.push_back(i);
                }
            }
            sec.previewGames = pickTopSectionPreview(*loadedGames_, sec.gameIndices, false);
            if (auto it = sidebarRows_.find("favorites"); it != sidebarRows_.end() && it->second) {
                it->second->setCountText(std::to_string(sec.gameIndices.size()));
            }
            break;
        }
    }
    updateBanner(false);
    rebuildPreviewCards(false);
}

void RetroConsoleHubView::loadCatalogAsync(bool forceRefresh) {
    loading_ = true;
    if (loadingBox) loadingBox->setVisibility(brls::Visibility::VISIBLE);
    if (progressSpinner) progressSpinner->setVisibility(brls::Visibility::VISIBLE);
    if (loadingLabel) {
        loadingLabel->setText(forceRefresh ? "app/retro/updating_from_github"_i18n : "app/retro/loading_console"_i18n);
    }
    if (emptyHolder) emptyHolder->setVisibility(brls::Visibility::GONE);
    if (mainBody) mainBody->setVisibility(brls::Visibility::GONE);
    if (statsHint) statsHint->setText(forceRefresh ? "app/retro/downloading_db_update"_i18n : "app/retro/loading_db"_i18n);

    auto flag = alive_;
    const std::string cid = consoleInfo_.id;
    const bool wasLegacy = !forceRefresh &&
        catalog::RetroCatalogManager::instance().isConsoleCatalogCached(cid) &&
        !catalog::RetroCatalogManager::instance().isConsoleCatalogV2(cid);

    brls::async([this, flag, cid, forceRefresh, wasLegacy]() {
        std::vector<Game> loaded;
        auto progCb = [this, flag](float prog, const std::string& status) {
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
        };

        bool ok = forceRefresh
            ? catalog::RetroCatalogManager::instance().refreshConsoleCatalog(cid, loaded, progCb)
            : catalog::RetroCatalogManager::instance().loadConsoleGames(cid, loaded, true, progCb);

        if (!flag->load()) return;

        brls::sync([this, flag, ok, forceRefresh, wasLegacy, cid, games = std::move(loaded)]() mutable {
            if (!flag->load()) return;
            loading_ = false;
            if (loadingBox) loadingBox->setVisibility(brls::Visibility::GONE);

            if (!ok || games.empty()) {
                if (forceRefresh && loadedGames_ && !loadedGames_->empty()) {
                    brls::Application::notify("app/retro/update_db_failed"_i18n);
                    if (mainBody) mainBody->setVisibility(brls::Visibility::VISIBLE);
                    updateHeaderStats();
                    returnFocusToSidebar();
                    return;
                }
                if (mainBody) mainBody->setVisibility(brls::Visibility::GONE);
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
                                            [this]() { loadCatalogAsync(true); });
                    emptyHolder->setVisibility(brls::Visibility::VISIBLE);
                    if (emptyState_->actionView()) {
                        brls::Application::giveFocus(emptyState_->actionView());
                    }
                }
                return;
            }

            loadedGames_ = std::make_shared<const std::vector<Game>>(std::move(games));
            buildSections();
            buildSidebar();
            updateHeaderStats();
            updateBanner(false);
            rebuildPreviewCards(false);

            // Prewarm hero art for this console + genre banners
            std::vector<std::string> artPaths;
            artPaths.reserve(sections_.size());
            for (const auto& sec : sections_) {
                if (!sec.artResPath.empty()) artPaths.push_back(sec.artResPath);
            }
            BannerArtCache::instance().prewarm(artPaths);

            if (mainBody) mainBody->setVisibility(brls::Visibility::VISIBLE);
            returnFocusToSidebar();
            if (forceRefresh) {
                brls::Application::notify("app/retro/db_updated_count"_i18n + std::to_string(loadedGames_->size()));
            } else if (wasLegacy && catalog::RetroCatalogManager::instance().isConsoleCatalogV2(cid)) {
                brls::Application::notify(brls::getStr("app/retro/upgraded_to_v2_notify", std::to_string(loadedGames_->size())));
            }
        });
    });
}

void RetroConsoleHubView::buildSections() {
    sections_.clear();
    if (!loadedGames_) return;

    const auto& games = *loadedGames_;
    auto& fm = catalog::FavoritesManager::instance();
    auto& statsMgr = catalog::GameStatsManager::instance();
    statsMgr.ensureLoaded();

    std::vector<size_t> standaloneIdx;
    std::vector<size_t> compilationIdx;
    std::vector<size_t> favIdx;
    std::vector<size_t> rusIdx;
    std::vector<size_t> hacksIdx;
    std::unordered_map<std::string, std::vector<size_t>> byGenre;

    for (size_t i = 0; i < games.size(); ++i) {
        const Game& g = games[i];
        if (fm.isFavorite(g)) {
            favIdx.push_back(i);
        }
        if (isRomsetGame(g)) {
            compilationIdx.push_back(i);
            continue;
        }

        standaloneIdx.push_back(i);
        if (catalog::retro::hasRussianVariant(g)) {
            rusIdx.push_back(i);
        }
        if (catalog::retro::hasHackVariant(g)) {
            hacksIdx.push_back(i);
        }

        auto canonGenres = catalog::extractGameCanonicalGenres(g.genre);
        for (const auto& gid : canonGenres) {
            byGenre[gid].push_back(i);
        }
    }

    // Top-rated / most popular standalone games (cap 100)
    std::vector<size_t> topIdx = standaloneIdx;
    std::sort(topIdx.begin(), topIdx.end(), [&games](size_t a, size_t b) {
        const Game& ga = games[a];
        const Game& gb = games[b];
        if (ga.rating != gb.rating) return ga.rating > gb.rating;
        auto sa = catalog::retro::aggregateRetroGameStats(ga);
        auto sb = catalog::retro::aggregateRetroGameStats(gb);
        int64_t da = sa ? sa->downloads : 0;
        int64_t db = sb ? sb->downloads : 0;
        if (da != db) return da > db;
        int32_t sda = sa ? sa->seeds : 0;
        int32_t sdb = sb ? sb->seeds : 0;
        if (sda != sdb) return sda > sdb;
        return ga.sort_key < gb.sort_key;
    });
    if (topIdx.size() > 100) topIdx.resize(100);

    const std::string consoleArt = "img/retro/" + consoleInfo_.id + ".jpg";

    // 1. All standalone games
    {
        HubSectionEntry sec;
        sec.id = "all_games";
        sec.title = "app/retro/hub_all_games"_i18n;
        sec.description = "app/retro/hub_all_games_desc"_i18n;
        sec.iconId = consoleInfo_.id;
        sec.artResPath = consoleArt;
        sec.color = consoleInfo_.color;
        sec.isMain = true;
        sec.mode = RetroCatalogMode::StandaloneOnly;
        sec.filterState.sort = catalog::SortOption::TITLE_ASC;
        sec.gameIndices = standaloneIdx;
        sec.previewGames = pickTopSectionPreview(games, sec.gameIndices, false);
        sections_.push_back(std::move(sec));
    }

    // 2. Favorites (for this console)
    {
        HubSectionEntry sec;
        sec.id = "favorites";
        sec.title = "app/collections/favorites"_i18n;
        sec.description = "app/collections/favorites_desc"_i18n;
        sec.iconId = "favorites";
        sec.artResPath = "img/collections/favorites.jpg";
        sec.color = nvgRGB(217, 119, 6);
        sec.isMain = true;
        sec.mode = RetroCatalogMode::All;
        sec.filterState.onlyFavorites = true;
        sec.filterState.sort = catalog::SortOption::TITLE_ASC;
        sec.gameIndices = std::move(favIdx);
        sec.previewGames = pickTopSectionPreview(games, sec.gameIndices, false);
        sections_.push_back(std::move(sec));
    }

    // 3. Russian translations
    if (!rusIdx.empty()) {
        HubSectionEntry sec;
        sec.id = "russian";
        sec.title = "app/retro/hub_russian"_i18n;
        sec.description = "app/retro/hub_russian_desc"_i18n;
        sec.iconId = "russian";
        sec.artResPath = consoleArt;
        sec.color = nvgRGB(14, 165, 233);
        sec.isMain = true;
        sec.mode = RetroCatalogMode::StandaloneOnly;
        sec.filterState.lang = catalog::LanguageFilter::RUSSIAN_ONLY;
        sec.filterState.langs = {catalog::LanguageFilter::RUSSIAN_ONLY};
        sec.filterState.sort = catalog::SortOption::TITLE_ASC;
        sec.gameIndices = std::move(rusIdx);
        sec.previewGames = pickTopSectionPreview(games, sec.gameIndices, false);
        sections_.push_back(std::move(sec));
    }

    // 4. Top / Best
    if (!topIdx.empty()) {
        HubSectionEntry sec;
        sec.id = "top_rated";
        sec.title = "app/retro/hub_top_rated"_i18n;
        sec.description = "app/retro/hub_top_rated_desc"_i18n;
        sec.iconId = "top_100";
        sec.artResPath = "img/collections/top_100.jpg";
        sec.color = nvgRGB(184, 115, 0);
        sec.isMain = true;
        sec.mode = RetroCatalogMode::StandaloneOnly;
        sec.filterState.sort = catalog::SortOption::DOWNLOADS_DESC;
        sec.gameIndices = std::move(topIdx);
        sec.previewGames = pickTopSectionPreview(games, sec.gameIndices, true);
        sections_.push_back(std::move(sec));
    }

    // 5. Hacks & Mods
    if (!hacksIdx.empty()) {
        HubSectionEntry sec;
        sec.id = "hacks";
        sec.title = "app/retro/hub_hacks"_i18n;
        sec.description = "app/retro/hub_hacks_desc"_i18n;
        sec.iconId = "hacks";
        sec.artResPath = consoleArt;
        sec.color = nvgRGB(147, 51, 234);
        sec.isMain = true;
        sec.mode = RetroCatalogMode::StandaloneOnly;
        sec.filterState.onlyHacks = true;
        sec.filterState.sort = catalog::SortOption::TITLE_ASC;
        sec.gameIndices = std::move(hacksIdx);
        sec.previewGames = pickTopSectionPreview(games, sec.gameIndices, false);
        sections_.push_back(std::move(sec));
    }

    // 6. Compilations & Romsets (separate subsection)
    if (!compilationIdx.empty()) {
        HubSectionEntry sec;
        sec.id = "compilations";
        sec.title = "app/retro/hub_compilations"_i18n;
        sec.description = "app/retro/hub_compilations_desc"_i18n;
        sec.iconId = "collections";
        sec.artResPath = consoleArt;
        sec.color = nvgRGB(234, 88, 12);
        sec.isMain = true;
        sec.mode = RetroCatalogMode::CompilationsOnly;
        sec.filterState.sort = catalog::SortOption::TITLE_ASC;
        sec.gameIndices = std::move(compilationIdx);
        sec.previewGames = pickTopSectionPreview(games, sec.gameIndices, false);
        sections_.push_back(std::move(sec));
    }

    // 7. Genre collections (sorted descending by count)
    struct GenreGroup {
        std::string id;
        std::vector<size_t> indices;
    };
    std::vector<GenreGroup> genreGroups;
    genreGroups.reserve(byGenre.size());
    for (auto& kv : byGenre) {
        if (!kv.second.empty()) {
            genreGroups.push_back({kv.first, std::move(kv.second)});
        }
    }
    std::sort(genreGroups.begin(), genreGroups.end(), [](const GenreGroup& a, const GenreGroup& b) {
        if (a.indices.size() != b.indices.size()) return a.indices.size() > b.indices.size();
        return a.id < b.id;
    });

    for (auto& gg : genreGroups) {
        GenreVisualMeta vis = visualForCanonicalGenre(gg.id);
        HubSectionEntry sec;
        sec.id = "genre:" + gg.id;
        sec.title = catalog::getLocalizedGenreName(gg.id);
        sec.description = consoleInfo_.name + " · " + sec.title;
        sec.iconId = vis.iconId;
        sec.artResPath = vis.artRes;
        sec.color = vis.color;
        sec.isMain = false;
        sec.mode = RetroCatalogMode::StandaloneOnly;
        sec.filterState.genre = gg.id;
        sec.filterState.genres = {gg.id};
        sec.filterState.sort = catalog::SortOption::TITLE_ASC;
        sec.gameIndices = std::move(gg.indices);
        sec.previewGames = pickTopSectionPreview(games, sec.gameIndices, false);
        sections_.push_back(std::move(sec));
    }

    bool selectedExists = false;
    for (const auto& s : sections_) {
        if (s.id == selectedId_) {
            selectedExists = true;
            break;
        }
    }
    if (!selectedExists && !sections_.empty()) {
        selectedId_ = sections_.front().id;
    }
}

void RetroConsoleHubView::buildSidebar() {
    if (!sidebarPanel_ || !sidebarPanel_->list()) return;
    brls::Box* list = sidebarPanel_->list();

    const bool hadFocus = hubIsDescendantOf(brls::Application::getCurrentFocus(), sidebarPanel_);
    if (hadFocus) brls::Application::giveFocus(nullptr);

    list->clearViews();
    sidebarRows_.clear();
    sidebarOrder_.clear();

    bool addedGenresHeader = false;
    list->addView(makeSidebarSectionHeader("app/retro/hub_main_section"_i18n));

    for (const auto& sec : sections_) {
        if (!sec.isMain && !addedGenresHeader) {
            addedGenresHeader = true;
            list->addView(makeSidebarDivider());
            list->addView(makeSidebarSectionHeader("app/retro/hub_genres_section"_i18n));
        }

        const std::string sid = sec.id;
        const bool preserveOwnColors = (sid == "all_games");
        auto* row = new HubSidebarRow(
            sec.iconId,
            sec.title,
            std::to_string(sec.gameIndices.size()),
            sec.color,
            sec.isMain,
            [this, sid]() { selectSection(sid, false); },
            [this, sid]() {
                for (const auto& s : sections_) {
                    if (s.id == sid) {
                        openSectionCatalog(s);
                        break;
                    }
                }
            },
            [this, sid]() {
                selectSection(sid, true);
                if (auto it = sidebarRows_.find(sid); it != sidebarRows_.end() && it->second) {
                    brls::Application::giveFocus(it->second);
                }
            },
            preserveOwnColors
        );
        row->setSelected(selectedId_ == sid);
        row->setRightNavigationHandler([this]() -> brls::View* {
            flushPreviewCards(false);
            if (!previewCards_.empty()) return previewCards_[0];
            return banner_ ? banner_->button() : nullptr;
        });
        sidebarRows_[sid] = row;
        sidebarOrder_.push_back(row);
        list->addView(row);
    }

    for (size_t i = 0; i < sidebarOrder_.size(); ++i) {
        HubSidebarRow* row = sidebarOrder_[i];
        if (!row) continue;
        row->setCustomNavigationRoute(brls::FocusDirection::UP,
            (i > 0) ? static_cast<brls::View*>(sidebarOrder_[i - 1]) : nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::DOWN,
            (i + 1 < sidebarOrder_.size()) ? static_cast<brls::View*>(sidebarOrder_[i + 1]) : nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::LEFT, nullptr);
    }
    updateRightNavigationRoutes();
    if (hadFocus) returnFocusToSidebar();
}

void RetroConsoleHubView::selectSection(const std::string& id, bool immediate) {
    const bool changed = (selectedId_ != id);
    if (!changed && !immediate && !previewCardsPending_) return;

    if (changed) {
        if (auto itOld = sidebarRows_.find(selectedId_); itOld != sidebarRows_.end() && itOld->second) {
            itOld->second->setSelected(false);
        }
        selectedId_ = id;
        if (auto itNew = sidebarRows_.find(selectedId_); itNew != sidebarRows_.end() && itNew->second) {
            itNew->second->setSelected(true);
        }
    }

    updateBanner(changed);

    if (debounceDelayId_ != 0) {
        brls::cancelDelay(debounceDelayId_);
        debounceDelayId_ = 0;
    }

    if (immediate) {
        previewCardsPending_ = false;
        ++previewDebounceGen_;
        rebuildPreviewCards(false);
        return;
    }

    previewCardsPending_ = true;
    const uint64_t gen = ++previewDebounceGen_;
    auto flag = alive_;
    debounceDelayId_ = brls::delay(kDebounceMs, [this, flag, gen, id]() {
        if (!flag->load()) return;
        debounceDelayId_ = 0;
        if (gen != previewDebounceGen_ || selectedId_ != id) return;
        previewCardsPending_ = false;
        rebuildPreviewCards(true);
    });
}

void RetroConsoleHubView::flushPreviewCards(bool animateFade) {
    if (!previewCardsPending_) return;
    if (debounceDelayId_ != 0) {
        brls::cancelDelay(debounceDelayId_);
        debounceDelayId_ = 0;
    }
    previewCardsPending_ = false;
    ++previewDebounceGen_;
    rebuildPreviewCards(animateFade);
}

void RetroConsoleHubView::updateBanner(bool animateCrossfade) {
    if (!banner_) return;
    const HubSectionEntry* active = nullptr;
    for (const auto& s : sections_) {
        if (s.id == selectedId_) {
            active = &s;
            break;
        }
    }
    if (!active) return;

    const HubSectionEntry secCopy = *active;
    HubHeroBanner::Content content;
    content.iconId = secCopy.iconId;
    content.artResPath = secCopy.artResPath;
    content.title = secCopy.title;
    content.desc = secCopy.description;
    content.baseColor = secCopy.color;

    content.chips.push_back({
        util::pluralize(secCopy.mode == RetroCatalogMode::CompilationsOnly ? "app/plural/torrents" : "app/plural/games",
                        static_cast<long long>(secCopy.gameIndices.size())),
        ChipTone::OnBanner
    });
    if (!consoleInfo_.release_year.empty()) {
        content.chips.push_back({consoleInfo_.release_year, ChipTone::OnBanner});
    }
    std::string runner = catalog::RetroCatalogManager::instance().getRunnerLabel(consoleInfo_.id);
    if (!runner.empty()) {
        content.chips.push_back({runner, ChipTone::OnBanner});
    }
    auto& mgr = catalog::RetroCatalogManager::instance();
    if (mgr.isConsoleCatalogCached(consoleInfo_.id) && !mgr.isConsoleCatalogV2(consoleInfo_.id)) {
        content.chips.push_back({"app/retro/badge_v2_available"_i18n, ChipTone::OnBannerGold});
    }

    content.ctaText = "app/collections/open_all"_i18n + "  \u2192";
    content.onCta = [this, secCopy]() { openSectionCatalog(secCopy); };
    content.onBack = [this]() { returnFocusToSidebar(); };

    banner_->setContent(content, animateCrossfade);
    updateRightNavigationRoutes();
}

void RetroConsoleHubView::rebuildPreviewCards(bool animateFade) {
    if (!previewContentHost_) return;

    if (previewImageToken_) *previewImageToken_ = false;
    previewImageToken_ = std::make_shared<bool>(true);

    brls::View* curFocus = brls::Application::getCurrentFocus();
    const bool focusWasInCards = hubIsDescendantOf(curFocus, previewContentHost_);
    int focusedCardIdx = -1;
    if (focusWasInCards) {
        for (size_t i = 0; i < previewCards_.size(); ++i) {
            if (curFocus == previewCards_[i]) {
                focusedCardIdx = static_cast<int>(i);
                break;
            }
        }
        returnFocusToSidebar();
    }

    previewCards_.clear();
    previewContentHost_->clearViews();

    const HubSectionEntry* active = nullptr;
    for (const auto& s : sections_) {
        if (s.id == selectedId_) {
            active = &s;
            break;
        }
    }
    if (!active) {
        updateRightNavigationRoutes();
        return;
    }

    previewContentHost_->addView(makeHubSectionHeading("app/collections/preview_heading"_i18n, hubReadableAccent(active->color)));

    if (active->previewGames.empty()) {
        auto* empty = new EmptyState();
        empty->setPaddingBottom(8.0f);
        if (active->id == "favorites") {
            empty->setContent(DashboardIcon::Kind::Star,
                              "app/empty/favorites_title"_i18n,
                              "app/empty/favorites_sub"_i18n);
        } else {
            empty->setContent(DashboardIcon::Kind::GameCards,
                              "app/empty/collection_title"_i18n,
                              "app/empty/collection_sub"_i18n);
        }
        empty->setFocusable(false);
        previewContentHost_->addView(empty);
    } else {
        auto* row = new brls::Box();
        row->setAxis(brls::Axis::ROW);
        row->setJustifyContent(brls::JustifyContent::FLEX_START);
        row->setAlignItems(brls::AlignItems::FLEX_START);
        row->setWidthPercentage(100.0f);
        row->setHeight(308.0f);

        const auto& games = active->previewGames;
        for (size_t i = 0; i < games.size(); ++i) {
            const bool onSd = catalog::InstalledRetroGames::instance().isAnyVariantInstalled(games[i]);
            auto* card = new HubGamePreviewCard(
                games[i],
                static_cast<int>(i),
                previewImageToken_,
                true,
                consoleInfo_.id,
                onSd,
                nullptr,
                [this]() { returnFocusToSidebar(); }
            );
            if (i + 1 < kPreviewMaxGames) card->setMarginRight(14.0f);
            previewCards_.push_back(card);
            row->addView(card);
        }
        previewContentHost_->addView(row);
    }

    updateRightNavigationRoutes();

    if (focusWasInCards) {
        if (!previewCards_.empty()) {
            int idx = (focusedCardIdx >= 0)
                ? std::min(focusedCardIdx, static_cast<int>(previewCards_.size()) - 1)
                : 0;
            brls::Application::giveFocus(previewCards_[static_cast<size_t>(idx)]);
        } else if (banner_ && banner_->button()) {
            brls::Application::giveFocus(banner_->button());
        }
    }

    if (animateFade && previewContentHost_) {
        previewContentHost_->alpha.stop();
        previewContentHost_->alpha.reset(0.0f);
        previewContentHost_->alpha.addStep(1.0f, 90, brls::EasingFunction::quadraticOut);
        previewContentHost_->alpha.start();
    }
}

void RetroConsoleHubView::updateRightNavigationRoutes() {
    brls::View* activeRow = nullptr;
    if (auto it = sidebarRows_.find(selectedId_); it != sidebarRows_.end() && it->second) {
        activeRow = it->second;
    } else if (!sidebarOrder_.empty()) {
        activeRow = sidebarOrder_.front();
    }
    brls::View* primaryActionBtn = banner_ ? banner_->button() : nullptr;

    if (primaryActionBtn) {
        primaryActionBtn->setCustomNavigationRoute(brls::FocusDirection::LEFT, activeRow);
        primaryActionBtn->setCustomNavigationRoute(brls::FocusDirection::DOWN,
            !previewCards_.empty() ? static_cast<brls::View*>(previewCards_[0]) : nullptr);
        primaryActionBtn->setCustomNavigationRoute(brls::FocusDirection::UP, nullptr);
        primaryActionBtn->setCustomNavigationRoute(brls::FocusDirection::RIGHT, nullptr);
    }

    for (size_t i = 0; i < previewCards_.size(); ++i) {
        brls::View* card = previewCards_[i];
        if (!card || !card->isFocusable()) continue;
        card->setCustomNavigationRoute(brls::FocusDirection::UP, primaryActionBtn);
        card->setCustomNavigationRoute(brls::FocusDirection::DOWN, nullptr);
        card->setCustomNavigationRoute(brls::FocusDirection::LEFT,
            (i > 0) ? static_cast<brls::View*>(previewCards_[i - 1]) : activeRow);
        card->setCustomNavigationRoute(brls::FocusDirection::RIGHT,
            (i + 1 < previewCards_.size()) ? static_cast<brls::View*>(previewCards_[i + 1]) : nullptr);
    }
}

void RetroConsoleHubView::returnFocusToSidebar() {
    if (auto it = sidebarRows_.find(selectedId_); it != sidebarRows_.end() && it->second) {
        brls::Application::giveFocus(it->second);
    } else if (!sidebarOrder_.empty() && sidebarOrder_.front()) {
        brls::Application::giveFocus(sidebarOrder_.front());
    }
}

void RetroConsoleHubView::updateHeaderStats() {
    if (!statsHint) return;
    if (!loadedGames_) {
        statsHint->setText("app/retro/loading_db"_i18n);
        return;
    }
    size_t standaloneCount = 0;
    size_t compCount = 0;
    for (const auto& g : *loadedGames_) {
        if (isRomsetGame(g)) ++compCount;
        else ++standaloneCount;
    }
    std::string countStr = "app/retro/games_prefix"_i18n + std::to_string(standaloneCount);
    if (compCount > 0) {
        countStr += "app/retro/romsets_prefix"_i18n + std::to_string(compCount) + ")";
    }
    auto& mgr = catalog::RetroCatalogManager::instance();
    const std::string refreshHint = (mgr.isConsoleCatalogCached(consoleInfo_.id) && !mgr.isConsoleCatalogV2(consoleInfo_.id))
        ? "app/retro/hint_update_v2"_i18n
        : "app/header_hint/refresh"_i18n;
    statsHint->setText(ui::style::headerMeta(countStr, {
        ui::style::buttonHint(brls::ControllerButton::BUTTON_BACK, refreshHint)
    }));
}

void RetroConsoleHubView::updateEmulatorBadge() {
    if (!emuBadge || !emuBadgeText) return;

    if (consoleInfo_.route == catalog::RetroRoute::Tico) {
        bool ticoInstalled = catalog::RetroEmulatorManager::instance().isInstalled("tico");
        emuBadge->setVisibility(brls::Visibility::VISIBLE);
        bool isLight = ThemeManager::instance().isCurrentThemeLight();
        std::string coreName = consoleInfo_.tico_recommended_core.empty() ? "Core" : consoleInfo_.tico_recommended_core;
        if (ticoInstalled) {
            emuBadge->setBackgroundColor(isLight ? nvgRGBA(124, 77, 255, 35) : nvgRGBA(124, 77, 255, 45));
            emuBadgeText->setTextColor(isLight ? nvgRGB(100, 50, 220) : nvgRGB(180, 150, 255));
            emuBadgeText->setText("Tico • " + coreName + "app/retro/emu_ready_badge"_i18n);
        } else {
            emuBadge->setBackgroundColor(isLight ? nvgRGBA(234, 88, 12, 35) : nvgRGBA(255, 152, 0, 40));
            emuBadgeText->setTextColor(isLight ? nvgRGB(194, 65, 12) : nvgRGB(255, 183, 77));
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
        emuBadge->setBackgroundColor(isLight ? nvgRGBA(38, 166, 91, 35) : nvgRGBA(38, 166, 91, 45));
        emuBadgeText->setTextColor(isLight ? nvgRGB(22, 128, 61) : nvgRGB(46, 204, 113));
        emuBadgeText->setText("app/retro/emu_prefix"_i18n + emuPkg->name + "app/retro/emu_ready_badge"_i18n);
    } else {
        emuBadge->setBackgroundColor(isLight ? nvgRGBA(234, 88, 12, 35) : nvgRGBA(255, 152, 0, 40));
        emuBadgeText->setTextColor(isLight ? nvgRGB(194, 65, 12) : nvgRGB(255, 183, 77));
        emuBadgeText->setText("app/retro/emu_prefix"_i18n + emuPkg->name + "app/retro/emu_not_installed_badge"_i18n);
    }
}

void RetroConsoleHubView::triggerEmulatorAction() {
    auto flag = alive_;
    if (consoleInfo_.route == catalog::RetroRoute::Tico) {
        catalog::EmulatorPackage ticoPkg;
        if (catalog::RetroEmulatorManager::instance().getPackageCopy("tico", ticoPkg)) {
            if (catalog::RetroEmulatorManager::instance().isInstalled("tico")) {
                brls::Application::pushActivity(new RetroEmulatorsView());
            } else {
                showEmulatorInstallDialog(ticoPkg, [this, flag](bool ok) {
                    if (ok && flag && flag->load()) {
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

    if (catalog::RetroEmulatorManager::instance().isInstalled(emuPkg.id)) {
        brls::Application::pushActivity(new RetroEmulatorsView());
    } else {
        showEmulatorInstallDialog(emuPkg, [this, flag, emuPkg](bool ok) {
            if (!ok || !flag || !flag->load()) return;
            brls::Application::notify("app/retro/emu_ready_notify"_i18n);
            updateEmulatorBadge();
            handlePostEmulatorInstallFlow(emuPkg, [this, flag]() {
                if (flag && flag->load()) updateEmulatorBadge();
            });
        });
    }
}

void RetroConsoleHubView::openQuickSearch() {
    auto flag = alive_;
    ui::openTextInput([this, flag](std::string query) {
        if (!flag->load()) return;
        std::string trimmed = query;
        while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
        if (trimmed.empty()) return;

        catalog::FilterSortState st;
        st.searchQuery = trimmed;
        brls::Application::pushActivity(
            new RetroCatalogView(consoleInfo_, loadedGames_, RetroCatalogMode::All, st, trimmed));
    }, "app/actions/search"_i18n, "app/retro/search_by_title"_i18n, 64, "");
}

void RetroConsoleHubView::openSectionCatalog(const HubSectionEntry& sec) {
    std::string badgeLabel = (sec.id == "all_games") ? "" : sec.title;
    brls::Application::pushActivity(
        new RetroCatalogView(consoleInfo_, loadedGames_, sec.mode, sec.filterState, badgeLabel));
}

} // namespace ui
