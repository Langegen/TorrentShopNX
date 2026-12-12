#include "HubGamePreviewCard.hpp"

#include "FavoritesManager.hpp"
#include "GameDetailView.hpp"
#include "HubComponents.hpp"
#include "ThemeManager.hpp"
#include "style/UiTokens.hpp"
#include "../utils/string_utils.h"

#include <cctype>

using namespace brls::literals;

namespace ui {

namespace {

std::string extractYear4(const std::string& raw) {
    if (util::isPlaceholderValue(raw)) return "";
    for (size_t i = 0; i + 4 <= raw.size(); ++i) {
        if ((raw[i] == '1' || raw[i] == '2') &&
            std::isdigit(static_cast<unsigned char>(raw[i + 1])) &&
            std::isdigit(static_cast<unsigned char>(raw[i + 2])) &&
            std::isdigit(static_cast<unsigned char>(raw[i + 3]))) {
            bool prevDigit = (i > 0 && std::isdigit(static_cast<unsigned char>(raw[i - 1])));
            bool nextDigit = (i + 4 < raw.size() && std::isdigit(static_cast<unsigned char>(raw[i + 4])));
            if (!prevDigit && !nextDigit) {
                return raw.substr(i, 4);
            }
        }
    }
    return "";
}

} // namespace

HubGamePreviewCard::HubGamePreviewCard(const Game& game,
                                       int colIndex,
                                       const std::shared_ptr<bool>& imageToken,
                                       bool fitCover,
                                       const std::string& retroConsoleId,
                                       bool isInstalledOnSd,
                                       std::function<void()> onFavoriteToggled,
                                       std::function<void()> onBackToSidebar)
    : game_(game), retroConsoleId_(retroConsoleId) {
    this->setFocusable(true);
    this->setHideHighlight(true);
    this->setWidth(158.0f);
    this->setHeight(302.0f);
    this->setPadding(6.0f);
    this->setCornerRadius(style::kRadiusCard);
    this->setAxis(brls::Axis::COLUMN);

    auto* coverBox = new brls::Box();
    coverBox->setWidth(146.0f);
    coverBox->setHeight(230.0f);
    coverBox->setCornerRadius(style::kRadiusCover);
    coverBox->setBackgroundColor(style::isLight()
        ? nvgRGBA(224, 230, 238, 255)
        : nvgRGBA(255, 255, 255, 24));
    coverBox->setBorderThickness(1.0f);
    coverBox->setBorderColor(style::isLight()
        ? nvgRGBA(15, 23, 42, 22)
        : nvgRGBA(255, 255, 255, 32));
    coverBox->setAlignItems(brls::AlignItems::CENTER);
    coverBox->setJustifyContent(brls::JustifyContent::CENTER);

    auto* coverImg = new brls::Image();
    coverImg->setWidth(146.0f);
    coverImg->setHeight(230.0f);
    coverImg->setCornerRadius(style::kRadiusCover);
    coverImg->setScalingType(fitCover ? brls::ImageScalingType::FIT : brls::ImageScalingType::FILL);
    const std::string placeholder = retroConsoleId.empty()
        ? "romfs:/img/cover_blank.png"
        : "romfs:/img/retro_cover_placeholder.png";
    setImageFromHTTPS(coverImg, game_.cover, imageToken, placeholder,
                      false, "", 0, colIndex, 100000 - colIndex);
    coverBox->addView(coverImg);

    if (isInstalledOnSd) {
        auto* sdLbl = new brls::Label();
        sdLbl->setFontSize(12.0f);
        sdLbl->setSingleLine(true);
        sdLbl->setIsWrapping(false);
        sdLbl->setAutoAnimate(false);
        sdLbl->setTextColor(nvgRGB(255, 255, 255));
        sdLbl->setBackgroundColor(nvgRGBA(30, 140, 80, 235));
        sdLbl->setCornerRadius(5.0f);
        sdLbl->setPositionType(brls::PositionType::ABSOLUTE);
        sdLbl->setPositionTop(5.0f);
        sdLbl->setPositionRight(5.0f);
        sdLbl->setText("  " + "app/retro/on_sd"_i18n + "  ");
        coverBox->addView(sdLbl);
    }

    GameLangBadge langBadge = getGameLangBadge(game_, getActiveBadgeLocale(), brls::Application::getLocale());
    if (!langBadge.text.empty()) {
        auto* langLbl = new brls::Label();
        langLbl->setFontSize(13.0f);
        langLbl->setSingleLine(true);
        langLbl->setIsWrapping(false);
        langLbl->setAutoAnimate(false);
        langLbl->setTextColor(nvgRGB(255, 255, 255));
        langLbl->setBackgroundColor(langBadge.color);
        langLbl->setCornerRadius(5.0f);
        langLbl->setPositionType(brls::PositionType::ABSOLUTE);
        langLbl->setPositionBottom(5.0f);
        langLbl->setPositionLeft(5.0f);
        langLbl->setText("  " + langBadge.text + "  ");
        coverBox->addView(langLbl);
    }

    this->addView(coverBox);

    titleLabel_ = new brls::Label();
    titleLabel_->setFontSize(style::kFontSub);
    titleLabel_->setSingleLine(true);
    titleLabel_->setIsWrapping(false);
    titleLabel_->setMaxLines(1);
    titleLabel_->setAutoAnimate(false);
    titleLabel_->setHorizontalAlign(brls::HorizontalAlign::LEFT);
    titleLabel_->setWidth(146.0f);
    titleLabel_->setMaxWidth(146.0f);
    titleLabel_->setMarginTop(7.0f);
    titleLabel_->setTextColor(style::textPrimary());
    titleLabel_->setText(retroConsoleId_.empty() ? cleanTitle(game_.title) : cleanRetroTitle(game_.title));
    this->addView(titleLabel_);

    auto* metaRow = new brls::Box();
    metaRow->setWidth(146.0f);
    metaRow->setAxis(brls::Axis::ROW);
    metaRow->setAlignItems(brls::AlignItems::CENTER);
    metaRow->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    metaRow->setMarginTop(3.0f);

    std::string sizeStr = util::isPlaceholderValue(game_.size) ? "" : game_.size;
    auto* sizeLbl = new brls::Label();
    sizeLbl->setFontSize(style::kFontCaption);
    sizeLbl->setSingleLine(true);
    sizeLbl->setIsWrapping(false);
    sizeLbl->setMaxLines(1);
    sizeLbl->setAutoAnimate(false);
    sizeLbl->setShrink(0.0f);
    sizeLbl->setTextColor(style::textSecondary());
    sizeLbl->setText(sizeStr);
    metaRow->addView(sizeLbl);

    std::string yearStr = extractYear4(game_.year);
    if (!yearStr.empty()) {
        auto* yearLbl = new brls::Label();
        yearLbl->setFontSize(style::kFontCaption);
        yearLbl->setSingleLine(true);
        yearLbl->setIsWrapping(false);
        yearLbl->setMaxLines(1);
        yearLbl->setAutoAnimate(false);
        yearLbl->setShrink(0.0f);
        yearLbl->setTextColor(style::textSecondary());
        yearLbl->setText(yearStr);
        metaRow->addView(yearLbl);
    }

    this->addView(metaRow);

    Game gameCopy = game_;
    std::string cidCopy = retroConsoleId_;
    this->registerClickAction([gameCopy, cidCopy](brls::View*) {
        brls::Application::pushActivity(new GameDetailView(gameCopy, cidCopy));
        return true;
    });

    this->registerAction("app/actions/toggle_favorite"_i18n, brls::ControllerButton::BUTTON_Y,
                         [gameCopy, cidCopy, onFavoriteToggled](brls::View*) {
        bool fav = catalog::FavoritesManager::instance().toggleFavorite(gameCopy);
        if (!cidCopy.empty()) {
            brls::Application::notify(fav ? ("app/retro/fav_added"_i18n + cleanRetroTitle(gameCopy.title))
                                          : ("app/retro/fav_removed"_i18n + cleanRetroTitle(gameCopy.title)));
        } else {
            brls::Application::notify(fav ? "app/favorites/added"_i18n : "app/favorites/removed"_i18n);
        }
        if (onFavoriteToggled) onFavoriteToggled();
        return true;
    });

    if (onBackToSidebar) {
        this->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [onBackToSidebar](brls::View*) {
            onBackToSidebar();
            return true;
        });
    }
}

void HubGamePreviewCard::onFocusGained() {
    Box::onFocusGained();
    if (titleLabel_) {
        titleLabel_->setAnimated(true);
        titleLabel_->setTextColor(style::textAccent());
    }
}

void HubGamePreviewCard::onFocusLost() {
    Box::onFocusLost();
    if (titleLabel_) {
        titleLabel_->setAnimated(false);
        titleLabel_->setTextColor(style::textPrimary());
    }
}

void HubGamePreviewCard::draw(NVGcontext* vg, float x, float y, float width, float height,
                              brls::Style style, brls::FrameContext* ctx) {
    const float targetScale = isFocused() ? 1.035f : 1.0f;
    scale_ += (targetScale - scale_) * 0.24f;
    const float targetGlow = isFocused() ? 1.0f : 0.0f;
    glow_ += (targetGlow - glow_) * 0.24f;

    const float cx = x + width * 0.5f;
    const float cy = y + height * 0.5f;

    nvgSave(vg);
    nvgTranslate(vg, cx, cy);
    nvgScale(vg, scale_, scale_);
    nvgTranslate(vg, -cx, -cy);

    NVGpaint baseShadow = nvgBoxGradient(
        vg, x + 1.0f, y + 4.0f, width - 2.0f, height, style::kRadiusCard, 12.0f,
        this->a(nvgRGBA(15, 23, 42, style::isLight() ? 28 : 95)),
        this->a(nvgRGBA(15, 23, 42, 0)));
    nvgBeginPath(vg);
    nvgRect(vg, x - 12.0f, y - 4.0f, width + 24.0f, height + 24.0f);
    nvgFillPaint(vg, baseShadow);
    nvgFill(vg);

    const NVGcolor accent = ThemeManager::instance().getAccentColor();
    if (glow_ > 0.01f) {
        NVGpaint glowPaint = nvgBoxGradient(
            vg, x - 2.0f, y - 2.0f, width + 4.0f, height + 4.0f,
            style::kRadiusCard, 8.0f,
            this->a(hubWithAlpha(accent, static_cast<unsigned char>(95.0f * glow_))),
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

    Box::draw(vg, x, y, width, height, style, ctx);
    nvgRestore(vg);
}

} // namespace ui
