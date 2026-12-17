#include "RetroVariantPickerDialog.hpp"
#include "ThemeManager.hpp"
#include "style/UiTokens.hpp"
#include "../catalog/game_stats_manager.h"
#include "../catalog/installed_retro_games.h"
#include "../catalog/retro_catalog_normalizer.hpp"
#include "../utils/string_utils.h"

#include <borealis.hpp>
#include <algorithm>
#include <vector>

using namespace brls::literals;

namespace ui {

namespace {

std::string joinMetaParts(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& p : parts) {
        if (p.empty()) continue;
        if (!out.empty()) out += " · ";
        out += p;
    }
    return out;
}

bool isRegionRedundantWithLang(const std::string& region, const std::string& voice, const std::string& lang) {
    if (region.empty()) return true;
    const std::string r = util::toLowerUtf8(region);
    const std::string v = util::toLowerUtf8(voice);
    const std::string l = util::toLowerUtf8(lang);
    auto hasIn = [&](const std::string& token) {
        return v.find(token) != std::string::npos || l.find(token) != std::string::npos;
    };
    if (hasIn(r)) return true;
    if (r == "rus" && (hasIn("\xD1\x80\xD1\x83\xD1\x81") || hasIn("rus"))) return true;
    if (r == "eng" && (hasIn("\xD0\xB0\xD0\xBD\xD0\xB3\xD0\xBB") || hasIn("eng"))) return true;
    if (r == "jpn" && (hasIn("\xD1\x8F\xD0\xBF") || hasIn("jpn") || hasIn("jap"))) return true;
    return false;
}

} // namespace

void RetroVariantPickerDialog::open(const Game& game,
                                    const std::string& consoleId,
                                    size_t selectedIndex,
                                    std::function<void(size_t)> onSelected) {
    (void)consoleId;
    if (game.variants.empty()) return;

    auto* root = new brls::Box();
    root->setAxis(brls::Axis::COLUMN);
    root->setWidth(720.0f);
    root->setPadding(20.0f, 24.0f, 12.0f, 24.0f);

    auto* titleLbl = new brls::Label();
    titleLbl->setFontSize(20.0f);
    titleLbl->setSingleLine(true);
    titleLbl->setWidthPercentage(100.0f);
    titleLbl->setTextColor(style::textPrimary());
    titleLbl->setText("app/retro/version_picker_title"_i18n);
    root->addView(titleLbl);

    auto* subTitleLbl = new brls::Label();
    subTitleLbl->setFontSize(14.0f);
    subTitleLbl->setSingleLine(true);
    subTitleLbl->setWidthPercentage(100.0f);
    subTitleLbl->setTextColor(style::textSecondary());
    subTitleLbl->setText(cleanRetroTitle(game.title));
    subTitleLbl->setMarginTop(3.0f);
    subTitleLbl->setMarginBottom(10.0f);
    root->addView(subTitleLbl);

    auto* scroll = new brls::ScrollingFrame();
    scroll->setWidthPercentage(100.0f);
    scroll->setHeight(320.0f);

    auto* list = new brls::Box();
    list->setAxis(brls::Axis::COLUMN);
    list->setWidthPercentage(100.0f);
    scroll->setContentView(list);
    root->addView(scroll);

    auto* dialog = new brls::Dialog(root);
    dialog->setCancelable(true);
    dialog->addButton("app/common/cancel"_i18n, []() {});
    if (auto* applet = dialog->getAppletFrame()) {
        applet->setWidth(720.0f);
        applet->setCornerRadius(14.0f);
    }

    struct GroupSpec {
        std::string title;
        std::string kind;
        NVGcolor accent;
    };
    const GroupSpec groups[] = {
        {"app/retro/version_group_translations"_i18n, "translation", nvgRGB(14, 165, 233)},
        {"app/retro/version_group_originals"_i18n,    "original",    nvgRGB(38, 166, 91)},
        {"app/retro/version_group_hacks"_i18n,        "hack",        nvgRGB(147, 51, 234)},
    };

    auto& installedMgr = catalog::InstalledRetroGames::instance();
    auto& statsMgr = catalog::GameStatsManager::instance();
    statsMgr.ensureLoaded();

    brls::View* initialFocus = nullptr;
    size_t groupCount = 0;
    size_t rowCount = 0;

    for (const auto& grp : groups) {
        std::vector<size_t> indices;
        for (size_t i = 0; i < game.variants.size(); ++i) {
            const auto& v = game.variants[i];
            if (grp.kind == "original" && v.isOriginal()) indices.push_back(i);
            else if (grp.kind == "translation" && v.isTranslation()) indices.push_back(i);
            else if (grp.kind == "hack" && v.isHack()) indices.push_back(i);
        }
        if (indices.empty()) continue;
        ++groupCount;

        auto* header = new brls::Label();
        header->setFontSize(13.0f);
        header->setSingleLine(true);
        header->setWidthPercentage(100.0f);
        header->setTextColor(grp.accent);
        header->setText(grp.title + " (" + std::to_string(indices.size()) + ")");
        header->setMarginTop(8.0f);
        header->setMarginBottom(6.0f);
        list->addView(header);

        for (size_t idx : indices) {
            ++rowCount;
            const auto& v = game.variants[idx];
            const bool isSelected = (idx == selectedIndex);
            const bool onSd = !installedMgr.findInstalledVariantKey(game, v).empty();

            auto* row = new brls::Box();
            row->setAxis(brls::Axis::ROW);
            row->setAlignItems(brls::AlignItems::CENTER);
            row->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
            row->setWidthPercentage(100.0f);
            row->setPadding(10.0f, 14.0f, 10.0f, 14.0f);
            row->setMarginBottom(6.0f);
            row->setCornerRadius(10.0f);
            row->setFocusable(true);
            row->setBackgroundColor(isSelected
                ? ThemeManager::instance().getDimAccentColor()
                : (style::isLight() ? nvgRGBA(15, 23, 42, 10) : style::cardBg()));
            row->setBorderThickness(isSelected ? 1.5f : 1.0f);
            row->setBorderColor(isSelected ? ThemeManager::instance().getAccentColor() : style::cardBorder());

            auto* leftCol = new brls::Box();
            leftCol->setAxis(brls::Axis::COLUMN);
            leftCol->setGrow(1.0f);
            leftCol->setShrink(1.0f);
            leftCol->setMinWidth(0.0f);
            leftCol->setMarginRight(onSd ? 10.0f : 0.0f);

            auto* rowTitle = new brls::Label();
            rowTitle->setFontSize(16.0f);
            rowTitle->setSingleLine(true);
            rowTitle->setWidthPercentage(100.0f);
            rowTitle->setTextColor(isSelected ? ThemeManager::instance().getAccentColor() : style::textPrimary());
            std::string labelText = v.label.empty()
                ? (v.isTranslation() ? "app/retro/version_translation"_i18n
                   : (v.isHack() ? "app/retro/version_hack"_i18n : "app/retro/version_original"_i18n))
                : v.label;
            rowTitle->setText((isSelected ? "\uE5CA  " : "") + labelText);
            leftCol->addView(rowTitle);

            std::vector<std::string> metaParts;
            if (!isRegionRedundantWithLang(v.region, v.voice, v.lang)) metaParts.push_back(v.region);
            if (!v.author.empty() && labelText.find(v.author) == std::string::npos) metaParts.push_back(v.author);
            if (!v.voice.empty()) metaParts.push_back("app/retro/version_voice_tag"_i18n + ": " + v.voice);
            else if (!v.lang.empty()) metaParts.push_back("app/retro/version_text_tag"_i18n + ": " + v.lang);
            if (!v.format.empty()) metaParts.push_back(v.format);
            if (!v.size.empty()) metaParts.push_back(v.size);
            if (!v.topic_id.empty()) {
                if (auto st = statsMgr.getAnyStats(v.topic_id)) {
                    if (st->seeds >= 0) {
                        metaParts.push_back(std::to_string(st->seeds) + "/" + std::to_string(st->leeches));
                    }
                }
            }
            if (!v.notes.empty()) metaParts.push_back(v.notes);

            auto* metaLbl = new brls::Label();
            metaLbl->setFontSize(13.0f);
            metaLbl->setSingleLine(true);
            metaLbl->setWidthPercentage(100.0f);
            metaLbl->setTextColor(style::textSecondary());
            metaLbl->setMarginTop(3.0f);
            metaLbl->setText(joinMetaParts(metaParts));
            leftCol->addView(metaLbl);

            row->addView(leftCol);

            if (onSd) {
                auto* chip = new brls::Box();
                chip->setPadding(4.0f, 8.0f, 4.0f, 8.0f);
                chip->setCornerRadius(6.0f);
                chip->setBackgroundColor(nvgRGBA(38, 166, 91, 45));
                chip->setShrink(0.0f);
                auto* chipLbl = new brls::Label();
                chipLbl->setFontSize(12.0f);
                chipLbl->setSingleLine(true);
                chipLbl->setTextColor(style::isLight() ? nvgRGB(22, 128, 61) : nvgRGB(46, 204, 113));
                chipLbl->setText("app/retro/on_sd"_i18n);
                chip->addView(chipLbl);
                row->addView(chip);
            }

            row->registerClickAction([dialog, onSelected, idx](brls::View*) {
                dialog->close([onSelected, idx]() {
                    if (onSelected) onSelected(idx);
                });
                return true;
            });

            if (isSelected && !initialFocus) initialFocus = row;
            if (!initialFocus) initialFocus = row;
            list->addView(row);
        }
    }

    const float computedHeight = std::clamp(
        static_cast<float>(groupCount) * 32.0f + static_cast<float>(rowCount) * 68.0f + 12.0f,
        96.0f,
        410.0f);
    scroll->setHeight(computedHeight);

    dialog->open();
    if (initialFocus) {
        brls::Application::giveFocus(initialFocus);
    }
}

} // namespace ui
