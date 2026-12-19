#include "PcCategoriesView.hpp"

#include "BannerArtCache.hpp"
#include "EmulatorInstallDialog.hpp"
#include "EmptyState.hpp"
#include "HubComponents.hpp"
#include "HubGamePreviewCard.hpp"
#include "PcCatalogView.hpp"
#include "SectionTabBar.hpp"
#include "ThemeManager.hpp"
#include "VirtualKeyboard.hpp"
#include "homebrew/HomebrewGlue.hpp"
#include "style/HeaderHints.hpp"
#include "style/UiTokens.hpp"
#include "../catalog/game_stats_manager.h"
#include "../catalog/retro_emulator_manager.h"
#include "../config/config.h"
#include "../utils/i18n_plural.h"
#include "../utils/log.h"
#include "../utils/string_utils.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

using namespace brls::literals;

namespace ui {

namespace {

constexpr int kDebounceMs = 70;
constexpr size_t kPreviewMaxGames = 5;

std::string s_lastPcId = "all_catalog";

bool isAutorunEntry(const std::string& id) {
    return id == "__autorun__";
}

std::string autorunStatusLabel(catalog::EmulatorInstallStatus st) {
    switch (st) {
        case catalog::EmulatorInstallStatus::INSTALLED:
            return "app/pc/autorun_status_installed"_i18n;
        case catalog::EmulatorInstallStatus::UPDATE_AVAILABLE:
            return "app/pc/autorun_status_update"_i18n;
        case catalog::EmulatorInstallStatus::NOT_INSTALLED:
        default:
            return "app/pc/autorun_status_install"_i18n;
    }
}

std::string autorunCtaLabel(catalog::EmulatorInstallStatus st) {
    switch (st) {
        case catalog::EmulatorInstallStatus::INSTALLED:
            return "app/pc/autorun_btn_manage"_i18n;
        case catalog::EmulatorInstallStatus::UPDATE_AVAILABLE:
            return "app/pc/autorun_btn_update"_i18n;
        case catalog::EmulatorInstallStatus::NOT_INSTALLED:
        default:
            return "app/pc/autorun_btn_install"_i18n;
    }
}

std::string pcBannerArtPathFor(const PcEntryMeta& meta) {
    static const std::unordered_set<std::string> kKnownPcArts = {
        "all_catalog", "new_release",
        "action-fps", "action-tps", "adventure", "hidden-object",
        "rpg", "strategy-rts", "strategy-tbs", "simulators",
        "racing", "arcade", "puzzle", "horror",
        "collections", "sports", "online"
    };

    std::string key = meta.iconId;
    if (key.rfind("retro-", 0) == 0) {
        key = key.substr(6);
    }
    if (key == "action") key = "action-tps";
    else if (key == "strategy") key = "strategy-rts";
    else if (key == "early-access") key = "new_release";

    if (kKnownPcArts.count(key) > 0) {
        return "img/pc/" + key + ".jpg";
    }
    return "";
}

bool isRetroSubforum(const catalog::PcSubforum& sf) {
    return sf.is_retro || sf.parent == "Старые игры";
}

NVGcolor getSubforumColor(const catalog::PcSubforum& sf) {
    if (isRetroSubforum(sf)) return nvgRGB(212, 110, 48);
    if (sf.slug == "racing") return nvgRGB(230, 74, 25);
    if (sf.slug == "arcade") return nvgRGB(156, 39, 176);
    if (sf.slug == "puzzle") return nvgRGB(0, 150, 136);
    if (sf.slug == "adventure" || sf.slug == "hidden-object") return nvgRGB(30, 136, 229);
    if (sf.slug == "rpg") return nvgRGB(142, 36, 170);
    if (sf.slug == "simulators") return nvgRGB(67, 160, 71);
    if (sf.slug == "horror") return nvgRGB(198, 40, 40);
    if (sf.parent == "Стратегии" || sf.slug.find("strategy") != std::string::npos) return nvgRGB(0, 137, 123);
    if (sf.parent == "Экшены" || sf.slug.find("action") != std::string::npos) return nvgRGB(216, 27, 96);
    if (sf.slug == "collections") return nvgRGB(245, 124, 0);
    return ThemeManager::instance().getAccentColor();
}

// Turns "Старые игры (Аркады)" or "Аркады (Старые Игры)" into clean "Аркады".
std::string cleanRetroPcName(const std::string& raw) {
    std::string s = raw;
    static constexpr const char kPrefix[] = "Старые игры (";
    static constexpr size_t kPrefixLen = sizeof(kPrefix) - 1;
    if (s.rfind(kPrefix, 0) == 0 && s.size() > kPrefixLen + 1 && s.back() == ')') {
        s = s.substr(kPrefixLen, s.size() - kPrefixLen - 1);
    } else {
        size_t pos = s.find(" (Старые Игры)");
        if (pos != std::string::npos) s = s.substr(0, pos);
    }
    return s;
}

std::string humanizeSubforumSlug(std::string slug) {
    if (slug.rfind("retro-", 0) == 0) {
        slug = slug.substr(6);
    }
    bool newWord = true;
    for (char& ch : slug) {
        if (ch == '-' || ch == '_') {
            ch = ' ';
            newWord = true;
        } else {
            unsigned char uch = static_cast<unsigned char>(ch);
            if (newWord) {
                ch = static_cast<char>(std::toupper(uch));
                newWord = false;
            }
        }
    }
    return slug;
}

std::string getSubforumName(const catalog::PcSubforum& sf) {
    static const std::unordered_map<std::string, std::string> categoryKeys = {
        {"962", "app/genres/racing"},
        {"2118", "app/pc/category_collections"},
        {"127", "app/genres/arcade"},
        {"959", "app/pc/category_early_access"},
        {"2204", "app/genres/puzzle"},
        {"635", "app/pc/new_games"},
        {"2115", "app/pc/category_online"},
        {"53", "app/pc/category_quests"},
        {"52", "app/genres/rpg"},
        {"54", "app/genres/simulation"},
        {"2187", "app/genres/sports"},
        {"50", "app/genres/horror"},
        {"1008", "app/genres/hidden_objects"},
        {"2226", "app/pc/category_strategy_tbs"},
        {"51", "app/pc/category_strategy_rts"},
        {"647", "app/pc/category_action_fps"},
        {"646", "app/pc/category_action_tps"},
        {"2227", "app/genres/racing"},
        {"2385", "app/genres/puzzle"},
        {"1007", "app/genres/arcade"},
        {"2225", "app/pc/category_quests"},
        {"2410", "app/genres/rpg"},
        {"2206", "app/genres/simulation"},
        {"2205", "app/pc/category_strategies"},
        {"1310", "app/genres/action"},
        {"649", "app/pc/category_erotic"}
    };

    auto it = categoryKeys.find(sf.id);
    if (it != categoryKeys.end()) {
        std::string name = brls::getStr(it->second);
        if (name != it->second && !name.empty()) {
            return name;
        }
    }

    if (brls::Application::getLocale().rfind("ru", 0) == 0 && !sf.name.empty()) {
        return isRetroSubforum(sf) ? cleanRetroPcName(sf.name) : sf.name;
    }
    if (!sf.slug.empty()) {
        return humanizeSubforumSlug(sf.slug);
    }
    return sf.id;
}

std::string getSubforumParent(const catalog::PcSubforum& sf) {
    if (sf.parent.empty() || isRetroSubforum(sf)) return "";

    static const std::unordered_map<std::string, std::string> parentKeys = {
        {"2226", "app/pc/category_strategies"},
        {"51", "app/pc/category_strategies"},
        {"647", "app/genres/action"},
        {"646", "app/genres/action"},
        {"1008", "app/pc/category_quests"}
    };
    auto it = parentKeys.find(sf.id);
    if (it != parentKeys.end()) {
        std::string parent = brls::getStr(it->second);
        if (parent != it->second && !parent.empty()) {
            return parent;
        }
    }

    if (sf.parent == "Стратегии") return "app/pc/category_strategies"_i18n;
    if (sf.parent == "Экшены") return "app/genres/action"_i18n;
    if (sf.parent == "Приключения и квесты") return "app/pc/category_quests"_i18n;

    if (brls::Application::getLocale().rfind("ru", 0) == 0) {
        return sf.parent;
    }
    return "";
}

std::string pcPreviewKey(const std::string& rawTitle) {
    std::string clean = cleanTitle(rawTitle);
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

std::vector<Game> pickTopPcPreview(const std::vector<const Game*>& games, bool preserveNewest) {
    auto& statsMgr = catalog::GameStatsManager::instance();
    statsMgr.ensureLoaded();

    struct Cand {
        const Game* g = nullptr;
        bool hasCover = false;
        bool hasStats = false;
        int64_t downloads = 0;
        int32_t seeds = 0;
        size_t origIdx = 0;
    };

    std::vector<Cand> cands;
    cands.reserve(games.size());
    for (size_t i = 0; i < games.size(); ++i) {
        const Game* g = games[i];
        if (!g || g->title.empty()) continue;
        Cand c;
        c.g = g;
        c.hasCover = !g->cover.empty();
        c.origIdx = i;
        if (auto st = statsMgr.getPcStats(g->topic_id)) {
            c.hasStats = (st->downloads > 0 || st->seeds > 0);
            c.downloads = st->downloads;
            c.seeds = st->seeds;
        }
        cands.push_back(c);
    }

    auto cmp = [preserveNewest](const Cand& a, const Cand& b) {
        if (a.hasCover != b.hasCover) return a.hasCover > b.hasCover;
        if (preserveNewest) {
            // New releases: prefer newest year / original order first
            return a.origIdx < b.origIdx;
        }
        if (a.hasStats != b.hasStats) return a.hasStats > b.hasStats;
        if (a.downloads != b.downloads) return a.downloads > b.downloads;
        if (a.seeds != b.seeds) return a.seeds > b.seeds;
        return a.origIdx < b.origIdx;
    };

    const size_t cap = std::min<size_t>(cands.size(), 48);
    if (cands.size() > cap) {
        std::partial_sort(cands.begin(), cands.begin() + cap, cands.end(), cmp);
        cands.resize(cap);
    } else {
        std::sort(cands.begin(), cands.end(), cmp);
    }

    std::vector<Game> out;
    out.reserve(kPreviewMaxGames);
    std::unordered_set<std::string> seenTitles;
    std::unordered_set<std::string> seenCovers;
    for (const auto& c : cands) {
        if (!c.g) continue;
        std::string k = pcPreviewKey(c.g->title);
        if (!k.empty() && seenTitles.count(k)) continue;
        if (!c.g->cover.empty() && seenCovers.count(c.g->cover)) continue;
        if (!k.empty()) seenTitles.insert(std::move(k));
        if (!c.g->cover.empty()) seenCovers.insert(c.g->cover);
        out.push_back(*c.g);
        if (out.size() >= kPreviewMaxGames) break;
    }
    return out;
}

} // namespace

PcPane::PcPane(HubHostCallbacks callbacks)
    : HubTabPane(std::move(callbacks)),
      selectedId_(s_lastPcId),
      previewImageToken_(std::make_shared<bool>(true)),
      alive_(std::make_shared<std::atomic<bool>>(true)) {
    sidebarPanel_ = new HubSidebarPanel(348.0f);
    sidebarPanel_->setMarginRight(20.0f);
    this->addView(sidebarPanel_);

    rightPanel_ = new brls::Box();
    rightPanel_->setAxis(brls::Axis::COLUMN);
    rightPanel_->setHeightPercentage(100.0f);
    rightPanel_->setGrow(1.0f);
    rightPanel_->setShrink(1.0f);
    this->addView(rightPanel_);

    banner_ = new HubHeroBanner();
    rightPanel_->addView(banner_);

    previewContentHost_ = new brls::Box();
    previewContentHost_->setAxis(brls::Axis::COLUMN);
    previewContentHost_->setWidthPercentage(100.0f);
    previewContentHost_->setGrow(1.0f);
    previewContentHost_->setShrink(1.0f);
    rightPanel_->addView(previewContentHost_);

    // Fast disk/memory load of subforums metadata
    catalog::PcCatalogManager::instance().loadSubforums(false);
    buildEntries();
    if (!findEntry(selectedId_)) {
        selectedId_ = "all_catalog";
    }
    buildSidebar();
    updateBanner(false);
    rebuildPreviewCards(false);
    startBackgroundCatalogLoad();
}

PcPane::~PcPane() {
    alive_->store(false);
    if (debounceDelayId_ != 0) {
        brls::cancelDelay(debounceDelayId_);
        debounceDelayId_ = 0;
    }
    if (previewImageToken_) *previewImageToken_ = false;
}

void PcPane::startBackgroundCatalogLoad() {
    auto& pcMgr = catalog::PcCatalogManager::instance();
    if (pcMgr.isLoaded()) {
        loadPreviewAsync(selectedId_);
        return;
    }
    if (!pcMgr.hasLocalCache() || catalogLoadingBg_) return;

    catalogLoadingBg_ = true;
    auto flag = alive_;
    brls::async([this, flag]() {
        bool ok = catalog::PcCatalogManager::instance().loadCatalog(false);
        brls::sync([this, flag, ok]() {
            if (!flag->load()) return;
            catalogLoadingBg_ = false;
            if (ok) {
                if (isPaneVisibleOnTopActivity()) {
                    pendingSidebarRefresh_ = false;
                    pendingPreviewRefresh_ = false;
                    buildEntries();
                    buildSidebar();
                    updateBanner(false);
                    rebuildPreviewCards(true);
                    notifyMetaChanged();
                } else {
                    pendingSidebarRefresh_ = true;
                    pendingPreviewRefresh_ = true;
                }
            }
        });
    });
}

void PcPane::onActivated() {
    config::ConfigManager::instance().setHomebrewSection("pc");
    if (!prewarmed_) {
        prewarmed_ = true;
        std::vector<std::string> paths;
        std::unordered_set<std::string> seen;
        auto pushArt = [&](const PcEntryMeta& e) {
            std::string p = pcBannerArtPathFor(e);
            if (!p.empty() && seen.insert(p).second) paths.push_back(std::move(p));
        };
        if (const PcEntryMeta* sel = findEntry(selectedId_)) pushArt(*sel);
        for (const auto& e : entries_) pushArt(e);
        BannerArtCache::instance().prewarm(paths);
    }
    startBackgroundCatalogLoad();

    if (pendingSidebarRefresh_) {
        pendingSidebarRefresh_ = false;
        pendingPreviewRefresh_ = false;
        buildEntries();
        buildSidebar();
        updateBanner(false);
        rebuildPreviewCards(false);
    } else if (pendingPreviewRefresh_) {
        pendingPreviewRefresh_ = false;
        updateBanner(false);
        rebuildPreviewCards(true);
    }

    if (catalog::PcCatalogManager::instance().isLoaded() &&
        catalog::PcCatalogManager::instance().shouldAutoUpdate()) {
        auto flag = alive_;
        catalog::PcCatalogManager::instance().updateCatalogInBackground([this, flag](bool ok) {
            if (!flag->load() || !ok) return;
            previewCache_.clear();
            if (isPaneVisibleOnTopActivity()) {
                pendingSidebarRefresh_ = false;
                pendingPreviewRefresh_ = false;
                buildEntries();
                buildSidebar();
                updateBanner(false);
                rebuildPreviewCards(false);
                notifyMetaChanged();
            } else {
                pendingSidebarRefresh_ = true;
                pendingPreviewRefresh_ = true;
            }
        });
    }
    notifyMetaChanged();
}

void PcPane::onResumePane() {
    refreshAutorunUi();
    if (pendingSidebarRefresh_) {
        pendingSidebarRefresh_ = false;
        pendingPreviewRefresh_ = false;
        buildEntries();
        buildSidebar();
        updateBanner(false);
        rebuildPreviewCards(false);
    } else if (pendingPreviewRefresh_) {
        pendingPreviewRefresh_ = false;
        updateBanner(false);
        rebuildPreviewCards(true);
    }
    if (catalog::PcCatalogManager::instance().isLoaded() && !isAutorunEntry(selectedId_)) {
        loadPreviewAsync(selectedId_);
    }
    notifyMetaChanged();
}

void PcPane::onThemeChanged() {
    if (sidebarPanel_) sidebarPanel_->applyTheme();
    buildEntries();
    buildSidebar();
    updateBanner(false);
    rebuildPreviewCards(false);
}

std::string PcPane::headerStats() const {
    auto& mgr = catalog::PcCatalogManager::instance();
    size_t count = mgr.getGamesCount();
    if (count == 0) count = mgr.getTotalKnownGamesCount();

    std::string stats = count > 0
        ? util::pluralize("app/plural/games", static_cast<long long>(count))
        : "app/pc/title"_i18n;
    return style::headerMeta(stats, {
        style::buttonHint(brls::ControllerButton::BUTTON_BACK, "app/header_hint/refresh"_i18n)
    });
}

std::string PcPane::searchHintLabel() const { return "app/actions/search"_i18n; }
std::string PcPane::secondaryHintLabel() const { return "app/pc/new_games"_i18n; }
std::string PcPane::refreshHintLabel() const { return "app/pc/update_catalog_btn"_i18n; }

void PcPane::handleSearch() {
    auto flag = alive_;
    ui::openTextInput([flag](std::string query) {
        if (!flag->load()) return;
        std::string trimmed = query;
        while (!trimmed.empty() && trimmed.front() == ' ') trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
        if (trimmed.empty()) return;

        catalog::FilterSortState st;
        st.searchQuery = trimmed;
        brls::Application::pushActivity(new PcCatalogView("", "app/pc/all_catalog"_i18n, st, trimmed));
    }, "app/actions/search"_i18n, "app/catalog/search_hint"_i18n, 64, "");
}

void PcPane::handleSecondary() {
    brls::Application::pushActivity(new PcCatalogView("635", "app/pc/new_games"_i18n));
}

void PcPane::handleRefresh() {
    showUpdateDialog();
}

brls::View* PcPane::defaultFocusView() {
    auto it = sidebarRows_.find(selectedId_);
    if (it != sidebarRows_.end() && it->second) return it->second;
    return sidebarOrder_.empty() ? nullptr : sidebarOrder_[0];
}

void PcPane::returnFocusToSidebar() {
    if (brls::View* v = defaultFocusView()) {
        brls::Application::giveFocus(v);
    }
}

const PcEntryMeta* PcPane::findEntry(const std::string& id) const {
    for (const auto& e : entries_) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

void PcPane::buildEntries() {
    entries_.clear();
    auto& mgr = catalog::PcCatalogManager::instance();
    const auto& subforums = mgr.getSubforums();
    const bool loaded = mgr.isLoaded();

    size_t totalGames = mgr.getGamesCount();
    if (totalGames == 0) totalGames = mgr.getTotalKnownGamesCount();

    size_t newGames = loaded ? mgr.getGamesCountForSubforum("635") : 0;
    if (newGames == 0) {
        if (const auto* sf635 = mgr.findSubforum("635")) newGames = static_cast<size_t>(sf635->games_count);
    }

    entries_.push_back({
        "all_catalog",
        "all_catalog",
        "app/pc/all_catalog"_i18n,
        "app/pc/all_catalog"_i18n,
        "app/pc/all_catalog_desc"_i18n,
        ThemeManager::instance().getAccentColor(),
        static_cast<int>(totalGames),
        true,
        false
    });

    entries_.push_back({
        "635",
        "new_release",
        "app/pc/new_games"_i18n,
        "app/pc/new_games"_i18n,
        "app/pc/new_games_desc"_i18n,
        nvgRGB(0, 185, 95),
        static_cast<int>(newGames),
        true,
        false
    });

    entries_.push_back({
        "__autorun__",
        "pc_autorun",
        "app/pc/autorun_title"_i18n,
        "app/pc/autorun_hero_title"_i18n,
        "app/pc/autorun_desc"_i18n,
        nvgRGB(14, 165, 233),
        0,
        true,
        false
    });

    std::vector<catalog::PcSubforum> modern;
    std::vector<catalog::PcSubforum> retro;

    for (const auto& sf : subforums) {
        int cnt = loaded ? static_cast<int>(mgr.getGamesCountForSubforum(sf.id)) : sf.games_count;
        if (cnt <= 0) continue;
        if (sf.id == "635") continue;
        if (isRetroSubforum(sf)) {
            retro.push_back(sf);
        } else {
            modern.push_back(sf);
        }
    }

    auto slugOrder = [](const std::string& slug) -> int {
        if (slug == "action-fps") return 1;
        if (slug == "action-tps") return 2;
        if (slug == "adventure") return 3;
        if (slug == "hidden-object") return 4;
        if (slug == "rpg") return 5;
        if (slug == "strategy-rts") return 6;
        if (slug == "strategy-tbs") return 7;
        if (slug == "simulators") return 8;
        if (slug == "racing") return 9;
        if (slug == "arcade") return 10;
        if (slug == "puzzle") return 11;
        if (slug == "horror") return 12;
        if (slug == "collections") return 13;
        return 50;
    };
    std::sort(modern.begin(), modern.end(), [&](const auto& a, const auto& b) {
        int oa = slugOrder(a.slug), ob = slugOrder(b.slug);
        if (oa != ob) return oa < ob;
        return getSubforumName(a) < getSubforumName(b);
    });

    for (const auto& sf : modern) {
        int cnt = loaded ? static_cast<int>(mgr.getGamesCountForSubforum(sf.id)) : sf.games_count;
        std::string title = getSubforumName(sf);
        std::string parentLabel = getSubforumParent(sf);
        std::string desc = !parentLabel.empty()
            ? (parentLabel + " · " + "app/pc/download_hint"_i18n)
            : "app/pc/download_hint"_i18n;
        entries_.push_back({
            sf.id,
            sf.slug,
            title,
            title,
            desc,
            getSubforumColor(sf),
            cnt,
            false,
            false
        });
    }

    for (const auto& sf : retro) {
        int cnt = loaded ? static_cast<int>(mgr.getGamesCountForSubforum(sf.id)) : sf.games_count;
        std::string cleanName = getSubforumName(sf);
        entries_.push_back({
            sf.id,
            sf.slug,
            cleanName,
            brls::getStr("app/pc/retro_prefix", cleanName),
            "app/pc/retro_hero_desc"_i18n,
            getSubforumColor(sf),
            cnt,
            false,
            true
        });
    }
}

void PcPane::buildSidebar() {
    if (!sidebarPanel_ || !sidebarPanel_->list()) return;
    brls::Box* list = sidebarPanel_->list();

    const bool hadFocus = hubIsDescendantOf(brls::Application::getCurrentFocus(), sidebarPanel_);
    if (hadFocus) brls::Application::giveFocus(nullptr);

    list->clearViews();
    sidebarRows_.clear();
    sidebarOrder_.clear();

    list->addView(makeSidebarSectionHeader("app/pc/sec_main"_i18n));

    bool addedGenres = false;
    bool addedRetro = false;

    for (const auto& e : entries_) {
        if (!e.isMain && !e.isRetro && !addedGenres) {
            addedGenres = true;
            list->addView(makeSidebarDivider());
            list->addView(makeSidebarSectionHeader("app/pc/sec_genres"_i18n));
        } else if (e.isRetro && !addedRetro) {
            addedRetro = true;
            list->addView(makeSidebarDivider());
            list->addView(makeSidebarSectionHeader("app/pc/sec_retro"_i18n));
        }

        const std::string eid = e.id;
        std::string countStr = e.knownCount > 0 ? std::to_string(e.knownCount) : "—";
        catalog::EmulatorInstallStatus autorunSt = catalog::EmulatorInstallStatus::NOT_INSTALLED;
        if (isAutorunEntry(eid)) {
            autorunSt = catalog::RetroEmulatorManager::instance().getInstallStatus("autorun");
            countStr = autorunStatusLabel(autorunSt);
        }
        auto* row = new HubSidebarRow(
            e.iconId,
            e.title,
            countStr,
            e.color,
            e.isMain,
            [this, eid]() { selectItem(eid, false); },
            [this, eid]() { openCatalogFor(eid); },
            [this, eid]() {
                selectItem(eid, true);
                if (auto it = sidebarRows_.find(eid); it != sidebarRows_.end() && it->second) {
                    brls::Application::giveFocus(it->second);
                }
            }
        );
        if (isAutorunEntry(eid)) {
            if (autorunSt == catalog::EmulatorInstallStatus::INSTALLED) {
                row->setStatusDot(true, style::stateOk());
            } else if (autorunSt == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE) {
                row->setStatusDot(true, style::stateWarn());
            }
        }
        row->setSelected(selectedId_ == eid);
        row->setRightNavigationHandler([this]() -> brls::View* {
            flushPreviewCards(false);
            if (!previewCards_.empty()) return previewCards_[0];
            return banner_ ? banner_->button() : nullptr;
        });
        sidebarRows_[eid] = row;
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

void PcPane::selectItem(const std::string& id, bool immediate) {
    const bool changed = (selectedId_ != id);
    if (!changed && !immediate && !previewCardsPending_) return;

    if (changed) {
        if (auto itOld = sidebarRows_.find(selectedId_); itOld != sidebarRows_.end() && itOld->second) {
            itOld->second->setSelected(false);
        }
        selectedId_ = id;
        s_lastPcId = id;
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

void PcPane::flushPreviewCards(bool animateFade) {
    if (!previewCardsPending_) return;
    if (debounceDelayId_ != 0) {
        brls::cancelDelay(debounceDelayId_);
        debounceDelayId_ = 0;
    }
    previewCardsPending_ = false;
    ++previewDebounceGen_;
    rebuildPreviewCards(animateFade);
}

void PcPane::loadPreviewAsync(const std::string& id) {
    if (isAutorunEntry(id) || previewLoading_.count(id)) return;
    if (!catalog::PcCatalogManager::instance().isLoaded()) return;

    previewLoading_.insert(id);
    auto flag = alive_;
    brls::async([this, flag, id]() {
        auto& mgr = catalog::PcCatalogManager::instance();
        PcPreviewData data;
        data.loaded = true;

        std::vector<const Game*> ptrs;
        if (id == "all_catalog") {
            const auto& all = mgr.getAllGames();
            ptrs.reserve(all.size());
            for (const auto& g : all) ptrs.push_back(&g);
        } else {
            ptrs = mgr.getGamesForSubforum(id);
        }
        data.totalCount = static_cast<int>(ptrs.size());
        data.topGames = pickTopPcPreview(ptrs, id == "635");

        brls::sync([this, flag, id, data = std::move(data)]() mutable {
            if (!flag->load()) return;
            previewLoading_.erase(id);
            previewCache_[id] = std::move(data);
            if (auto itRow = sidebarRows_.find(id); itRow != sidebarRows_.end() && itRow->second) {
                int cnt = previewCache_[id].totalCount;
                if (cnt >= 0) itRow->second->setCountText(std::to_string(cnt));
            }
            if (selectedId_ == id) {
                if (isPaneVisibleOnTopActivity()) {
                    pendingPreviewRefresh_ = false;
                    updateBanner(false);
                    rebuildPreviewCards(true);
                } else {
                    pendingPreviewRefresh_ = true;
                }
            }
        });
    });
}

void PcPane::openCatalogFor(const std::string& id) {
    if (isAutorunEntry(id)) {
        openAutorunDialog();
        return;
    }
    if (!catalog::PcCatalogManager::instance().isLoaded() &&
        !catalog::PcCatalogManager::instance().hasLocalCache()) {
        loadCatalogWithProgress();
        return;
    }
    const PcEntryMeta* meta = findEntry(id);
    if (!meta) return;
    const std::string sfId = (id == "all_catalog") ? "" : id;
    brls::Application::pushActivity(new PcCatalogView(sfId, meta->heroTitle));
}

void PcPane::refreshAutorunUi() {
    auto it = sidebarRows_.find("__autorun__");
    if (it != sidebarRows_.end() && it->second) {
        auto& emuMgr = catalog::RetroEmulatorManager::instance();
        const auto st = emuMgr.getInstallStatus("autorun");
        it->second->setCountText(autorunStatusLabel(st));
        if (st == catalog::EmulatorInstallStatus::INSTALLED) {
            it->second->setStatusDot(true, style::stateOk());
        } else if (st == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE) {
            it->second->setStatusDot(true, style::stateWarn());
        } else {
            it->second->setStatusDot(false, nvgRGBA(0, 0, 0, 0));
        }
    }
    if (isAutorunEntry(selectedId_)) {
        updateBanner(false);
        rebuildPreviewCards(false);
    }
}

void PcPane::openAutorunDialog() {
    auto& emuMgr = catalog::RetroEmulatorManager::instance();
    catalog::EmulatorPackage pkg;
    if (!emuMgr.getPackageCopy("autorun", pkg)) {
        brls::Application::notify("app/retro/emu_not_found"_i18n);
        return;
    }

    const auto status = emuMgr.getInstallStatus("autorun");
    auto flag = alive_;
    auto onChanged = [this, flag]() {
        if (!flag || !flag->load()) return;
        refreshAutorunUi();
        notifyMetaChanged();
    };

    if (status == catalog::EmulatorInstallStatus::NOT_INSTALLED) {
        showEmulatorInstallDialog(pkg, [onChanged](bool ok) {
            if (ok) onChanged();
        });
        return;
    }

    const std::string installedVer = emuMgr.getInstalledVersion("autorun");
    std::string msg = "app/pc/autorun_dialog_msg"_i18n;
    if (!installedVer.empty()) {
        msg += "\n\n" + installedVer;
        if (status == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE && !pkg.version.empty()) {
            msg += " -> " + pkg.version;
        }
    }

    auto* dialog = new brls::Dialog(msg);
    dialog->setCancelable(true);
    dialog->addButton(status == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE
                          ? "app/retro/btn_update"_i18n
                          : "app/retro/btn_reinstall"_i18n,
                      [pkg, onChanged]() {
        brls::sync([pkg, onChanged]() {
            showEmulatorInstallDialog(pkg, [onChanged](bool ok) {
                if (ok) onChanged();
            });
        });
    });
    dialog->addButton("app/retro/btn_delete"_i18n, [onChanged]() {
        std::string err;
        if (catalog::RetroEmulatorManager::instance().uninstallEmulator("autorun", err)) {
            brls::Application::notify("app/pc/autorun_deleted_safe"_i18n);
            onChanged();
        } else {
            brls::Application::notify("app/retro/emu_delete_error"_i18n + err);
        }
    });
    dialog->addButton("app/common/cancel"_i18n, []() {});
    dialog->open();
}

void PcPane::updateBanner(bool animateCrossfade) {
    if (!banner_) return;
    const PcEntryMeta* meta = findEntry(selectedId_);
    if (!meta) return;

    auto itPrev = previewCache_.find(meta->id);
    int displayCount = meta->knownCount;
    if (itPrev != previewCache_.end() && itPrev->second.totalCount >= 0) {
        displayCount = itPrev->second.totalCount;
    }

    HubHeroBanner::Content content;
    content.iconId = meta->iconId;
    content.artResPath = pcBannerArtPathFor(*meta);
    content.title = meta->heroTitle;
    content.desc = meta->desc;
    content.baseColor = meta->color;
    if (isAutorunEntry(meta->id)) {
        auto& emuMgr = catalog::RetroEmulatorManager::instance();
        const auto st = emuMgr.getInstallStatus("autorun");
        const std::string installedVer = emuMgr.getInstalledVersion("autorun");
        catalog::EmulatorPackage pkg;
        emuMgr.getPackageCopy("autorun", pkg);

        if (st == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE &&
            !installedVer.empty() && !pkg.version.empty()) {
            content.chips.push_back({"v" + installedVer + " -> v" + pkg.version, ChipTone::OnBannerGold});
        } else {
            const std::string& ver = installedVer.empty() ? pkg.version : installedVer;
            if (!ver.empty()) content.chips.push_back({"v" + ver, ChipTone::OnBanner});
        }
        if (st == catalog::EmulatorInstallStatus::INSTALLED) {
            content.chips.push_back({"app/pc/autorun_status_installed"_i18n, ChipTone::Ok});
        } else if (st == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE) {
            content.chips.push_back({"app/pc/autorun_status_update"_i18n, ChipTone::Warn});
        } else {
            content.chips.push_back({"app/pc/autorun_status_install"_i18n, ChipTone::OnBanner});
        }
        content.ctaText = autorunCtaLabel(st) + "  \u2192";
        content.onCta = [this]() { openAutorunDialog(); };
        content.onBack = [this]() { returnFocusToSidebar(); };
    } else {
        if (displayCount > 0) {
            content.chips.push_back({util::pluralize("app/plural/games", displayCount), ChipTone::OnBanner});
        }
        if (meta->isRetro) {
            content.chips.push_back({"app/pc/badge_retro_pc"_i18n, ChipTone::OnBannerGold});
        } else {
            content.chips.push_back({"app/pc/badge_pc"_i18n, ChipTone::OnBanner});
        }
        content.ctaText = "app/collections/open_all"_i18n + "  \u2192";
        const std::string idCopy = meta->id;
        content.onCta = [this, idCopy]() { openCatalogFor(idCopy); };
        content.onBack = [this]() { returnFocusToSidebar(); };
    }

    banner_->setContent(content, animateCrossfade);
    updateRightNavigationRoutes();
}

void PcPane::rebuildPreviewCards(bool animateFade) {
    if (!previewContentHost_) return;
    const PcEntryMeta* meta = findEntry(selectedId_);
    if (!meta) return;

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

    if (isAutorunEntry(meta->id)) {
        const auto st = catalog::RetroEmulatorManager::instance().getInstallStatus("autorun");
        previewContentHost_->addView(makeHubSectionHeading("app/pc/autorun_card_title"_i18n, hubReadableAccent(meta->color)));
        auto* card = new EmptyState();
        card->setPaddingBottom(8.0f);
        card->setContent(DashboardIcon::Kind::Download,
                         "app/pc/autorun_card_title"_i18n,
                         "app/pc/autorun_card_desc"_i18n,
                         autorunCtaLabel(st),
                         [this]() { openAutorunDialog(); });
        card->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
            returnFocusToSidebar();
            return true;
        });
        previewCards_.push_back(card->actionView());
        previewContentHost_->addView(card);
        updateRightNavigationRoutes();
        return;
    }

    auto& mgr = catalog::PcCatalogManager::instance();
    const bool loaded = mgr.isLoaded();
    const bool hasCache = mgr.hasLocalCache();

    auto itPrev = previewCache_.find(meta->id);
    if (loaded && (itPrev == previewCache_.end() || !itPrev->second.loaded)) {
        loadPreviewAsync(meta->id);
    }

    previewContentHost_->addView(makeHubSectionHeading("app/collections/preview_heading"_i18n, hubReadableAccent(meta->color)));

    if (!loaded && !hasCache) {
        auto* empty = new EmptyState();
        empty->setPaddingBottom(8.0f);
        empty->setContent(DashboardIcon::Kind::Download,
                          "app/pc/not_cached_title"_i18n,
                          "app/pc/not_cached_sub"_i18n,
                          "app/pc/download_catalog_btn"_i18n,
                          [this]() { loadCatalogWithProgress(); });
        empty->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
            returnFocusToSidebar();
            return true;
        });
        previewCards_.push_back(empty->actionView());
        previewContentHost_->addView(empty);
    } else if (!loaded || itPrev == previewCache_.end() || !itPrev->second.loaded) {
        auto* loadingBox = new brls::Box();
        loadingBox->setGrow(1.0f);
        loadingBox->setAlignItems(brls::AlignItems::CENTER);
        loadingBox->setJustifyContent(brls::JustifyContent::CENTER);
        auto* lbl = new brls::Label();
        lbl->setFontSize(style::kFontBody);
        lbl->setTextColor(style::textSecondary());
        lbl->setText("app/common/loading"_i18n);
        loadingBox->addView(lbl);
        previewContentHost_->addView(loadingBox);
    } else if (itPrev->second.topGames.empty()) {
        auto* empty = new EmptyState();
        empty->setPaddingBottom(8.0f);
        empty->setContent(DashboardIcon::Kind::GameCards,
                          "app/empty/collection_title"_i18n,
                          "app/pc/not_cached_sub"_i18n);
        empty->setFocusable(false);
        previewContentHost_->addView(empty);
    } else {
        auto* row = new brls::Box();
        row->setAxis(brls::Axis::ROW);
        row->setJustifyContent(brls::JustifyContent::FLEX_START);
        row->setAlignItems(brls::AlignItems::FLEX_START);
        row->setWidthPercentage(100.0f);
        row->setHeight(308.0f);

        const auto& games = itPrev->second.topGames;
        for (size_t i = 0; i < games.size(); ++i) {
            auto* card = new HubGamePreviewCard(
                games[i],
                static_cast<int>(i),
                previewImageToken_,
                false, // FILL cover scaling, matching CollectionsView
                "",
                false,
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

void PcPane::updateRightNavigationRoutes() {
    brls::View* activeRow = defaultFocusView();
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

void PcPane::showUpdateDialog() {
    auto* dialog = new brls::Dialog("app/pc/update_catalog_btn"_i18n);
    dialog->setCancelable(true);
    dialog->addButton("app/common/confirm"_i18n, [this]() {
        loadCatalogWithProgress();
    });
    dialog->addButton("app/common/cancel"_i18n, []() {});
    dialog->open();
}

void PcPane::loadCatalogWithProgress() {
    const bool isLight = style::isLight();

    auto* content = new brls::Box();
    content->setAxis(brls::Axis::COLUMN);
    content->setWidth(480.0f);
    content->setPadding(20.0f);
    content->setAlignItems(brls::AlignItems::STRETCH);

    auto* titleLabel = new brls::Label();
    titleLabel->setText("app/pc/updating_catalog"_i18n);
    titleLabel->setFontSize(20.0f);
    titleLabel->setTextColor(style::textPrimary());
    titleLabel->setMarginBottom(10.0f);
    content->addView(titleLabel);

    auto* statusLabel = new brls::Label();
    statusLabel->setText("app/common/loading"_i18n);
    statusLabel->setFontSize(14.0f);
    statusLabel->setTextColor(style::textSecondary());
    statusLabel->setMarginBottom(14.0f);
    content->addView(statusLabel);

    auto* progressBg = new brls::Box();
    progressBg->setAxis(brls::Axis::ROW);
    progressBg->setWidth(440.0f);
    progressBg->setHeight(10.0f);
    progressBg->setCornerRadius(5.0f);
    progressBg->setBackgroundColor(style::barTrack());
    progressBg->setMarginBottom(8.0f);

    auto* progressFill = new brls::Box();
    progressFill->setWidth(0.0f);
    progressFill->setHeight(10.0f);
    progressFill->setCornerRadius(5.0f);
    progressFill->setBackgroundColor(ThemeManager::instance().getAccentColor());
    progressBg->addView(progressFill);
    content->addView(progressBg);

    auto* counterLabel = new brls::Label();
    counterLabel->setText("0%");
    counterLabel->setFontSize(13.0f);
    counterLabel->setTextColor(style::textSecondary());
    counterLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    content->addView(counterLabel);

    auto* progressDialog = new brls::Dialog(content);
    progressDialog->setCancelable(false);

    if (auto* applet = progressDialog->getAppletFrame()) {
        applet->setWidth(520.0f);
        applet->setCornerRadius(14.0f);
        applet->setBackgroundColor(isLight ? nvgRGBA(255, 255, 255, 252) : nvgRGBA(24, 26, 32, 252));
    }

    progressDialog->open();

    auto flag = alive_;
    brls::async([this, flag, progressDialog, progressFill, counterLabel, statusLabel]() {
        bool ok = catalog::PcCatalogManager::instance().loadCatalog(true,
            [progressFill, counterLabel, statusLabel](size_t dl, size_t total, const std::string& step) {
                if (total > 0) {
                    float p = static_cast<float>(dl) / static_cast<float>(total);
                    int pct = static_cast<int>(p * 100.0f);
                    float w = 440.0f * std::clamp(p, 0.0f, 1.0f);
                    brls::sync([progressFill, counterLabel, statusLabel, w, pct, step]() {
                        progressFill->setWidth(w);
                        counterLabel->setText(std::to_string(pct) + "%");
                        if (!step.empty()) statusLabel->setText(step);
                    });
                } else if (!step.empty()) {
                    brls::sync([statusLabel, step]() {
                        statusLabel->setText(step);
                    });
                }
            });

        brls::sync([this, flag, progressDialog, ok]() {
            progressDialog->close([this, flag, ok]() {
                if (!flag->load()) return;
                if (ok) {
                    previewCache_.clear();
                    buildEntries();
                    buildSidebar();
                    updateBanner(false);
                    rebuildPreviewCards(true);
                    notifyMetaChanged();
                    brls::Application::notify("app/pc/catalog_updated"_i18n);
                } else {
                    brls::Application::notify("app/pc/catalog_update_error"_i18n);
                }
            });
        });
    });
}

// ---------------------------------------------------------------------------
// Compatibility Activity wrapper
// ---------------------------------------------------------------------------

brls::View* PcCategoriesView::createContentView() {
    auto* root = new brls::Box();
    root->setAxis(brls::Axis::COLUMN);
    root->setPadding(20.0f, 32.0f, 12.0f, 32.0f);
    root->setGrow(1.0f);

    auto* topbar = new brls::Box();
    topbar->setAxis(brls::Axis::ROW);
    topbar->setAlignItems(brls::AlignItems::CENTER);
    topbar->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    topbar->setWidthPercentage(100.0f);
    topbar->setHeight(56.0f);
    topbar->setMarginBottom(10.0f);

    tabsBox_ = new brls::Box();
    tabsBox_->setAxis(brls::Axis::ROW);
    tabsBox_->setAlignItems(brls::AlignItems::CENTER);
    tabsBox_->addView(new SectionTabBar(SectionTab::PcGames));
    topbar->addView(tabsBox_);

    statsHint_ = new brls::Label();
    statsHint_->setFontSize(15.0f);
    statsHint_->setSingleLine(true);
    statsHint_->setTextColor(style::textSecondary());
    topbar->addView(statsHint_);
    root->addView(topbar);

    pane_ = new PcPane({
        [this]() { syncChrome(); },
        nullptr
    });
    root->addView(pane_);

    auto* frame = new brls::AppletFrame(root);
    frame->setHeaderVisibility(brls::Visibility::GONE);
    frame->setFooterVisibility(brls::Visibility::VISIBLE);
    return frame;
}

void PcCategoriesView::onContentAvailable() {
    registerAction("", brls::ControllerButton::BUTTON_LB, [](brls::View*) {
        hb::showRetroSection();
        return true;
    }, true);
    registerAction("", brls::ControllerButton::BUTTON_RB, [](brls::View*) {
        hb::showHomebrewSection();
        return true;
    }, true);
    registerAction("app/actions/search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View*) {
        if (pane_) pane_->handleSearch();
        return true;
    });
    registerAction("app/pc/new_games"_i18n, brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        if (pane_) pane_->handleSecondary();
        return true;
    });
    registerAction("app/pc/update_catalog_btn"_i18n, brls::ControllerButton::BUTTON_BACK, [this](brls::View*) {
        if (pane_) pane_->handleRefresh();
        return true;
    });

    syncChrome();
    if (pane_ && pane_->defaultFocusView()) {
        brls::Application::giveFocus(pane_->defaultFocusView());
    }
}

void PcCategoriesView::syncChrome() {
    if (pane_ && statsHint_) statsHint_->setText(pane_->headerStats());
}

void PcCategoriesView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    if (pane_) pane_->onActivated();
}

void PcCategoriesView::onResume() {
    brls::Activity::onResume();
    if (pane_) pane_->onResumePane();
}

} // namespace ui
