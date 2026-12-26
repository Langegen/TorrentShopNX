#include "GameDetailView.hpp"
#include "CatalogView.hpp"
#include "CollectionGamesView.hpp"
#include "CompanionInstallDialog.hpp"
#include "LibraryView.hpp"
#include "PcCatalogView.hpp"
#include "RetroCatalogView.hpp"
#include "RetroConsoleHubView.hpp"
#include "RetroEmulatorsView.hpp"
#include "RetroVariantPickerDialog.hpp"
#include "style/UiTokens.hpp"
#include "../utils/string_utils.h"
#include "../utils/metadata_locale.h"
#include "ThemeManager.hpp"
#include "FileSelectView.hpp"
#include "DownloadUiManager.hpp"
#include "../download/hbp_receiver.hpp"
#include "DownloadsView.hpp"
#include "FavoritesManager.hpp"
#include "ScreenshotViewer.hpp"
#include "QrCodeView.hpp"
#include "PortInstallFlow.hpp"
#include "../catalog/collections_manager.h"
#include "../catalog/filter_manager.hpp"
#include "../catalog/retro_catalog_manager.h"
#include "../catalog/retro_catalog_normalizer.hpp"
#include "../catalog/installed_retro_games.h"
#include "../catalog/release_finder.h"
#include "../catalog/game_version.hpp"
#include "../catalog/modcd_index.hpp"
#include "../config/config.h"
#include "../installer/PortInstallPlanner.hpp"
#include "../installer/installed_ports.h"
#include "../utils/file_ops.h"
#include <yoga/Yoga.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <vector>

namespace ui {

namespace {

// Download button of a game that is already on the console: green, so the
// card reads "you have this" before the label is read.
const brls::ButtonStyle BUTTONSTYLE_INSTALLED = {
    .shadowType              = brls::ShadowType::GENERIC,
    .hideHighlightBackground = true,

    .highlightPadding = "brls/button/primary_highlight_padding",
    .borderThickness  = "",

    .enabledBackgroundColor = "tsnx/button/installed_background",
    .enabledLabelColor      = "tsnx/button/installed_text",
    .enabledBorderColor     = "",

    .disabledBackgroundColor = "brls/button/primary_disabled_background",
    .disabledLabelColor      = "brls/button/primary_disabled_text",
    .disabledBorderColor     = "",
};

// Characters, not bytes, of a UTF-8 string.
size_t utf8Length(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

// ".NSZ (сжато ~87%, установленный объём 1.00 ГБ)" -> "NSZ · 1.00 ГБ after
// install": the compression ratio says little, and the full text needed a
// row of its own. Anything after the brackets (", чужое", "[DEMO]") stays;
// other formats are returned unchanged.
std::string compactImageFormat(const std::string& raw) {
    size_t p = 0;
    while (p < raw.size() && std::isspace(static_cast<unsigned char>(raw[p]))) ++p;
    if (p < raw.size() && raw[p] == '.') ++p;
    if (raw.size() < p + 3) return raw;
    std::string fmt = raw.substr(p, 3);
    for (char& c : fmt) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (fmt != "NSZ" && fmt != "XCZ") return raw;
    size_t open = raw.find_first_not_of(" \t", p + 3);
    if (open == std::string::npos || raw[open] != '(') return raw;
    size_t close = raw.find(')', open);
    if (close == std::string::npos) return raw;
    const std::string inner = raw.substr(open + 1, close - open - 1);

    // Installed size: a number followed by GB/MB in Latin or Cyrillic
    std::string size;
    static const char* kUnits[] = {"GB", "MB", "\xD0\x93\xD0\x91", "\xD0\x9C\xD0\x91",      // ГБ МБ
                                   "\xD0\x93\xD0\xB1", "\xD0\x9C\xD0\xB1"};                 // Гб Мб
    for (size_t i = 0; i < inner.size() && size.empty(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(inner[i]))) continue;
        size_t j = i;
        while (j < inner.size() && (std::isdigit(static_cast<unsigned char>(inner[j])) || inner[j] == '.' || inner[j] == ',')) ++j;
        size_t u = j;
        while (u < inner.size() && inner[u] == ' ') ++u;
        for (const char* unit : kUnits) {
            if (inner.compare(u, std::strlen(unit), unit) == 0) {
                size = inner.substr(i, j - i) + " " + unit;
                break;
            }
        }
        i = j;
    }

    std::string out = size.empty() ? fmt : brls::getStr("app/detail_meta/format_installed", fmt, size);
    std::string rest = raw.substr(close + 1);
    while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front()))) rest.erase(rest.begin());
    while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.back()))) rest.pop_back();
    if (!rest.empty()) out += (rest[0] == ',' ? "" : " ") + rest;
    return out;
}

} // namespace

class ScrollAndFocusController : public brls::View {
public:
    ScrollAndFocusController(brls::ScrollingFrame* targetScroll, brls::Button* btnDownload)
        : targetScroll_(targetScroll),
          btnDownload_(btnDownload) {
        setHeight(0);
        setWidth(0);
    }
    
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override {
        if (!targetScroll_) return;
        
        brls::View* currentFocus = brls::Application::getCurrentFocus();
        if (!currentFocus) return;
        
        // Only scroll for focus inside this pane, including nested screenshots.
        auto* ancestor = currentFocus;
        while (ancestor && ancestor != targetScroll_) ancestor = ancestor->getParent();
        if (ancestor) {
            auto& state = brls::Application::getControllerState();
            float leftY = state.axes[brls::LEFT_Y];
            float rightY = state.axes[brls::RIGHT_Y];
            float leftX = state.axes[brls::LEFT_X];

            // If focus is directly on the scrollable container and left stick is pushed left, return to action buttons
            if (currentFocus == targetScroll_ && leftX < -0.4f) {
                brls::Application::giveFocus(btnDownload_);
                return;
            }
            
            float currentOffset = targetScroll_->getContentOffsetY();
            float contentHeight = 0;
            if (!targetScroll_->getChildren().empty()) {
                contentHeight = targetScroll_->getChildren().front()->getHeight();
            }
            float viewHeight = targetScroll_->getHeight();
            float maxOffset = contentHeight - viewHeight;
            if (maxOffset < 0) maxOffset = 0;
            
            float delta = 0.0f;
            // Both Left stick Y and Right stick Y scroll smoothly when in right column
            if (std::abs(leftY) > 0.15f) {
                delta += leftY * 14.0f;
            } else if (std::abs(rightY) > 0.15f) {
                delta += rightY * 14.0f;
            }
            
            if (delta != 0.0f) {
                float newOffset = currentOffset + delta;
                if (newOffset < 0) newOffset = 0;
                if (newOffset > maxOffset) newOffset = maxOffset;
                if (newOffset != currentOffset) {
                    targetScroll_->setContentOffsetY(newOffset, false);
                }
            }
        }
    }
    
private:
    brls::ScrollingFrame* targetScroll_;
    brls::Button* btnDownload_;
};

GameDetailView::GameDetailView(const Game& game, const std::string& retro_console_id, uint64_t handoff_context)
    : game_(game), handoffContext_(handoff_context), retro_console_id_(retro_console_id) {
}

GameDetailView::~GameDetailView() {
    if (imageToken) *imageToken = false;
    if (alive_) *alive_ = false;
}

void GameDetailView::rebuildMetaBox() {
    if (!metaBox) return;
    const std::string locale = brls::Application::getLocale();

    const bool useVariant = hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size();
    const RetroVariant* rv = useVariant ? &game_.variants[selectedVariantIdx_] : nullptr;

    const std::string activeVoice = (rv && !rv->voice.empty()) ? rv->voice : game_.voice_lang;
    const std::string activeIface = (rv && !rv->lang.empty()) ? rv->lang : game_.interface_lang;
    const std::string activeFmt = (rv && !rv->format.empty()) ? rv->format : game_.image_format;
    const std::string activeTopic = (rv && !rv->topic_id.empty()) ? rv->topic_id : game_.topic_id;
    const std::string activeSize = (rv && !rv->size.empty()) ? rv->size : game_.size;

    struct MetaItem { std::string caption, value; bool wide; };
    std::vector<MetaItem> meta;
    auto addMeta = [&meta](const char* captionKey, const std::string& value, bool wide = false) {
        if (!util::isPlaceholderValue(value)) meta.push_back({brls::getStr(captionKey), value, wide});
    };
    addMeta("app/detail_meta/developer", game_.developer);
    addMeta("app/detail_meta/publisher", game_.publisher);
    addMeta("app/detail_meta/release", util::formatMetadataDate(game_.year, locale));
    addMeta("app/detail_meta/voice", activeVoice);

    const auto statsData = catalog::GameStatsManager::instance().getAnyStats(activeTopic);
    if (statsData && (statsData->seeds >= 0 || statsData->downloads >= 0)) {
        addMeta("app/detail_meta/torrent",
                brls::getStr("app/detail_meta/torrent_value",
                             std::to_string(std::max(0, statsData->seeds)),
                             std::to_string(std::max(0, statsData->leeches)),
                             std::to_string(std::max<int64_t>(0, statsData->downloads))));
        addMeta("app/detail_meta/added", util::formatMetadataDate(
            util::metadataDateFromTimestamp(statsData->registered_at), locale));
    }
    addMeta("app/detail_meta/version", catalog::versionLabel(game_.version, game_.update_version));
    // Keep complete interface/text language and any catalog-provided notes visible,
    // enriched with any extra languages discovered from TitleDB.
    std::string ifaceDisplay = util::isPlaceholderValue(activeIface) ? std::string() : activeIface;
    if (!rv && !util::isPlaceholderValue(game_.languages)) {
        const std::string uiLow = util::toLowerUtf8(locale);
        const bool chineseUi = uiLow.rfind("zh", 0) == 0;
        const bool traditionalUi = (uiLow == "zh-hant" || uiLow == "zh-tw" || uiLow == "zh-hk" || uiLow == "zh-mo");
        const auto ifaceMask = util::isPlaceholderValue(game_.interface_lang)
                                   ? util::LanguageMask(0)
                                   : util::metadataLanguageMask(util::toLowerUtf8(game_.interface_lang));
        const auto langsMask = util::metadataLanguageMask(util::toLowerUtf8(game_.languages));
        const auto extraMask = langsMask & ~ifaceMask & ~util::LangMulti;
        const std::string extraText = util::formatLanguageMaskList(extraMask, chineseUi, traditionalUi);
        if (!extraText.empty()) {
            if (ifaceDisplay.empty()) ifaceDisplay = extraText;
            else ifaceDisplay += " (+ " + extraText + ")";
        }
    }
    addMeta("app/detail_meta/interface", ifaceDisplay, utf8Length(ifaceDisplay) > 40);
    // Last; only a still long value gets a row of its own
    const std::string format = compactImageFormat(activeFmt);
    std::string fmtAndSize = format;
    if (rv && !activeSize.empty()) {
        fmtAndSize = fmtAndSize.empty() ? activeSize : (fmtAndSize + " · " + activeSize);
    }
    addMeta("app/detail_meta/format", fmtAndSize, utf8Length(fmtAndSize) > 40);

    metaBox->clearViews();
    if (meta.empty()) {
        metaBox->setVisibility(brls::Visibility::GONE);
    } else {
        metaBox->setVisibility(brls::Visibility::VISIBLE);
        metaBox->setBackgroundColor(style::cardBg());
        metaBox->setBorderThickness(1.0f);
        metaBox->setBorderColor(style::cardBorder());
        brls::Box* row = nullptr;
        int inRow = 2;
        for (size_t i = 0; i < meta.size(); ++i) {
            if (inRow >= 2 || meta[i].wide) {
                inRow = 0;
                row = new brls::Box();
                row->setAxis(brls::Axis::ROW);
                row->setWidthPercentage(100.0f);
                row->setMarginBottom(14.0f);
                metaBox->addView(row);
            }
            brls::Box* cell = new brls::Box();
            cell->setAxis(brls::Axis::COLUMN);
            cell->setWidthPercentage(meta[i].wide ? 100.0f : 50.0f);
            inRow += meta[i].wide ? 2 : 1;
            cell->setPaddingRight(16.0f);

            brls::Label* cap = new brls::Label();
            cap->setText(meta[i].caption);
            cap->setFontSize(style::kFontCaption);
            cap->setTextColor(style::textSecondary());
            cap->setSingleLine(true);
            cell->addView(cap);

            brls::Label* val = new brls::Label();
            val->setText(meta[i].value);
            val->setLineHeight(1.25f);
            val->setFontSize(style::kFontBody + 1.0f);
            val->setTextColor(style::textPrimary());
            val->setMarginTop(3.0f);
            val->setMaxLines(meta[i].wide ? 0 : 2);
            val->setAutoAnimate(false);
            cell->addView(val);
            row->addView(cell);
        }
    }
}

void GameDetailView::onContentAvailable() {
    imageToken = std::make_shared<bool>(true);
    alive_ = std::make_shared<bool>(true);
    // Fill text and images
    const std::string locale = brls::Application::getLocale();
    if (retro_console_id_.empty()) {
        retro_console_id_ = getRetroConsoleId(game_);
    }
    hasRetroVariants_ = !retro_console_id_.empty() && !game_.variants.empty();
    if (hasRetroVariants_) {
        selectedVariantIdx_ = catalog::retro::pickDefaultVariantIndex(game_, locale);
    }

    title->setText(retro_console_id_.empty() ? cleanTitle(game_.title) : cleanRetroTitle(game_.title));
    setImageFromHTTPS(cover, game_.cover, imageToken,
                      retro_console_id_.empty() ? "romfs:/img/cover_blank.png" : "romfs:/img/retro_cover_placeholder.png",
                      false, "", -1, -1, 2000000, true);
    
    rebuildMetaBox();

    if (coverFrame) {
        coverFrame->setShadowType(brls::ShadowType::GENERIC);
        coverFrame->setShadowVisibility(true);
    }

    // Clean description (remove leading ': ')
    std::string desc = game_.description;
    if (desc.size() >= 2 && desc.substr(0, 2) == ": ") {
        desc = desc.substr(2);
    }
    if (util::isPlaceholderValue(desc)) {
        description->setVisibility(brls::Visibility::GONE);
        if (descriptionHeader) descriptionHeader->setVisibility(brls::Visibility::GONE);
    } else {
        description->setText(desc);
    }
    
    // Dynamic Badges (Console, Genres & Languages)
    if (badgesBox) {
        YGNodeStyleSetFlexWrap(badgesBox->getYGNode(), YGWrapWrap);
    }

    if (!retro_console_id_.empty()) {
        const auto* cInfo = catalog::RetroCatalogManager::instance().getConsole(retro_console_id_);
        brls::Box* cBadge = new brls::Box();
        cBadge->setPadding(5, 10, 5, 10);
        cBadge->setMarginRight(10);
        cBadge->setMarginBottom(10);
        NVGcolor col = cInfo ? cInfo->color : nvgRGB(80, 80, 80);
        cBadge->setBackgroundColor(col);
        cBadge->setCornerRadius(6);

        brls::Label* cLabel = new brls::Label();
        cLabel->setText(cInfo ? cInfo->name : retro_console_id_);
        cLabel->setFontSize(14);
        cLabel->setTextColor(nvgRGB(255, 255, 255));
        cBadge->addView(cLabel);
        if (cInfo) {
            attachBadgeTap(cBadge, [info = *cInfo]() {
                brls::Application::pushActivity(new RetroConsoleHubView(info));
            });
        }

        badgesBox->addView(cBadge);

        bool isTico = catalog::RetroCatalogManager::instance().getRoute(retro_console_id_) == catalog::RetroRoute::Tico;
        std::string emuText = catalog::RetroCatalogManager::instance().getRunnerLabel(retro_console_id_);

        if (!emuText.empty()) {
            brls::Box* emuBadge = new brls::Box();
            emuBadge->setPadding(5, 10, 5, 10);
            emuBadge->setMarginRight(10);
            emuBadge->setMarginBottom(10);
            emuBadge->setBackgroundColor(isTico ? nvgRGB(124, 77, 255) : nvgRGB(50, 120, 200));
            emuBadge->setCornerRadius(6);

            brls::Label* emuLabel = new brls::Label();
            emuLabel->setText(emuText);
            emuLabel->setFontSize(14);
            emuLabel->setTextColor(nvgRGB(255, 255, 255));
            emuBadge->addView(emuLabel);
            attachBadgeTap(emuBadge, []() {
                brls::Application::pushActivity(new RetroEmulatorsView());
            });

            badgesBox->addView(emuBadge);
        }

        if (isRomsetGame(game_)) {
            brls::Box* setBadge = new brls::Box();
            setBadge->setPadding(5, 10, 5, 10);
            setBadge->setMarginRight(10);
            setBadge->setMarginBottom(10);
            setBadge->setBackgroundColor(nvgRGB(230, 130, 20)); // Amber
            setBadge->setCornerRadius(6);

            brls::Label* setLabel = new brls::Label();
            setLabel->setText("app/detail/compilation_badge"_i18n);
            setLabel->setFontSize(14);
            setLabel->setTextColor(nvgRGB(255, 255, 255));
            setBadge->addView(setLabel);
            if (cInfo) {
                catalog::FilterSortState st;
                st.onlyRomsets = true;
                attachBadgeTap(setBadge, [info = *cInfo, st]() {
                    brls::Application::pushActivity(new RetroCatalogView(info, st, "app/retro/sec_romsets"_i18n));
                });
            }

            badgesBox->addView(setBadge);

            btnDownload->setText("app/detail/download_romset_btn"_i18n);
        } else {
            btnDownload->setText("app/detail/download_rom"_i18n);
        }

        if (hasRetroVariants_ && game_.variants.size() > 1) {
            auto* verBadge = new brls::Box();
            verBadge->setPadding(5, 10, 5, 10);
            verBadge->setMarginRight(10);
            verBadge->setMarginBottom(10);
            verBadge->setBackgroundColor(nvgRGB(30, 136, 229));
            verBadge->setCornerRadius(6);

            auto* verLabel = new brls::Label();
            verLabel->setText(brls::getStr("app/retro/badge_versions_fmt", std::to_string(game_.variants.size())));
            verLabel->setFontSize(14);
            verLabel->setTextColor(nvgRGB(255, 255, 255));
            verBadge->addView(verLabel);
            attachBadgeTap(verBadge, [this]() {
                RetroVariantPickerDialog::open(game_, retro_console_id_, selectedVariantIdx_, [this](size_t newIdx) {
                    if (newIdx < game_.variants.size()) {
                        selectedVariantIdx_ = newIdx;
                        applySelectedRetroVariant();
                    }
                });
            });
            badgesBox->addView(verBadge);
        }

        if (hasRetroVariants_ && catalog::retro::hasHackVariant(game_)) {
            auto* hackBadge = new brls::Box();
            hackBadge->setPadding(5, 10, 5, 10);
            hackBadge->setMarginRight(10);
            hackBadge->setMarginBottom(10);
            hackBadge->setBackgroundColor(nvgRGB(147, 51, 234));
            hackBadge->setCornerRadius(6);

            auto* hackLabel = new brls::Label();
            hackLabel->setText("app/retro/badge_hack"_i18n);
            hackLabel->setFontSize(14);
            hackLabel->setTextColor(nvgRGB(255, 255, 255));
            hackBadge->addView(hackLabel);
            if (cInfo) {
                catalog::FilterSortState st;
                st.onlyHacks = true;
                attachBadgeTap(hackBadge, [info = *cInfo, st]() {
                    brls::Application::pushActivity(new RetroCatalogView(info, st, "app/retro/hub_hacks"_i18n));
                });
            }
            badgesBox->addView(hackBadge);
        }
    }

    // PC Games badges
    if (isPcGame(game_)) {
        isPcRelease_ = true;
        btnDownload->setText("app/detail/download_btn"_i18n);

        brls::Box* pcBadge = new brls::Box();
        pcBadge->setPadding(5, 10, 5, 10);
        pcBadge->setMarginRight(10);
        pcBadge->setMarginBottom(10);
        pcBadge->setBackgroundColor(nvgRGB(30, 136, 229)); // Blue
        pcBadge->setCornerRadius(6);

        brls::Label* pcLabel = new brls::Label();
        pcLabel->setText("app/pc/badge_pc"_i18n);
        pcLabel->setFontSize(14);
        pcLabel->setTextColor(nvgRGB(255, 255, 255));
        pcBadge->addView(pcLabel);
        attachBadgeTap(pcBadge, []() {
            brls::Application::pushActivity(new PcCatalogView());
        });
        badgesBox->addView(pcBadge);

        if (isPortablePcGame(game_)) {
            brls::Box* portBadge = new brls::Box();
            portBadge->setPadding(5, 10, 5, 10);
            portBadge->setMarginRight(10);
            portBadge->setMarginBottom(10);
            portBadge->setBackgroundColor(nvgRGB(230, 124, 115)); // Portable Orange
            portBadge->setCornerRadius(6);

            brls::Label* portLabel = new brls::Label();
            portLabel->setText("app/pc/badge_portable"_i18n);
            portLabel->setFontSize(14);
            portLabel->setTextColor(nvgRGB(255, 255, 255));
            portBadge->addView(portLabel);
            catalog::FilterSortState st;
            st.onlyPortable = true;
            attachBadgeTap(portBadge, [this, st]() {
                openFilteredCatalog(st, "app/pc/badge_portable"_i18n);
            });
            badgesBox->addView(portBadge);
        }
    }

    // Add language badge
    // Same text and color as the catalog cards
    const std::string badgeLocale = getActiveBadgeLocale();
    GameLangBadge langInfo = getGameLangBadge(game_, badgeLocale, locale);
    if (!langInfo.text.empty()) {
        brls::Box* langBadge = new brls::Box();
        langBadge->setPadding(5, 10, 5, 10);
        langBadge->setMarginRight(10);
        langBadge->setMarginBottom(10);
        langBadge->setBackgroundColor(langInfo.color);
        langBadge->setCornerRadius(6);

        brls::Label* langLabel = new brls::Label();
        langLabel->setText(langInfo.text);
        langLabel->setFontSize(14);
        langLabel->setTextColor(nvgRGB(255, 255, 255));
        langBadge->addView(langLabel);

        const auto langFilter = catalog::languageFilterForBadge(game_, badgeLocale);
        if (langFilter != catalog::LanguageFilter::ALL) {
            catalog::FilterSortState st;
            st.lang = langFilter;
            st.langs = {langFilter};
            const std::string headerLabel = catalog::languageFilterHeaderLabel(langFilter, langInfo.text);
            attachBadgeTap(langBadge, [this, st, headerLabel]() {
                openFilteredCatalog(st, headerLabel);
            });
        }

        badgesBox->addView(langBadge);
    }
    
    // Add genre badges
    std::vector<catalog::DisplayGenreBadge> displayBadges = catalog::getDisplayGenreBadgeItems(game_.genre);
    for (const auto& badge : displayBadges) {
        if (util::isPlaceholderValue(badge.label)) continue;
        brls::Box* gBadge = new brls::Box();
        gBadge->setPadding(5, 10, 5, 10);
        gBadge->setMarginRight(10);
        gBadge->setMarginBottom(10);
        gBadge->setBackgroundColor(ThemeManager::instance().getAccentDimColor());
        gBadge->setBorderThickness(1.0f);
        gBadge->setBorderColor(ThemeManager::instance().getCardBorderColor());
        gBadge->setCornerRadius(6);

        brls::Label* gLabel = new brls::Label();
        gLabel->setText(badge.label);
        gLabel->setFontSize(14);
        gLabel->setTextColor(ThemeManager::instance().getAccentColor());
        gBadge->addView(gLabel);

        if (isHomebrewGame(game_) && !badge.isCanonical && catalog::isHomebrewGenreTag(badge.filterId)) {
            attachBadgeTap(gBadge, [this]() {
                openFilteredCatalog(catalog::FilterSortState{}, "");
            });
        } else {
            catalog::FilterSortState st;
            st.genre = badge.filterId;
            st.genres = {badge.filterId};
            attachBadgeTap(gBadge, [this, st, label = badge.label]() {
                openFilteredCatalog(st, label);
            });
        }

        badgesBox->addView(gBadge);
    }

    // Add multiplayer badge
    if (!game_.multiplayer.empty()) {
        std::string mp = game_.multiplayer;
        if (!util::isPlaceholderValue(mp) && catalog::parseMaxPlayers(mp) > 1) {
            brls::Box* mpBadge = new brls::Box();
            mpBadge->setPadding(5, 10, 5, 10);
            mpBadge->setMarginRight(10);
            mpBadge->setMarginBottom(10);
            mpBadge->setBackgroundColor(style::isLight() ? nvgRGB(232, 236, 242) : nvgRGBA(255, 255, 255, 20));
            mpBadge->setBorderThickness(1.0f);
            mpBadge->setBorderColor(style::cardBorder());
            mpBadge->setCornerRadius(6);

            brls::Label* mpLabel = new brls::Label();
            mpLabel->setText(std::string("\uE7FB ") + mp); // people icon + player count
            mpLabel->setFontSize(14);
            mpLabel->setTextColor(style::textSecondary());
            mpBadge->addView(mpLabel);

            const auto pf = catalog::playersFilterForMultiplayer(mp);
            if (pf != catalog::PlayersFilter::ALL) {
                catalog::FilterSortState st;
                st.players = pf;
                st.playersList = {pf};
                const auto playerNames = catalog::getPlayerFilterNames();
                const size_t pfIdx = static_cast<size_t>(pf);
                const std::string mpHeader = (pfIdx < playerNames.size()) ? playerNames[pfIdx] : mp;
                attachBadgeTap(mpBadge, [this, st, mpHeader]() {
                    openFilteredCatalog(st, mpHeader);
                });
            }

            badgesBox->addView(mpBadge);
        }
    }
    
    // Screenshots Horizontal Scroll
    brls::View* firstScr = nullptr;
    if (game_.screenshots.empty()) {
        screenshotsContainer->setVisibility(brls::Visibility::GONE);
    } else {
        screenshotsContainer->setVisibility(brls::Visibility::VISIBLE);
        for (size_t i = 0; i < game_.screenshots.size(); ++i) {
            const auto& scrUrl = game_.screenshots[i];
            if (scrUrl.empty()) continue;
            brls::Image* scrImg = new brls::Image();
            scrImg->setWidth(240); // 16:9 ratio
            scrImg->setHeight(135);
            scrImg->setMarginRight(15);
            scrImg->setScalingType(brls::ImageScalingType::FILL);
            scrImg->setCornerRadius(6);
            scrImg->setFocusable(true);
            scrImg->registerClickAction([this, i](brls::View* view) {
                brls::Application::pushActivity(new ScreenshotViewer(game_.screenshots, i));
                return true;
            });
            
            // Allow D-pad down/up to scroll the description while on any screenshot
            scrImg->registerAction("", brls::ControllerButton::BUTTON_DOWN, [this](brls::View*) {
                float contentHeight = (!scroll->getChildren().empty()) ? scroll->getChildren().front()->getHeight() : 0;
                float maxOffset = contentHeight - scroll->getHeight();
                if (maxOffset > 0) {
                    float currentOffset = scroll->getContentOffsetY();
                    float newOffset = std::min(maxOffset, currentOffset + 60.0f);
                    scroll->setContentOffsetY(newOffset, true);
                }
                return true;
            }, true, true, brls::SOUND_NONE);

            scrImg->registerAction("", brls::ControllerButton::BUTTON_UP, [this](brls::View*) {
                float currentOffset = scroll->getContentOffsetY();
                if (currentOffset > 0) {
                    float newOffset = std::max(0.0f, currentOffset - 60.0f);
                    scroll->setContentOffsetY(newOffset, true);
                    return true;
                }
                brls::Application::giveFocus(btnDownload);
                return true;
            }, true, true, brls::SOUND_NONE);

            // B on any screenshot returns focus to the left action buttons
            scrImg->registerAction("", brls::ControllerButton::BUTTON_B, [this](brls::View*) {
                brls::Application::giveFocus(btnDownload);
                return true;
            }, true, true, brls::SOUND_CLICK);

            if (i == 0) {
                // Moving left from the first screenshot explicitly returns to download button
                scrImg->registerAction("", brls::ControllerButton::BUTTON_LEFT, [this](brls::View*) {
                    brls::Application::giveFocus(btnDownload);
                    return true;
                }, true, true, brls::SOUND_NONE);
                scrImg->setCustomNavigationRoute(brls::FocusDirection::LEFT, btnDownload);
                firstScr_ = scrImg;
            }

            setImageFromHTTPS(scrImg, scrUrl, imageToken, "romfs:/img/cover_blank.png", false, "", -1, -1, 1900000 - static_cast<int>(i) * 10, false);
            screenshotsBox->addView(scrImg);
            if (!firstScr) {
                firstScr = scrImg;
            }
        }
    }
    
    // Buttons Actions
    const bool isPortRelease = retro_console_id_.empty() && (isHomebrewGame(game_) || isHomebrewPort(game_));
    isPcRelease_ = isPcGame(game_) && !isPortRelease;
    isSwitchRelease_ = retro_console_id_.empty() && !isPortRelease && !isPcRelease_ && catalog::releaseAppId(game_) != 0;
#ifdef __SWITCH__
    // Add a discoverable entry without changing the existing Download action.
    handoffCandidate_ = btnHbpDetail && !game_.magnet.empty() && retro_console_id_.empty() &&
        !isPortRelease && !isPcRelease_ && !catalog::releaseAppIds(game_).empty();
    if (handoffCandidate_) {
        btnHbpDetail->registerClickAction([this, alive = alive_](brls::View*) {
            if (!*alive || paused_ || btnHbpDetail->getVisibility() != brls::Visibility::VISIBLE) return true;
            if (!download::hbp::receiverAvailable()) {
                updateHandoffButton(false);
                return true;
            }
            brls::Application::pushActivity(new FileSelectView(game_, "", true, true, handoffContext_));
            return true;
        });
    }
#endif
    if (isPortRelease || !retro_console_id_.empty() || isPcRelease_) {
        // Ports, retro games, and PC games: picking files by hand is on X
        btnDownload->registerAction("app/detail/select_files_btn"_i18n, brls::ControllerButton::BUTTON_X,
                                    [this, isPortRelease](brls::View*) {
            if (isPortRelease && catalog::portReleaseHash(game_.magnet).empty()) {
                brls::Application::notify("app/library/badge_no_update_download"_i18n);
                return true;
            }
            if (hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size()) {
                Game vGame = catalog::retro::buildGameForVariant(game_, game_.variants[selectedVariantIdx_], retro_console_id_);
                brls::Application::pushActivity(new FileSelectView(vGame, retro_console_id_));
            } else {
                brls::Application::pushActivity(new FileSelectView(game_, retro_console_id_));
            }
            return true;
        });
    } else {
        // Switch games: X is "Download without installing" (saves raw NSPs/NSZs to SD card)
        btnDownload->registerAction("app/detail/download_no_install_btn"_i18n, brls::ControllerButton::BUTTON_X,
                                    [this](brls::View*) {
            brls::Application::pushActivity(new FileSelectView(game_, "", true /* no_install */, false, handoffContext_));
            return true;
        });
    }

    btnDownload->registerClickAction([this, isPortRelease](brls::View* view) {
        if (isPcRelease_) {
            auto* dialog = new brls::Dialog(cleanTitle(game_.title));
            dialog->setCancelable(true);
            dialog->addButton("app/pc/download_all"_i18n, [this]() {
                ui::DownloadManager::instance().addDownload(game_, {}, -1, "");
                brls::sync([]() {
                    brls::Application::pushActivity(new ui::DownloadsView());
                });
            });
            dialog->addButton("app/pc/select_files"_i18n, [this]() {
                brls::Application::pushActivity(new FileSelectView(game_));
            });
            dialog->addButton("app/common/cancel"_i18n, []() {});
            dialog->open();
            return true;
        }
        // Ports: "Download" starts the installer straight away (file list ->
        // version -> where files go). "Files only" is offered in that preview.
        if (isPortRelease) {
            if (!ui::isPortInstalled(game_)) {
                ui::startPortInstallFlow(game_);
                return true;
            }
            std::string summary = cleanTitle(game_.title) + "\n\n" +
                brls::getStr("app/ports/installed_release", portInstalledVersion_.empty() ? "—" : portInstalledVersion_) +
                "\n" + brls::getStr("app/ports/release_version", game_.version.empty() ? "—" : game_.version);
            if (!portInstalledVariant_.empty()) {
                summary += "\n" + brls::getStr("app/ports/preview_variant", portInstalledVariant_);
            }
            if (portInstalledAt_ > 0) {
                char date[32];
                std::tm* time = std::localtime(&portInstalledAt_);
                if (time && std::strftime(date, sizeof(date), "%d.%m.%Y", time) > 0)
                    summary += "\n" + brls::getStr("app/ports/library_installed_on", date);
            }
            summary += "\n\n" + portUpdateStatusText(portUpdateStatus_);
            const std::string hint = portUpdateStatusHint(portUpdateStatus_);
            if (!hint.empty()) summary += "\n" + hint;
            auto* content = new brls::Box(brls::Axis::COLUMN);
            content->setWidth(720);
            content->setPadding(30, 36, 24, 36);
            auto* label = new brls::Label();
            label->setSingleLine(false);
            label->setIsWrapping(true);
            label->setFontSize(18);
            label->setText(summary);
            content->addView(label);
            auto* dialog = new brls::Dialog(content);
            dialog->setCancelable(true);
            if (portUpdateNeedsReview(portUpdateStatus_)) {
                const auto action = portUpdateStatus_ == catalog::PortUpdateStatus::ReleaseChanged
                    ? "app/ports/review_update_btn"_i18n : "app/ports/update_btn"_i18n;
                dialog->addButton(action, [game = game_]() { ui::startPortInstallFlow(game); });
            }
            auto alive = alive_;
            dialog->addButton("app/ports/uninstall_btn"_i18n, [this, alive]() {
                ui::confirmPortUninstall(game_, [this, alive](bool ok) {
                    if (ok && alive && *alive && btnDownload) {
                        applyPortInstalledState(installer::InstalledPort{}, false);
                    }
                });
            });
            dialog->addButton("app/common/cancel"_i18n, []() {});
            dialog->open();
            return true;
        }

        if (!retro_console_id_.empty()) {
            Game targetGame = game_;
            std::string filePath;
            if (hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size()) {
                const auto& rv = game_.variants[selectedVariantIdx_];
                targetGame = catalog::retro::buildGameForVariant(game_, rv, retro_console_id_);
                filePath = rv.file_path;
            }
            const std::string installKey = targetGame.topic_id;
            auto startDownload = [this, targetGame, filePath]() {
                ui::DownloadManager::instance().addDownload(targetGame, {}, -1, filePath, retro_console_id_);
                brls::sync([]() {
                    brls::Application::pushActivity(new ui::DownloadsView());
                });
            };
            const std::string presentKey = (hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size())
                ? catalog::InstalledRetroGames::instance().findInstalledVariantKey(game_, game_.variants[selectedVariantIdx_])
                : (catalog::InstalledRetroGames::instance().isPresentOnCard(installKey)
                    ? catalog::InstalledRetroGames::keyFor(installKey, targetGame.title)
                    : std::string());
            if (presentKey.empty()) {
                startDownload();
                return true;
            }
            auto* dialog = new brls::Dialog(cleanRetroTitle(targetGame.title) + "\n\n" + "app/retro/game_on_sd"_i18n);
            dialog->setCancelable(true);
            dialog->addButton("app/retro/btn_download_again"_i18n, startDownload);
            dialog->addButton("app/retro/btn_remove_from_sd"_i18n, [this]() {
                brls::sync([this]() { confirmRetroRemoval(); });
            });
            dialog->addButton("app/common/cancel"_i18n, []() {});
            dialog->open();
            return true;
        }

        brls::Application::pushActivity(new FileSelectView(game_, "", false, false, handoffContext_));
        return true;
    });
    
    if (btnVersion) {
        if (hasRetroVariants_ && game_.variants.size() > 1) {
            btnVersion->setVisibility(brls::Visibility::VISIBLE);
            btnVersion->registerClickAction([this](brls::View*) {
                RetroVariantPickerDialog::open(game_, retro_console_id_, selectedVariantIdx_, [this](size_t newIdx) {
                    if (newIdx < game_.variants.size()) {
                        selectedVariantIdx_ = newIdx;
                        applySelectedRetroVariant();
                    }
                });
                return true;
            });
            applySelectedRetroVariant();
        } else {
            btnVersion->setVisibility(brls::Visibility::GONE);
        }
    }

    btnFavorite->registerClickAction([this](brls::View* view) {
        catalog::FavoritesManager::instance().toggleFavorite(game_);
        updateFavoriteButton();
        return true;
    });
    
    btnQr->registerClickAction([this](brls::View* view) {
        std::string activeUrl = game_.url;
        if (hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size() &&
            !game_.variants[selectedVariantIdx_].url.empty()) {
            activeUrl = game_.variants[selectedVariantIdx_].url;
        }
        if (activeUrl.empty()) {
            brls::Application::notify("app/detail/qr_no_url"_i18n);
            return true;
        }

        QrDialog::open("app/detail/torrent_link_btn"_i18n, activeUrl, "app/detail/qr_hint"_i18n);
        return true;
    });
    
    // Gamepad quick-favorites shortcut (hidden from footer; Favorite button is already on screen)
    this->registerAction("app/actions/toggle_favorite"_i18n, brls::ControllerButton::BUTTON_Y, [this](brls::View* view) {
        catalog::FavoritesManager::instance().toggleFavorite(game_);
        updateFavoriteButton();
        return true;
    }, true);

    // Assign favorite tags (auto-adds game to favorites if not added yet)
    this->registerAction("app/favorites/action_tags"_i18n, brls::ControllerButton::BUTTON_START, [this](brls::View* view) {
        auto& fm = catalog::FavoritesManager::instance();
        if (!fm.isFavorite(game_)) {
            fm.addFavorite(game_);
            updateFavoriteButton();
        }
        ui::openFavoriteTagsDialog(game_, [this]() {
            updateFavoriteButton();
        });
        return true;
    });
    
    // Update initial button state
    updateFavoriteButton();

    ScrollAndFocusController* scrollController = new ScrollAndFocusController(scroll, btnDownload);
    contentBox->addView(scrollController);

    // Configure scroll container navigation and actions to always allow returning to action buttons
    scroll->setCustomNavigationRoute(brls::FocusDirection::LEFT, btnDownload);

    // D-Pad Left on scroll explicitly returns to action buttons if the scroll container itself has focus
    scroll->registerAction("", brls::ControllerButton::BUTTON_LEFT, [this](brls::View*) {
        brls::View* f = brls::Application::getCurrentFocus();
        if (f == scroll || f == screenshotsScroll) {
            brls::Application::giveFocus(btnDownload);
            return true;
        }
        return false;
    }, true, true, brls::SOUND_NONE);

    // B button on scroll returns focus to action buttons (instead of accidentally popping activity)
    scroll->registerAction("", brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        brls::Application::giveFocus(btnDownload);
        return true;
    }, true, true, brls::SOUND_CLICK);

    // D-Pad Up on scroll: if at top, return focus to action buttons; otherwise scroll up
    scroll->registerAction("", brls::ControllerButton::BUTTON_UP, [this](brls::View*) {
        brls::View* f = brls::Application::getCurrentFocus();
        if (f != scroll && f != screenshotsScroll) {
            return false;
        }
        float currentOffset = scroll->getContentOffsetY();
        if (currentOffset > 0.01f) {
            float newOffset = std::max(0.0f, currentOffset - 60.0f);
            scroll->setContentOffsetY(newOffset, true);
            return true;
        }
        brls::Application::giveFocus(btnDownload);
        return true;
    }, true, true, brls::SOUND_NONE);

    // D-Pad Down on scroll: scroll down
    scroll->registerAction("", brls::ControllerButton::BUTTON_DOWN, [this](brls::View*) {
        brls::View* f = brls::Application::getCurrentFocus();
        if (f != scroll && f != screenshotsScroll) {
            return false;
        }
        float contentHeight = (!scroll->getChildren().empty()) ? scroll->getChildren().front()->getHeight() : 0;
        float maxOffset = contentHeight - scroll->getHeight();
        if (maxOffset > 0) {
            float currentOffset = scroll->getContentOffsetY();
            float newOffset = std::min(maxOffset, currentOffset + 60.0f);
            scroll->setContentOffsetY(newOffset, true);
        }
        return true;
    }, true, true, brls::SOUND_NONE);

    if (screenshotsScroll) {
        screenshotsScroll->setCustomNavigationRoute(brls::FocusDirection::LEFT, btnDownload);
        screenshotsScroll->registerAction("", brls::ControllerButton::BUTTON_B, [this](brls::View*) {
            brls::Application::giveFocus(btnDownload);
            return true;
        }, true, true, brls::SOUND_CLICK);
    }

    resolvedAppId_ = catalog::releaseAppId(game_);
    updateModButtons(resolvedAppId_);

    // Explicitly set the last focused view on the activity content box to guarantee btnDownload gets default focus
    brls::Box* contentBoxView = dynamic_cast<brls::Box*>(getContentView());
    if (contentBoxView) {
        contentBoxView->setLastFocusedView(btnDownload);
    }

    // Explicitly request focus on the download button to guarantee focus is not lost or dropped
    brls::Application::giveFocus(btnDownload);

    if (handoffCandidate_) {
        download::hbp::whenReceiverChecked([this, alive = alive_](bool available) {
            if (*alive) updateHandoffButton(available);
        });
    }
}

void GameDetailView::updateHandoffButton(bool available) {
    if (paused_ || !handoffCandidate_) return;
    const auto visibility = available ? brls::Visibility::VISIBLE : brls::Visibility::GONE;
    if (btnHbpDetail->getVisibility() == visibility) return;
    if (!available && brls::Application::getCurrentFocus() == btnHbpDetail)
        brls::Application::giveFocus(btnDownload);
    btnHbpDetail->setVisibility(visibility);
    updateNavigationRoutes();
}

void GameDetailView::updateFavoriteButton() {
    bool isFav = catalog::FavoritesManager::instance().isFavorite(game_);
    if (isFav) {
        btnFavorite->setText("app/detail/remove_favorite_btn"_i18n);
    } else {
        btnFavorite->setText("app/detail/add_favorite_btn"_i18n);
    }
}

brls::View* GameDetailView::create() {
    return nullptr; // XML constructor stub (should not be used directly)
}

void GameDetailView::willAppear(bool resetState) {
    brls::Activity::willAppear(resetState);
    scroll->resetScrollToTop();
    updateRetroDownloadButton();
    updateModButtons();
    checkInstalled();   // again on return: the game may have been installed meanwhile
    brls::Application::giveFocus(btnDownload);
}

void GameDetailView::checkInstalled() {
    if (installCheckRunning_ || !alive_) return;
    if (retro_console_id_.empty() && (isHomebrewGame(game_) || isHomebrewPort(game_))) {
        installCheckRunning_ = true;
        auto alive = alive_;
        const std::string key = installer::InstalledPorts::keyFor(game_.topic_id, game_.title);
        brls::async([this, alive, key]() {
            installer::InstalledPort port;
            const bool installed = installer::InstalledPorts::instance().load(key, port);
            brls::sync([this, alive, port = std::move(port), installed]() {
                if (!alive || !*alive) return;
                installCheckRunning_ = false;
                applyPortInstalledState(port, installed);
            });
        });
        return;
    }
    if (!isSwitchRelease_) return;
    installCheckRunning_ = true;
    // Every game of the release: the first one installed decides the badge
    // (Coffee Talk / Episode 2 / Tokyo shows "installed" for any of them).
    std::vector<uint64_t> appIds = catalog::releaseAppIds(game_);
    if (appIds.empty()) appIds.push_back(catalog::releaseAppId(game_));
    auto alive = alive_;
    brls::async([this, alive, appIds]() {
        util::InstalledGameInfo info;
        uint64_t foundApp = appIds.front();
        for (uint64_t app : appIds) {
            info = util::queryInstalledGame(app);
            if (info.installed) { foundApp = app; break; }
        }
        brls::sync([this, alive, info, foundApp]() {
            if (!*alive) return;
            installCheckRunning_ = false;
            applyInstalledState(info, foundApp);
        });
    });
}

void GameDetailView::applyPortInstalledState(const installer::InstalledPort& port, bool installed) {
    if (installedBadge_) {
        badgesBox->removeView(installedBadge_);
        installedBadge_ = nullptr;
    }
    portInstalledVersion_ = installed ? port.version : "";
    portInstalledVariant_ = installed ? port.variant_title : "";
    portInstalledAt_ = installed ? port.installed_at : 0;
    portUpdateStatus_ = catalog::PortUpdateStatus::VersionUnavailable;
    if (!installed) {
        btnDownload->setText("app/detail/download_btn"_i18n);
        btnDownload->setStyle(&brls::BUTTONSTYLE_PRIMARY);
        return;
    }
    portUpdateStatus_ = port.topic_id.empty() ? catalog::PortUpdateStatus::VersionUnavailable
                                             : catalog::compareInstallablePortRelease(port, game_);
    const bool actionable = portUpdateNeedsReview(portUpdateStatus_);
    const bool current = portUpdateStatus_ == catalog::PortUpdateStatus::UpToDate;
    const NVGcolor color = actionable ? style::stateWarn() : (current ? style::stateOk() : style::textSecondary());
    installedBadge_ = new brls::Box();
    installedBadge_->setPadding(5, 10, 5, 10);
    installedBadge_->setMarginRight(10);
    installedBadge_->setMarginBottom(10);
    installedBadge_->setCornerRadius(6);
    installedBadge_->setBorderThickness(1.0f);
    installedBadge_->setBorderColor(color);
    auto* label = new brls::Label();
    label->setFontSize(14);
    label->setTextColor(color);
    label->setText(brls::getStr("app/ports/installed_release", port.version.empty() ? "—" : port.version) +
                   " • " + portUpdateStatusText(portUpdateStatus_));
    installedBadge_->addView(label);
    attachBadgeTap(installedBadge_, []() { brls::Application::pushActivity(new LibraryView()); });
    badgesBox->addView(installedBadge_, 0);

    if (portUpdateStatus_ == catalog::PortUpdateStatus::UpdateAvailable) {
        btnDownload->setText(brls::getStr("app/detail/update_to_btn", game_.version));
    } else if (portUpdateStatus_ == catalog::PortUpdateStatus::ReleaseChanged) {
        btnDownload->setText("app/ports/review_update_btn"_i18n);
    } else {
        btnDownload->setText("app/ports/installed_btn"_i18n);
    }
    btnDownload->setStyle(actionable ? &brls::BUTTONSTYLE_PRIMARY : &BUTTONSTYLE_INSTALLED);
}

void GameDetailView::attachBadgeTap(brls::Box* badge, std::function<void()> onTap) {
    if (!badge || !onTap) return;
    badge->setFocusable(false);
    brls::TapGestureConfig cfg(true, brls::SOUND_NONE, brls::SOUND_NONE, brls::SOUND_CLICK);
    auto alive = alive_;
    badge->addGestureRecognizer(new brls::TapGestureRecognizer(badge, [this, alive, onTap = std::move(onTap)]() {
        brls::sync([this, alive, onTap]() {
            if (!alive || !*alive) return;
            const auto& stack = brls::Application::getActivitiesStack();
            if (stack.empty() || stack.back() != this) return;
            util::triggerHapticFeedback(2);
            onTap();
        });
    }, cfg));
}

void GameDetailView::openFilteredCatalog(const catalog::FilterSortState& state, const std::string& filterLabel) {
    if (!retro_console_id_.empty()) {
        const auto* cInfo = catalog::RetroCatalogManager::instance().getConsole(retro_console_id_);
        if (cInfo) {
            brls::Application::pushActivity(new RetroCatalogView(*cInfo, state, filterLabel));
        }
        return;
    }
    if (isPcRelease_) {
        brls::Application::pushActivity(new PcCatalogView("", "", state, filterLabel));
        return;
    }
    if (isHomebrewGame(game_)) {
        catalog::CollectionInfo portsInfo{"ports_homebrew", "", ""};
        for (const auto& info : catalog::CollectionsManager::instance().collections()) {
            if (info.id == "ports_homebrew") {
                portsInfo = info;
                break;
            }
        }
        brls::Application::pushActivity(new CollectionGamesView(portsInfo, state, filterLabel));
        return;
    }
    brls::Application::pushActivity(new CatalogView(state, filterLabel));
}

void GameDetailView::applyInstalledState(const util::InstalledGameInfo& info, uint64_t appId) {
    if (installedBadge_) {
        badgesBox->removeView(installedBadge_);
        installedBadge_ = nullptr;
    }

    resolvedAppId_ = appId;
    if (!info.installed) {
        installedGameSdk_ = util::SdkVersion{};
        updateModButtons(appId);
        btnDownload->setText("app/detail/download_btn"_i18n);
        btnDownload->setStyle(&brls::BUTTONSTYLE_PRIMARY);
        return;
    }

    if (!info.sdkVersion.empty()) {
        installedGameSdk_ = util::SdkVersion::parseString(info.sdkVersion);
    } else {
        installedGameSdk_ = util::SdkVersion{};
    }
    updateModButtons(appId);

    const std::string installedVer = catalog::trimVersion(info.displayVersion);

    // Green chip first in the badge row: "✓ Installed · 1.0.2"
    installedBadge_ = new brls::Box();
    installedBadge_->setPadding(5, 10, 5, 10);
    installedBadge_->setMarginRight(10);
    installedBadge_->setMarginBottom(10);
    installedBadge_->setCornerRadius(6);
    installedBadge_->setBackgroundColor(style::isLight() ? nvgRGB(223, 244, 231) : nvgRGBA(110, 220, 150, 38));
    installedBadge_->setBorderThickness(1.0f);
    installedBadge_->setBorderColor(style::stateOk());
    brls::Label* badgeLabel = new brls::Label();
    badgeLabel->setText(std::string("\uE5CA ") +
                        (installedVer.empty() ? "app/detail/installed_badge"_i18n
                                              : brls::getStr("app/detail/installed_badge_ver", installedVer)));
    badgeLabel->setFontSize(14);
    badgeLabel->setTextColor(style::stateOk());
    installedBadge_->addView(badgeLabel);
    attachBadgeTap(installedBadge_, []() {
        brls::Application::pushActivity(new LibraryView());
    });
    badgesBox->addView(installedBadge_, 0);

    // Does this release carry something newer than what is installed?
    // Same rule as the game manager (catalog/game_version.hpp).
    // A multi-game release: the version of the installed game in it.
    const catalog::TitleVersion rel = catalog::titleVersion(game_, appId);
    const bool releaseNewer = catalog::compareRelease(rel, info.displayVersion, info.patchVersion) ==
                              catalog::VersionCmp::Newer;
    const std::string releaseVer = catalog::isPlausibleVersion(rel.version) ? catalog::trimVersion(rel.version) : "";
    if (releaseNewer) {
        btnDownload->setText(releaseVer.empty() ? "app/detail/update_btn"_i18n
                                                : brls::getStr("app/detail/update_to_btn", releaseVer));
        btnDownload->setStyle(&brls::BUTTONSTYLE_PRIMARY);
    } else {
        btnDownload->setText("app/detail/check_updates_btn"_i18n);
        btnDownload->setStyle(&BUTTONSTYLE_INSTALLED);
    }
}

std::string GameDetailView::activeRetroInstallKey() const {
    if (hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size()) {
        return catalog::retro::variantInstallKey(game_, game_.variants[selectedVariantIdx_]);
    }
    return game_.topic_id;
}

namespace {

std::string ellipsizeUtf8(const std::string& s, size_t maxChars) {
    if (s.empty() || maxChars == 0) return "";
    size_t count = 0;
    size_t cutByte = 0;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t clen = 1;
        if ((c & 0xE0) == 0xC0) clen = 2;
        else if ((c & 0xF0) == 0xE0) clen = 3;
        else if ((c & 0xF8) == 0xF0) clen = 4;
        if (i + clen > s.size()) clen = s.size() - i;
        if (count + 1 == maxChars) cutByte = i;
        ++count;
        i += clen;
        if (count > maxChars) {
            return s.substr(0, cutByte) + "\xE2\x80\xA6";
        }
    }
    return s;
}

} // namespace

void GameDetailView::applySelectedRetroVariant() {
    rebuildMetaBox();
    if (btnVersion && hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size()) {
        const auto& rv = game_.variants[selectedVariantIdx_];
        std::string shortLbl = rv.label.empty()
            ? (rv.isTranslation() ? "app/retro/version_translation"_i18n
               : (rv.isHack() ? "app/retro/version_hack"_i18n : "app/retro/version_original"_i18n))
            : rv.label;
        shortLbl = ellipsizeUtf8(shortLbl, 20);
        btnVersion->setText(brls::getStr("app/retro/version_btn_fmt",
                                         shortLbl,
                                         std::to_string(selectedVariantIdx_ + 1),
                                         std::to_string(game_.variants.size())));
    }
    updateRetroDownloadButton();
}

void GameDetailView::updateRetroDownloadButton() {
    if (retro_console_id_.empty()) return;
    const bool onSd = (hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size())
        ? !catalog::InstalledRetroGames::instance().findInstalledVariantKey(game_, game_.variants[selectedVariantIdx_]).empty()
        : catalog::InstalledRetroGames::instance().isVariantPresentOnCard(activeRetroInstallKey());
    if (onSd) {
        btnDownload->setText("app/retro/detail_on_sd_btn"_i18n);
        btnDownload->setStyle(&BUTTONSTYLE_INSTALLED);
    } else if (isRomsetGame(game_)) {
        btnDownload->setText("app/detail/download_romset_btn"_i18n);
        btnDownload->setStyle(&brls::BUTTONSTYLE_PRIMARY);
    } else {
        btnDownload->setText("app/detail/download_btn"_i18n);
        btnDownload->setStyle(&brls::BUTTONSTYLE_PRIMARY);
    }
}

void GameDetailView::confirmRetroRemoval() {
    std::string titleStr = cleanRetroTitle(game_.title);
    const std::string activeTopic = activeRetroInstallKey();
    std::string key = (hasRetroVariants_ && selectedVariantIdx_ < game_.variants.size())
        ? catalog::InstalledRetroGames::instance().findInstalledVariantKey(game_, game_.variants[selectedVariantIdx_])
        : std::string();
    if (key.empty()) {
        key = catalog::InstalledRetroGames::keyFor(activeTopic, game_.title);
    }
    auto* confirm = new brls::Dialog(brls::getStr("app/retro/confirm_remove_from_sd", titleStr));
    confirm->setCancelable(true);
    confirm->addButton("app/retro/btn_remove_from_sd"_i18n, [this, key, titleStr]() {
        std::string err;
        if (catalog::InstalledRetroGames::instance().uninstall(key, err)) {
            brls::Application::notify(brls::getStr("app/retro/removed_from_sd", titleStr));
        } else {
            brls::Application::notify("app/retro/emu_delete_error"_i18n + err);
        }
        updateRetroDownloadButton();
    });
    confirm->addButton("app/common/cancel"_i18n, []() {});
    confirm->open();
}

void GameDetailView::updateNavigationRoutes() {
    brls::View* rightTarget = static_cast<brls::View*>(scroll);
    brls::Button* last = btnDownload;
    for (auto* button : {btnHbpDetail.getView(), btnVersion.getView()}) {
        if (!button || button->getVisibility() != brls::Visibility::VISIBLE) continue;
        last->setCustomNavigationRoute(brls::FocusDirection::DOWN, button);
        button->setCustomNavigationRoute(brls::FocusDirection::UP, last);
        button->setCustomNavigationRoute(brls::FocusDirection::RIGHT, rightTarget);
        last = button;
    }
    last->setCustomNavigationRoute(brls::FocusDirection::DOWN, btnFavorite);
    btnFavorite->setCustomNavigationRoute(brls::FocusDirection::UP, last);
    btnQr->setCustomNavigationRoute(brls::FocusDirection::UP, last);
    btnFavorite->setCustomNavigationRoute(brls::FocusDirection::RIGHT, btnQr);
    btnQr->setCustomNavigationRoute(brls::FocusDirection::LEFT, btnFavorite);
    btnDownload->setCustomNavigationRoute(brls::FocusDirection::RIGHT, rightTarget);
    btnQr->setCustomNavigationRoute(brls::FocusDirection::RIGHT, rightTarget);

    brls::View* nextDown = nullptr;
    if (btnModCd && btnModCd->getVisibility() == brls::Visibility::VISIBLE) {
        nextDown = btnModCd;
    } else if (btnModKit && btnModKit->getVisibility() == brls::Visibility::VISIBLE) {
        nextDown = btnModKit;
    }

    if (nextDown) {
        btnFavorite->setCustomNavigationRoute(brls::FocusDirection::DOWN, nextDown);
        btnQr->setCustomNavigationRoute(brls::FocusDirection::DOWN, nextDown);
    } else {
        btnFavorite->setCustomNavigationRoute(brls::FocusDirection::DOWN, nullptr);
        btnQr->setCustomNavigationRoute(brls::FocusDirection::DOWN, nullptr);
    }

    if (btnModCd && btnModCd->getVisibility() == brls::Visibility::VISIBLE) {
        btnModCd->setCustomNavigationRoute(brls::FocusDirection::UP, btnFavorite);
        btnModCd->setCustomNavigationRoute(brls::FocusDirection::RIGHT, rightTarget);
        if (btnModKit && btnModKit->getVisibility() == brls::Visibility::VISIBLE) {
            btnModCd->setCustomNavigationRoute(brls::FocusDirection::DOWN, btnModKit);
            btnModKit->setCustomNavigationRoute(brls::FocusDirection::UP, btnModCd);
            btnModKit->setCustomNavigationRoute(brls::FocusDirection::DOWN, nullptr);
            btnModKit->setCustomNavigationRoute(brls::FocusDirection::RIGHT, rightTarget);
        } else {
            btnModCd->setCustomNavigationRoute(brls::FocusDirection::DOWN, nullptr);
        }
    } else if (btnModKit && btnModKit->getVisibility() == brls::Visibility::VISIBLE) {
        btnModKit->setCustomNavigationRoute(brls::FocusDirection::UP, btnFavorite);
        btnModKit->setCustomNavigationRoute(brls::FocusDirection::DOWN, nullptr);
        btnModKit->setCustomNavigationRoute(brls::FocusDirection::RIGHT, rightTarget);
    }

    scroll->setCustomNavigationRoute(brls::FocusDirection::LEFT, btnDownload);
    if (screenshotsScroll) {
        screenshotsScroll->setCustomNavigationRoute(brls::FocusDirection::LEFT, btnDownload);
    }
    if (firstScr_) {
        firstScr_->setCustomNavigationRoute(brls::FocusDirection::LEFT, btnDownload);
    }
}

void GameDetailView::updateModButtons(uint64_t appId) {
    if (appId == 0) appId = resolvedAppId_;
    if (appId == 0) {
        std::vector<uint64_t> appIds = catalog::releaseAppIds(game_);
        if (!appIds.empty()) appId = appIds.front();
        else appId = catalog::releaseAppId(game_);
    }
    resolvedAppId_ = appId;

    if (!isSwitchRelease_ || appId == 0) {
        if (btnModCd) btnModCd->setVisibility(brls::Visibility::GONE);
        if (btnModKit) btnModKit->setVisibility(brls::Visibility::GONE);
        updateNavigationRoutes();
        return;
    }

    // 1. ModCD Check
    modcd::TitleMods mods;
    bool hasMods = modcd::Index::instance().find(appId, mods);
    if (hasMods && mods.mods > 0) {
        if (btnModCd) {
            btnModCd->setVisibility(brls::Visibility::VISIBLE);
            bool installed = modcd::isModCdInstalled();
            btnModCd->setText(installed ? "app/detail/modcd_installed_btn"_i18n
                                        : "app/detail/modcd_has_mods_btn"_i18n);
            btnModCd->registerClickAction([this, appId, mods](brls::View*) {
                showModCdOfferDialog(appId, mods, [this]() {
                    updateModButtons();
                });
                return true;
            });
        }
    } else {
        if (btnModCd) btnModCd->setVisibility(brls::Visibility::GONE);
    }

    // 2. ModKitNX Check (SDK mismatch for installed game)
    util::SdkVersion console_sdk = util::getConsoleSdkVersion();
    if (installedGameSdk_.valid && console_sdk.valid && installedGameSdk_ > console_sdk) {
        if (btnModKit) {
            btnModKit->setVisibility(brls::Visibility::VISIBLE);
            bool installed = modcd::isModKitInstalled();
            btnModKit->setText(installed ? "app/detail/modkit_installed_btn"_i18n
                                         : "app/detail/modkit_warn_btn"_i18n);
            btnModKit->registerClickAction([this, console_sdk](brls::View*) {
                showModKitOfferDialog(installedGameSdk_, console_sdk, [this]() {
                    updateModButtons();
                });
                return true;
            });
        }
    } else {
        if (btnModKit) btnModKit->setVisibility(brls::Visibility::GONE);
    }

    updateNavigationRoutes();
}

void GameDetailView::willDisappear(bool resetState) {
    if (alive_) *alive_ = false;
    brls::Activity::willDisappear(resetState);
}

void GameDetailView::onPause() {
    paused_ = true;
    brls::Activity::onPause();
}

void GameDetailView::onResume() {
    brls::Activity::onResume();
    paused_ = false;
    if (!handoffCandidate_) return;
    // Borealis restores the saved focus after onResume. Hide a stale action
    // afterwards so its focus can move to Download instead of being lost.
    brls::sync([this, alive = alive_] {
        if (*alive) updateHandoffButton(download::hbp::receiverAvailable());
    });
}

} // namespace ui
