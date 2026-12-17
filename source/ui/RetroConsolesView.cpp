#include "RetroConsolesView.hpp"

#include "BannerArtCache.hpp"
#include "EmptyState.hpp"
#include "HubComponents.hpp"
#include "HubGamePreviewCard.hpp"
#include "RetroCatalogView.hpp"
#include "RetroConsoleHubView.hpp"
#include "RetroEmulatorsView.hpp"
#include "RetroUpdateDialog.hpp"
#include "SectionTabBar.hpp"
#include "ThemeManager.hpp"
#include "VectorIcons.hpp"
#include "VirtualKeyboard.hpp"
#include "homebrew/HomebrewGlue.hpp"
#include "style/HeaderHints.hpp"
#include "style/UiTokens.hpp"
#include "../catalog/game_stats_manager.h"
#include "../catalog/installed_retro_games.h"
#include "../catalog/retro_catalog_normalizer.hpp"
#include "../catalog/retro_emulator_manager.h"
#include "../catalog/retro_layout.h"
#include "../catalog/retro_readiness.h"
#include "../config/config.h"
#include "../utils/i18n_plural.h"
#include "../utils/log.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>

using namespace brls::literals;

namespace ui {

namespace {

constexpr int kDebounceMs = 70;
constexpr size_t kPreviewMaxGames = 5;
constexpr const char* kEmulatorsRowId = "__emulators__";

std::string retroBannerArtPathFor(const std::string& id) {
    if (id == kEmulatorsRowId) return "img/retro/retro_emulators.jpg";
    if (id.empty()) return "";
    return "img/retro/" + id + ".jpg";
}

std::string s_lastRetroId = "nes";

std::string joinParts(std::initializer_list<std::string> parts) {
    std::string out;
    for (const auto& p : parts) {
        if (p.empty()) continue;
        if (!out.empty()) out += " · ";
        out += p;
    }
    return out;
}

std::string previewKey(const std::string& rawTitle) {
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

std::vector<Game> pickTopRetroPreview(std::vector<Game>& games) {
    auto& statsMgr = catalog::GameStatsManager::instance();
    statsMgr.ensureLoaded();

    struct Cand {
        const Game* g = nullptr;
        bool hasCover = false;
        bool isStandalone = false;
        int64_t downloads = 0;
        int32_t seeds = 0;
        size_t origIdx = 0;
    };

    std::vector<Cand> cands;
    cands.reserve(games.size());
    for (size_t i = 0; i < games.size(); ++i) {
        const Game& g = games[i];
        if (g.title.empty()) continue;
        Cand c;
        c.g = &g;
        c.hasCover = !g.cover.empty();
        c.isStandalone = !isRomsetGame(g);
        c.origIdx = i;
        if (auto st = catalog::retro::aggregateRetroGameStats(g)) {
            c.downloads = st->downloads;
            c.seeds = st->seeds;
        }
        cands.push_back(c);
    }

    auto cmp = [](const Cand& a, const Cand& b) {
        if (a.hasCover != b.hasCover) return a.hasCover > b.hasCover;
        if (a.isStandalone != b.isStandalone) return a.isStandalone > b.isStandalone;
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
        std::string k = previewKey(c.g->title);
        if (!k.empty() && seenTitles.count(k)) continue;
        if (!c.g->cover.empty() && seenCovers.count(c.g->cover)) continue;
        if (!k.empty()) seenTitles.insert(std::move(k));
        if (!c.g->cover.empty()) seenCovers.insert(c.g->cover);
        out.push_back(*c.g);
        if (out.size() >= kPreviewMaxGames) break;
    }
    return out;
}

class EmulatorSummaryCard : public brls::Box {
public:
    EmulatorSummaryCard(const std::string& iconId,
                        const std::string& title,
                        const std::string& desc,
                        const std::string& badgeText,
                        ChipTone badgeTone,
                        NVGcolor color,
                        std::function<void()> onClick,
                        std::function<void()> onBack)
        : iconId_(iconId), color_(hubReadableAccent(color)) {
        this->setFocusable(true);
        this->setHideHighlight(true);
        this->setWidth(272.0f);
        this->setHeight(186.0f);
        this->setPadding(16.0f);
        this->setCornerRadius(style::kRadiusCard);
        this->setAxis(brls::Axis::COLUMN);
        this->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

        auto* topRow = new brls::Box();
        topRow->setAxis(brls::Axis::ROW);
        topRow->setAlignItems(brls::AlignItems::CENTER);
        topRow->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        topRow->setWidthPercentage(100.0f);

        auto* iconSpacer = new brls::Box();
        iconSpacer->setWidth(42.0f);
        iconSpacer->setHeight(42.0f);
        topRow->addView(iconSpacer);

        if (!badgeText.empty()) {
            topRow->addView(makeStatusChip(badgeText, badgeTone));
        }
        this->addView(topRow);

        auto* textCol = new brls::Box();
        textCol->setAxis(brls::Axis::COLUMN);
        textCol->setWidthPercentage(100.0f);

        titleLbl_ = new brls::Label();
        titleLbl_->setFontSize(style::kFontItemTitle);
        titleLbl_->setSingleLine(true);
        titleLbl_->setIsWrapping(false);
        titleLbl_->setMaxLines(1);
        titleLbl_->setAutoAnimate(false);
        titleLbl_->setTextColor(style::textPrimary());
        titleLbl_->setText(title);
        textCol->addView(titleLbl_);

        auto* descLbl = new brls::Label();
        descLbl->setFontSize(style::kFontCaption);
        descLbl->setMaxLines(2);
        descLbl->setLineHeight(1.25f);
        descLbl->setAutoAnimate(false);
        descLbl->setMarginTop(6.0f);
        descLbl->setTextColor(style::textSecondary());
        descLbl->setText(desc);
        textCol->addView(descLbl);

        this->addView(textCol);

        this->registerClickAction([onClick](brls::View*) {
            if (onClick) onClick();
            return true;
        });
        if (onBack) {
            this->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [onBack](brls::View*) {
                onBack();
                return true;
            });
        }
    }

    void onFocusGained() override {
        Box::onFocusGained();
        if (titleLbl_) titleLbl_->setTextColor(style::textAccent());
    }
    void onFocusLost() override {
        Box::onFocusLost();
        if (titleLbl_) titleLbl_->setTextColor(style::textPrimary());
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        const float targetScale = isFocused() ? style::kFocusScale : 1.0f;
        scale_ += (targetScale - scale_) * 0.24f;
        const float targetGlow = isFocused() ? 1.0f : 0.0f;
        glow_ += (targetGlow - glow_) * 0.24f;

        const float cx = x + width * 0.5f;
        const float cy = y + height * 0.5f;

        nvgSave(vg);
        nvgTranslate(vg, cx, cy);
        nvgScale(vg, scale_, scale_);
        nvgTranslate(vg, -cx, -cy);

        const NVGcolor accent = ThemeManager::instance().getAccentColor();
        if (glow_ > 0.01f) {
            NVGpaint glowPaint = nvgBoxGradient(
                vg, x - 2.0f, y - 2.0f, width + 4.0f, height + 4.0f,
                style::kRadiusCard, 8.0f,
                this->a(hubWithAlpha(accent, static_cast<unsigned char>(90.0f * glow_))),
                this->a(hubWithAlpha(accent, 0)));
            nvgBeginPath(vg);
            nvgRect(vg, x - 12.0f, y - 12.0f, width + 24.0f, height + 24.0f);
            nvgFillPaint(vg, glowPaint);
            nvgFill(vg);
        }

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, style::kRadiusCard);
        nvgFillColor(vg, this->a(style::cardBg()));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, style::kRadiusCard);
        if (glow_ > 0.01f) {
            nvgStrokeColor(vg, this->a(hubWithAlpha(accent, static_cast<unsigned char>(255.0f * glow_))));
            nvgStrokeWidth(vg, 2.5f);
        } else {
            nvgStrokeColor(vg, this->a(style::cardBorder()));
            nvgStrokeWidth(vg, 1.0f);
        }
        nvgStroke(vg);

        // 42x42 icon badge top-left
        const float ix = x + 16.0f;
        const float iy = y + 16.0f;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, ix, iy, 42.0f, 42.0f, 10.0f);
        nvgFillColor(vg, this->a(hubWithAlpha(color_, style::isLight() ? 32 : 48)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, ix, iy, 42.0f, 42.0f, 10.0f);
        nvgStrokeColor(vg, this->a(hubWithAlpha(color_, 90)));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);
        drawVectorIcon(vg, iconId_, ix + 21.0f, iy + 21.0f, 0.58f,
                       this->a(color_), this->a(nvgRGBA(16, 22, 30, 210)));

        Box::draw(vg, x, y, width, height, style, ctx);
        nvgRestore(vg);
    }

private:
    std::string iconId_;
    NVGcolor color_;
    brls::Label* titleLbl_ = nullptr;
    float scale_ = 1.0f;
    float glow_ = 0.0f;
};

} // namespace

RetroPane::RetroPane(HubHostCallbacks callbacks)
    : HubTabPane(std::move(callbacks)),
      selectedId_(s_lastRetroId),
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

    if (selectedId_ != kEmulatorsRowId &&
        !catalog::RetroCatalogManager::instance().findConsole(selectedId_)) {
        selectedId_ = "nes";
    }

    buildSidebar();
    updateBanner(false);
    rebuildPreviewCards(false);
    refreshGameCountsAndStatuses();

    // Once per launch: legacy Tico layout migration & PS Vita / Wii U move prompt.
    static bool s_checkedLegacyLayout = false;
    if (!s_checkedLegacyLayout) {
        s_checkedLegacyLayout = true;
        auto flag = alive_;
        brls::async([flag]() {
            catalog::retro::migrateLegacyTicoLayout();
            if (catalog::retro::wasLegacyStandaloneOfferAnswered()) return;
            catalog::retro::LegacyStandaloneGames legacy = catalog::retro::findLegacyStandaloneGames();
            if (legacy.total() == 0) return;
            brls::sync([flag, legacy]() {
                if (!flag->load()) return;
                std::string msg = "app/retro/legacy_move_title"_i18n + "\n\n" +
                                  brls::getStr("app/retro/legacy_move_desc",
                                               std::to_string(legacy.vita), std::to_string(legacy.wiiu));
                auto* dialog = new brls::Dialog(msg);
                dialog->setCancelable(true);
                dialog->addButton("app/retro/legacy_move_btn"_i18n, []() {
                    brls::async([]() {
                        int moved = catalog::retro::moveLegacyStandaloneGames();
                        catalog::retro::markLegacyStandaloneOfferAnswered();
                        brls::sync([moved]() {
                            brls::Application::notify(brls::getStr("app/retro/legacy_moved_notify", std::to_string(moved)));
                        });
                    });
                });
                dialog->addButton("app/retro/legacy_keep_btn"_i18n, []() {
                    catalog::retro::markLegacyStandaloneOfferAnswered();
                });
                dialog->open();
            });
        });
    }
}

RetroPane::~RetroPane() {
    alive_->store(false);
    if (debounceDelayId_ != 0) {
        brls::cancelDelay(debounceDelayId_);
        debounceDelayId_ = 0;
    }
    if (previewImageToken_) *previewImageToken_ = false;
    catalog::RetroCatalogManager::instance().clearMemoryCache();
}

void RetroPane::onActivated() {
    config::ConfigManager::instance().setHomebrewSection("retro");
    if (!prewarmed_) {
        prewarmed_ = true;
        std::vector<std::string> paths;
        if (!selectedId_.empty()) {
            paths.push_back(retroBannerArtPathFor(selectedId_));
        }
        if (selectedId_ != kEmulatorsRowId) {
            paths.push_back(retroBannerArtPathFor(kEmulatorsRowId));
        }
        for (const auto& c : catalog::RetroCatalogManager::instance().consoles()) {
            if (c.id != selectedId_) paths.push_back(retroBannerArtPathFor(c.id));
        }
        BannerArtCache::instance().prewarm(paths);
    }
    refreshData();

    static bool s_promptedV2Upgrade = false;
    if (!s_promptedV2Upgrade) {
        s_promptedV2Upgrade = true;
        auto flag = alive_;
        brls::async([this, flag]() {
            auto& mgr = catalog::RetroCatalogManager::instance();
            mgr.preloadCachedCounts();
            auto legacyIds = mgr.getLegacyV1CachedConsoles();
            if (legacyIds.empty()) return;
            brls::sync([this, flag, count = legacyIds.size()]() {
                if (!flag->load() || !isPaneVisibleOnTopActivity()) return;
                std::string msg = "app/retro/v2_upgrade_prompt_title"_i18n + "\n\n" +
                                  brls::getStr("app/retro/v2_upgrade_prompt_desc", std::to_string(count));
                auto* dialog = new brls::Dialog(msg);
                dialog->setCancelable(true);
                dialog->addButton(brls::getStr("app/retro/v2_upgrade_now_btn", std::to_string(count)), [this, flag]() {
                    runRetroCatalogV2Upgrade([this, flag](int updated) {
                        if (!flag->load()) return;
                        if (updated > 0) {
                            previewCache_.clear();
                            refreshData();
                        }
                    });
                });
                dialog->addButton("app/common/later"_i18n, []() {});
                dialog->open();
            });
        });
    }
}

void RetroPane::onResumePane() {
    refreshData();
}

void RetroPane::refreshData() {
    pendingPreviewRefresh_ = false;
    refreshGameCountsAndStatuses();
    updateBanner(false);
    rebuildPreviewCards(false);
    notifyMetaChanged();
}

void RetroPane::onThemeChanged() {
    if (sidebarPanel_) sidebarPanel_->applyTheme();
    buildSidebar();
    refreshGameCountsAndStatuses();
    updateBanner(false);
    rebuildPreviewCards(false);
}

std::string RetroPane::headerStats() const {
    auto& mgr = catalog::RetroCatalogManager::instance();
    std::string systems = std::to_string(mgr.consoles().size());
    int games = mgr.getTotalCachedGamesCount();
    std::string stats = games > 0
        ? brls::getStr("app/retro/consoles_stats_fmt", systems, std::to_string(games))
        : brls::getStr("app/retro/consoles_count_fmt", systems);
    const std::string refreshHint = mgr.countLegacyV1CachedConsoles() > 0
        ? "app/retro/hint_update_v2"_i18n
        : "app/header_hint/refresh"_i18n;
    return style::headerMeta(stats, {
        style::buttonHint(brls::ControllerButton::BUTTON_BACK, refreshHint)
    });
}

std::string RetroPane::searchHintLabel() const { return "app/actions/search"_i18n; }
std::string RetroPane::secondaryHintLabel() const { return "app/retro/emulators_action"_i18n; }
std::string RetroPane::refreshHintLabel() const { return "app/retro/action_update_bases"_i18n; }

void RetroPane::handleSecondary() {
    brls::Application::pushActivity(new RetroEmulatorsView());
}

void RetroPane::handleRefresh() {
    showUpdateDialog();
}

void RetroPane::handleSearch() {
    auto alive = alive_;
    std::string initialCid = selectedId_;
    ui::openTextInput([alive, initialCid](std::string query) {
        if (!alive->load()) return;
        std::string trimmed = query;
        while (!trimmed.empty() && trimmed.front() == ' ') trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
        if (trimmed.empty()) return;

        auto& mgr = catalog::RetroCatalogManager::instance();
        const catalog::RetroConsoleInfo* target = nullptr;
        if (initialCid != kEmulatorsRowId) {
            target = mgr.findConsole(initialCid);
        }
        if (!target) {
            for (const auto& c : mgr.consoles()) {
                if (mgr.isConsoleCatalogCached(c.id)) {
                    target = &c;
                    break;
                }
            }
        }
        if (!target && !mgr.consoles().empty()) {
            target = &mgr.consoles().front();
        }
        if (!target) return;

        catalog::FilterSortState st;
        st.searchQuery = trimmed;
        brls::Application::pushActivity(new RetroCatalogView(*target, st, trimmed));
    }, "app/actions/search"_i18n, "app/retro/search_by_title"_i18n, 64, "");
}

brls::View* RetroPane::defaultFocusView() {
    auto it = sidebarRows_.find(selectedId_);
    if (it != sidebarRows_.end() && it->second) return it->second;
    return sidebarOrder_.empty() ? nullptr : sidebarOrder_[0];
}

void RetroPane::returnFocusToSidebar() {
    if (brls::View* v = defaultFocusView()) {
        brls::Application::giveFocus(v);
    }
}

void RetroPane::buildSidebar() {
    if (!sidebarPanel_ || !sidebarPanel_->list()) return;
    brls::Box* list = sidebarPanel_->list();

    const bool hadFocus = hubIsDescendantOf(brls::Application::getCurrentFocus(), sidebarPanel_);
    if (hadFocus) brls::Application::giveFocus(nullptr);

    list->clearViews();
    sidebarRows_.clear();
    sidebarOrder_.clear();

    // Section 0: Management (Emulators & BIOS)
    list->addView(makeSidebarSectionHeader("app/retro/sec_manage"_i18n));
    {
        auto* emuRow = new HubSidebarRow(
            "retro_emulators",
            "app/retro/emulators_bios_row"_i18n,
            "…",
            ThemeManager::instance().getAccentColor(),
            true,
            [this]() { selectItem(kEmulatorsRowId, false); },
            []() { brls::Application::pushActivity(new RetroEmulatorsView()); },
            [this]() {
                selectItem(kEmulatorsRowId, true);
                if (auto it = sidebarRows_.find(kEmulatorsRowId); it != sidebarRows_.end() && it->second) {
                    brls::Application::giveFocus(it->second);
                }
            }
        );
        emuRow->setSelected(selectedId_ == kEmulatorsRowId);
        emuRow->setRightNavigationHandler([this]() -> brls::View* {
            flushPreviewCards(false);
            if (!previewCards_.empty()) return previewCards_[0];
            return banner_ ? banner_->button() : nullptr;
        });
        sidebarRows_[kEmulatorsRowId] = emuRow;
        sidebarOrder_.push_back(emuRow);
        list->addView(emuRow);
    }

    auto& mgr = catalog::RetroCatalogManager::instance();
    const auto& consoles = mgr.consoles();

    struct BrandSection {
        std::string brand;
        std::string title;
    };
    const std::vector<BrandSection> sections = {
        {"Nintendo", "app/retro/section_nintendo"_i18n},
        {"Sony",     "app/retro/section_sony"_i18n},
        {"Sega",     "app/retro/section_sega"_i18n}
    };

    for (const auto& sec : sections) {
        list->addView(makeSidebarDivider());
        list->addView(makeSidebarSectionHeader(sec.title));

        for (const auto& c : consoles) {
            if (c.brand != sec.brand) continue;
            const std::string cid = c.id;
            const catalog::RetroConsoleInfo cInfo = c;
            int cached = mgr.getCachedGameCount(cid);
            std::string countStr = cached > 0 ? std::to_string(cached) : "—";

            auto* row = new HubSidebarRow(
                cid,
                c.name,
                countStr,
                c.color,
                false,
                [this, cid]() { selectItem(cid, false); },
                [cInfo]() { brls::Application::pushActivity(new RetroConsoleHubView(cInfo)); },
                [this, cid]() {
                    selectItem(cid, true);
                    if (auto it = sidebarRows_.find(cid); it != sidebarRows_.end() && it->second) {
                        brls::Application::giveFocus(it->second);
                    }
                },
                true
            );
            row->setSelected(selectedId_ == cid);
            row->setRightNavigationHandler([this]() -> brls::View* {
                flushPreviewCards(false);
                if (!previewCards_.empty()) return previewCards_[0];
                return banner_ ? banner_->button() : nullptr;
            });
            sidebarRows_[cid] = row;
            sidebarOrder_.push_back(row);
            list->addView(row);
        }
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

void RetroPane::selectItem(const std::string& id, bool immediate) {
    const bool changed = (selectedId_ != id);
    if (!changed && !immediate && !previewCardsPending_) return;

    if (changed) {
        if (auto itOld = sidebarRows_.find(selectedId_); itOld != sidebarRows_.end() && itOld->second) {
            itOld->second->setSelected(false);
        }
        selectedId_ = id;
        s_lastRetroId = id;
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

void RetroPane::flushPreviewCards(bool animateFade) {
    if (!previewCardsPending_) return;
    if (debounceDelayId_ != 0) {
        brls::cancelDelay(debounceDelayId_);
        debounceDelayId_ = 0;
    }
    previewCardsPending_ = false;
    ++previewDebounceGen_;
    rebuildPreviewCards(animateFade);
}

void RetroPane::loadConsolePreviewAsync(const std::string& cid) {
    if (previewLoading_.count(cid)) return;
    if (!catalog::RetroCatalogManager::instance().isConsoleCatalogCached(cid)) {
        RetroPreviewData d;
        d.loaded = true;
        d.hasCache = false;
        d.gameCount = 0;
        previewCache_[cid] = std::move(d);
        return;
    }

    previewLoading_.insert(cid);
    auto flag = alive_;
    brls::async([this, flag, cid]() {
        std::vector<Game> games;
        bool ok = catalog::RetroCatalogManager::instance().loadConsoleGames(cid, games, false);
        RetroPreviewData data;
        data.loaded = true;
        data.hasCache = ok && !games.empty();
        data.gameCount = static_cast<int>(games.size());
        if (data.hasCache) {
            data.topGames = pickTopRetroPreview(games);
        }
        brls::sync([this, flag, cid, data = std::move(data)]() mutable {
            if (!flag->load()) return;
            previewLoading_.erase(cid);
            previewCache_[cid] = std::move(data);
            if (auto itRow = sidebarRows_.find(cid); itRow != sidebarRows_.end() && itRow->second) {
                int cnt = previewCache_[cid].gameCount;
                itRow->second->setCountText(cnt > 0 ? std::to_string(cnt) : "—");
            }
            if (selectedId_ == cid) {
                if (isPaneVisibleOnTopActivity()) {
                    pendingPreviewRefresh_ = false;
                    updateBanner(false);
                    rebuildPreviewCards(true);
                } else {
                    pendingPreviewRefresh_ = true;
                }
            }
            notifyMetaChanged();
        });
    });
}

void RetroPane::refreshGameCountsAndStatuses() {
    auto flag = alive_;
    std::vector<std::string> ids;
    for (const auto& c : catalog::RetroCatalogManager::instance().consoles()) ids.push_back(c.id);

    brls::async([this, flag, ids]() {
        auto& retroMgr = catalog::RetroCatalogManager::instance();
        auto& emuMgr = catalog::RetroEmulatorManager::instance();

        struct ConsoleSnap {
            std::string id;
            int count = -1;
            int readiness = 2; // 0 ready, 1 warn, 2 auto
        };
        std::vector<ConsoleSnap> snaps;
        snaps.reserve(ids.size());
        for (const auto& id : ids) {
            if (!flag->load()) return;
            ConsoleSnap s;
            s.id = id;
            s.count = retroMgr.getCachedGameCount(id);
            catalog::RetroReadiness r = catalog::checkRetroReadiness(id);
            if (!r.systemFilesReady()) s.readiness = 1;
            else if (!r.emulatorReady()) s.readiness = 2;
            else s.readiness = 0;
            snaps.push_back(std::move(s));
        }

        // Summary count for Emulators & BIOS row
        int emuInstalled = 0;
        int emuTotal = 0;
        for (const auto& p : emuMgr.getPackages()) {
            if (p.id != "tico" && p.category != "tico_module" && p.id != "vita3k" && p.id != "cemu") continue;
            ++emuTotal;
            if (emuMgr.isInstalled(p.id)) ++emuInstalled;
        }
        int missingBios = 0;
        for (const auto& f : catalog::checkAllSystemFiles()) {
            if (!f.present && !f.optional) ++missingBios;
        }

        brls::sync([this, flag, snaps = std::move(snaps), emuInstalled, emuTotal, missingBios]() {
            if (!flag->load()) return;
            for (const auto& s : snaps) {
                readinessCache_[s.id] = s.readiness;
                auto it = sidebarRows_.find(s.id);
                if (it == sidebarRows_.end() || !it->second) continue;
                if (s.count > 0) {
                    it->second->setCountText(std::to_string(s.count));
                } else {
                    it->second->setCountText("—");
                }
                if (s.readiness == 0) {
                    it->second->setStatusDot(true, style::stateOk());
                } else if (s.readiness == 1) {
                    it->second->setStatusDot(true, style::stateWarn());
                } else {
                    it->second->setStatusDot(false);
                }
            }
            if (auto itEmu = sidebarRows_.find(kEmulatorsRowId); itEmu != sidebarRows_.end() && itEmu->second) {
                itEmu->second->setCountText(std::to_string(emuInstalled) + "/" + std::to_string(emuTotal));
                if (missingBios > 0) {
                    itEmu->second->setStatusDot(true, style::stateWarn());
                } else if (emuInstalled == emuTotal && emuTotal > 0) {
                    itEmu->second->setStatusDot(true, style::stateOk());
                } else {
                    itEmu->second->setStatusDot(false);
                }
            }
            if (selectedId_ == kEmulatorsRowId || readinessCache_.count(selectedId_)) {
                if (isPaneVisibleOnTopActivity()) {
                    updateBanner(false);
                    if (selectedId_ == kEmulatorsRowId) {
                        pendingPreviewRefresh_ = false;
                        rebuildPreviewCards(false);
                    }
                } else if (selectedId_ == kEmulatorsRowId) {
                    pendingPreviewRefresh_ = true;
                }
            }
            notifyMetaChanged();
        });
    });
}

void RetroPane::updateBanner(bool animateCrossfade) {
    if (!banner_) return;

    HubHeroBanner::Content content;
    if (selectedId_ == kEmulatorsRowId) {
        auto& emuMgr = catalog::RetroEmulatorManager::instance();
        const auto& packages = emuMgr.getPackages();
        int ticoModInstalled = 0, ticoModTotal = 0;
        for (const auto& p : packages) {
            if (p.category == "tico_module") {
                ++ticoModTotal;
                if (emuMgr.isInstalled(p.id)) ++ticoModInstalled;
            }
        }
        const bool ticoInstalled = emuMgr.isInstalled("tico");
        int sysMissingReq = 0;
        for (const auto& f : catalog::checkAllSystemFiles()) {
            if (!f.present && !f.optional) ++sysMissingReq;
        }

        content.iconId = "retro_emulators";
        content.artResPath = retroBannerArtPathFor(kEmulatorsRowId);
        content.title = "app/retro/emulators_title"_i18n;
        content.desc = "app/retro/emu_summary_desc"_i18n;
        content.baseColor = ThemeManager::instance().getAccentColor();
        content.chips.push_back({ticoInstalled ? ("Tico · " + "app/retro/emulator_installed"_i18n) : "Tico", ChipTone::OnBanner});
        content.chips.push_back({std::to_string(ticoModInstalled) + "/" + std::to_string(ticoModTotal) + " " + "app/retro/emu_modules_short"_i18n, ChipTone::OnBanner});
        if (sysMissingReq > 0) {
            content.chips.push_back({brls::getStr("app/retro/emu_missing_bios_chip", std::to_string(sysMissingReq)), ChipTone::OnBannerGold});
        }
        content.ctaText = "app/retro/open_manager_btn"_i18n + "  \u2192";
        content.onCta = []() { brls::Application::pushActivity(new RetroEmulatorsView(EmulatorGroup::Tico)); };
        content.onBack = [this]() { returnFocusToSidebar(); };
    } else {
        auto& mgr = catalog::RetroCatalogManager::instance();
        const catalog::RetroConsoleInfo* info = mgr.findConsole(selectedId_);
        if (!info) {
            updateRightNavigationRoutes();
            return;
        }

        const catalog::RetroConsoleInfo cInfo = *info;
        const std::string cid = cInfo.id;

        auto itPrev = previewCache_.find(cid);
        int gameCount = mgr.getCachedGameCount(cid);
        if (itPrev != previewCache_.end() && itPrev->second.gameCount > 0) {
            gameCount = itPrev->second.gameCount;
        }

        content.iconId = cid;
        content.artResPath = retroBannerArtPathFor(cid);
        content.title = cInfo.name;
        std::string targetDir = mgr.getTargetDir(cid);
        content.desc = joinParts({
            brls::getStr("app/retro/save_folder_fmt", targetDir),
            cInfo.route == catalog::RetroRoute::Tico ? "app/retro/hero_tico_hint"_i18n : ""
        });
        content.baseColor = cInfo.color;
        content.chips.push_back({
            gameCount > 0 ? util::pluralize("app/plural/games", gameCount) : "app/retro/catalog_badge"_i18n,
            ChipTone::OnBanner
        });
        if (!cInfo.release_year.empty()) {
            content.chips.push_back({cInfo.release_year, ChipTone::OnBanner});
        }
        std::string runner = (cInfo.route == catalog::RetroRoute::Tico)
            ? std::string("Tico") + (cInfo.tico_recommended_core.empty() ? "" : " · " + cInfo.tico_recommended_core)
            : mgr.getRunnerLabel(cid);
        if (!runner.empty()) {
            content.chips.push_back({runner, ChipTone::OnBanner});
        }
        auto itReady = readinessCache_.find(cid);
        if (itReady != readinessCache_.end()) {
            if (itReady->second == 0) {
                content.chips.push_back({"app/retro/card_ready"_i18n, ChipTone::OnBanner});
            } else if (itReady->second == 1) {
                content.chips.push_back({
                    cid == "psvita" ? "app/retro/card_need_fw"_i18n : "app/retro/card_need_bios"_i18n,
                    ChipTone::OnBannerGold
                });
            }
        }
        if (mgr.isConsoleCatalogCached(cid) && !mgr.isConsoleCatalogV2(cid)) {
            content.chips.push_back({"app/retro/badge_v2_available"_i18n, ChipTone::OnBannerGold});
        }
        content.ctaText = "app/collections/open_all"_i18n + "  \u2192";
        content.onCta = [cInfo]() { brls::Application::pushActivity(new RetroConsoleHubView(cInfo)); };
        content.onBack = [this]() { returnFocusToSidebar(); };
    }

    banner_->setContent(content, animateCrossfade);
    updateRightNavigationRoutes();
}

void RetroPane::buildEmulatorSummaryCards() {
    auto& emuMgr = catalog::RetroEmulatorManager::instance();
    const auto& packages = emuMgr.getPackages();

    int ticoModInstalled = 0, ticoModTotal = 0;
    for (const auto& p : packages) {
        if (p.category == "tico_module") {
            ++ticoModTotal;
            if (emuMgr.isInstalled(p.id)) ++ticoModInstalled;
        }
    }
    const bool ticoInstalled = emuMgr.isInstalled("tico");
    const bool vitaInstalled = emuMgr.isInstalled("vita3k");
    const bool cemuInstalled = emuMgr.isInstalled("cemu");
    const int standaloneInstalled = (vitaInstalled ? 1 : 0) + (cemuInstalled ? 1 : 0);

    int sysPresent = 0, sysMissingReq = 0, sysTotal = 0;
    for (const auto& f : catalog::checkAllSystemFiles()) {
        ++sysTotal;
        if (f.present) ++sysPresent;
        else if (!f.optional) ++sysMissingReq;
    }

    previewContentHost_->addView(makeHubSectionHeading("app/retro/emu_groups_heading"_i18n, ThemeManager::instance().getAccentColor()));

    auto* row = new brls::Box();
    row->setAxis(brls::Axis::ROW);
    row->setJustifyContent(brls::JustifyContent::FLEX_START);
    row->setAlignItems(brls::AlignItems::FLEX_START);
    row->setWidthPercentage(100.0f);

    auto* c0 = new EmulatorSummaryCard(
        "retro_tico",
        "app/retro/emu_group_tico"_i18n,
        "app/retro/tico_emu_desc_modules"_i18n,
        std::to_string(ticoModInstalled + (ticoInstalled ? 1 : 0)) + "/" + std::to_string(ticoModTotal + 1),
        (ticoInstalled && ticoModInstalled == ticoModTotal) ? ChipTone::Ok : ChipTone::Accent,
        nvgRGB(124, 58, 237),
        []() { brls::Application::pushActivity(new RetroEmulatorsView(EmulatorGroup::Tico)); },
        [this]() { returnFocusToSidebar(); }
    );
    c0->setMarginRight(14.0f);

    auto* c1 = new EmulatorSummaryCard(
        "retro_standalone",
        "app/retro/emu_group_standalone"_i18n,
        "PS Vita (Vita3K) · Wii U (Cemu)",
        std::to_string(standaloneInstalled) + "/2",
        standaloneInstalled == 2 ? ChipTone::Ok : ChipTone::Neutral,
        nvgRGB(2, 132, 199),
        []() { brls::Application::pushActivity(new RetroEmulatorsView(EmulatorGroup::Standalone)); },
        [this]() { returnFocusToSidebar(); }
    );
    c1->setMarginRight(14.0f);

    auto* c2 = new EmulatorSummaryCard(
        "retro_bios",
        "app/retro/emu_group_bios"_i18n,
        "app/retro/tico_bios_desc"_i18n,
        sysMissingReq > 0
            ? brls::getStr("app/retro/emu_missing_bios_chip", std::to_string(sysMissingReq))
            : (std::to_string(sysPresent) + "/" + std::to_string(sysTotal)),
        sysMissingReq > 0 ? ChipTone::Warn : ChipTone::Ok,
        nvgRGB(217, 70, 120),
        []() { brls::Application::pushActivity(new RetroEmulatorsView(EmulatorGroup::SystemFiles)); },
        [this]() { returnFocusToSidebar(); }
    );

    previewCards_.push_back(c0);
    previewCards_.push_back(c1);
    previewCards_.push_back(c2);
    row->addView(c0);
    row->addView(c1);
    row->addView(c2);
    previewContentHost_->addView(row);
}

void RetroPane::rebuildPreviewCards(bool animateFade) {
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

    if (selectedId_ == kEmulatorsRowId) {
        buildEmulatorSummaryCards();
    } else {
        auto& mgr = catalog::RetroCatalogManager::instance();
        const catalog::RetroConsoleInfo* info = mgr.findConsole(selectedId_);
        if (!info) {
            updateRightNavigationRoutes();
            return;
        }

        const catalog::RetroConsoleInfo cInfo = *info;
        const std::string cid = cInfo.id;

        auto itPrev = previewCache_.find(cid);
        const bool isCached = mgr.isConsoleCatalogCached(cid);
        if (isCached && (itPrev == previewCache_.end() || !itPrev->second.loaded)) {
            loadConsolePreviewAsync(cid);
        }

        previewContentHost_->addView(makeHubSectionHeading("app/collections/preview_heading"_i18n, hubReadableAccent(cInfo.color)));

        if (!isCached) {
            auto* empty = new EmptyState();
            empty->setPaddingBottom(8.0f);
            empty->setContent(DashboardIcon::Kind::Download,
                              "app/retro/not_cached_title"_i18n,
                              "app/retro/not_cached_sub"_i18n,
                              "app/retro/download_and_open"_i18n,
                              [cInfo]() { brls::Application::pushActivity(new RetroConsoleHubView(cInfo)); });
            empty->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
                returnFocusToSidebar();
                return true;
            });
            previewCards_.push_back(empty->actionView());
            previewContentHost_->addView(empty);
        } else if (itPrev == previewCache_.end() || !itPrev->second.loaded) {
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
                              "app/retro/not_cached_sub"_i18n);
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
                const bool onSd = catalog::InstalledRetroGames::instance().isAnyVariantInstalled(games[i]);
                auto* card = new HubGamePreviewCard(
                    games[i],
                    static_cast<int>(i),
                    previewImageToken_,
                    true, // FIT cover scaling for retro boxarts
                    cid,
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

void RetroPane::updateRightNavigationRoutes() {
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

void RetroPane::showUpdateDialog() {
    auto alive = alive_;
    showRetroCatalogUpdateDialog([this, alive](int updatedCount) {
        if (!alive || !alive->load()) return;
        if (updatedCount > 0) {
            previewCache_.clear();
            refreshData();
        }
    });
}

// ---------------------------------------------------------------------------
// Compatibility Activity wrapper
// ---------------------------------------------------------------------------

brls::View* RetroConsolesView::createContentView() {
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
    tabsBox_->addView(new SectionTabBar(SectionTab::Retro));
    topbar->addView(tabsBox_);

    statsHint_ = new brls::Label();
    statsHint_->setFontSize(15.0f);
    statsHint_->setSingleLine(true);
    statsHint_->setTextColor(style::textSecondary());
    topbar->addView(statsHint_);
    root->addView(topbar);

    pane_ = new RetroPane({
        [this]() { syncChrome(); },
        nullptr
    });
    root->addView(pane_);

    auto* frame = new brls::AppletFrame(root);
    frame->setHeaderVisibility(brls::Visibility::GONE);
    frame->setFooterVisibility(brls::Visibility::VISIBLE);
    return frame;
}

void RetroConsolesView::onContentAvailable() {
    registerAction("", brls::ControllerButton::BUTTON_LB, [](brls::View*) {
        return true;
    }, true);
    registerAction("", brls::ControllerButton::BUTTON_RB, [](brls::View*) {
        hb::showPcSection();
        return true;
    }, true);
    registerAction("app/actions/search"_i18n, brls::ControllerButton::BUTTON_X, [this](brls::View*) {
        if (pane_) pane_->handleSearch();
        return true;
    });
    registerAction("app/retro/emulators_action"_i18n, brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        if (pane_) pane_->handleSecondary();
        return true;
    });
    registerAction("app/retro/action_update_bases"_i18n, brls::ControllerButton::BUTTON_BACK, [this](brls::View*) {
        if (pane_) pane_->handleRefresh();
        return true;
    });

    syncChrome();
    if (pane_ && pane_->defaultFocusView()) {
        brls::Application::giveFocus(pane_->defaultFocusView());
    }
}

void RetroConsolesView::syncChrome() {
    if (pane_ && statsHint_) statsHint_->setText(pane_->headerStats());
}

void RetroConsolesView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    if (resetState && pane_) pane_->onActivated();
}

void RetroConsolesView::onResume() {
    brls::Activity::onResume();
    if (pane_) pane_->onResumePane();
}

} // namespace ui
