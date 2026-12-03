#include "HubComponents.hpp"

#include "BannerArtCache.hpp"
#include "ThemeManager.hpp"
#include "VectorIcons.hpp"
#include "style/UiTokens.hpp"

#include <algorithm>
#include <cmath>

using namespace brls::literals;

namespace ui {

namespace {

constexpr float kBannerCrossfadeMs = 90.0f;

float cubicOut(float u) {
    float inv = 1.0f - std::clamp(u, 0.0f, 1.0f);
    return 1.0f - inv * inv * inv;
}

float srgbLuminance(NVGcolor c) {
    auto lin = [](float v) {
        return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    return 0.2126f * lin(c.r) + 0.7152f * lin(c.g) + 0.0722f * lin(c.b);
}

std::string flattenSingleParagraph(std::string text) {
    for (char& c : text) {
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    }
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == ' ' && !out.empty() && out.back() == ' ') continue;
        out.push_back(c);
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void chipColors(ChipTone tone, NVGcolor& bg, NVGcolor& fg, NVGcolor& border) {
    const bool light = style::isLight();
    border = nvgRGBA(0, 0, 0, 0);
    switch (tone) {
        case ChipTone::Ok:
            bg = light ? nvgRGBA(38, 166, 91, 34) : nvgRGBA(76, 217, 100, 42);
            fg = style::stateOk();
            break;
        case ChipTone::Warn:
            bg = light ? nvgRGBA(245, 124, 0, 34) : nvgRGBA(255, 160, 50, 46);
            fg = style::stateWarn();
            break;
        case ChipTone::Error:
            bg = light ? nvgRGBA(196, 43, 28, 28) : nvgRGBA(255, 105, 97, 42);
            fg = style::stateError();
            break;
        case ChipTone::Accent: {
            NVGcolor acc = ThemeManager::instance().getAccentColor();
            bg = ThemeManager::instance().getAccentDimColor();
            fg = light ? hubReadableAccent(acc) : style::textAccent();
            break;
        }
        case ChipTone::Neutral:
            bg = light ? nvgRGBA(15, 23, 42, 16) : nvgRGBA(255, 255, 255, 26);
            fg = style::textSecondary();
            break;
        case ChipTone::OnBanner:
            bg = nvgRGBA(255, 255, 255, 48);
            fg = nvgRGB(255, 255, 255);
            border = nvgRGBA(255, 255, 255, 74);
            break;
        case ChipTone::OnBannerGold:
            bg = nvgRGBA(255, 210, 60, 68);
            fg = nvgRGB(255, 246, 204);
            border = nvgRGBA(255, 224, 110, 120);
            break;
    }
}

} // namespace

// ---- Color helpers ---------------------------------------------------------

NVGcolor hubWithAlpha(NVGcolor c, unsigned char alpha) {
    return nvgRGBA(static_cast<unsigned char>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f),
                   static_cast<unsigned char>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f),
                   static_cast<unsigned char>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f),
                   alpha);
}

NVGcolor hubBlendColor(NVGcolor a, NVGcolor b, float t) {
    const float k = std::clamp(t, 0.0f, 1.0f);
    return nvgRGBAf(a.r + (b.r - a.r) * k,
                    a.g + (b.g - a.g) * k,
                    a.b + (b.b - a.b) * k,
                    a.a + (b.a - a.a) * k);
}

NVGcolor hubTextOn(NVGcolor bg) {
    const float lum = 0.299f * bg.r + 0.587f * bg.g + 0.114f * bg.b;
    return lum > 0.62f ? nvgRGB(24, 26, 32) : nvgRGB(255, 255, 255);
}

NVGcolor hubReadableAccent(NVGcolor base) {
    if (!style::isLight()) return base;
    if (srgbLuminance(base) > 0.42f) {
        return hubBlendColor(base, nvgRGB(24, 34, 48), 0.35f);
    }
    return base;
}

HubBannerPalette hubPaletteFromColor(NVGcolor baseColor) {
    // Keep white text on Hero banners crisp by ensuring the base stop has rich saturation
    // without being overly bright in light or graphite themes.
    float lum = srgbLuminance(baseColor);
    NVGcolor start = baseColor;
    if (lum > 0.38f) {
        start = hubBlendColor(baseColor, nvgRGB(18, 28, 44), 0.50f);
    } else if (lum < 0.04f) {
        start = nvgRGB(32, 46, 68);
    } else {
        start = nvgRGBf(start.r * 0.72f, start.g * 0.72f, start.b * 0.72f);
    }
    return {
        start,
        hubBlendColor(start, nvgRGB(16, 22, 36), 0.36f),
        hubBlendColor(start, nvgRGB(8, 12, 22), 0.66f)
    };
}

bool hubIsDescendantOf(brls::View* view, brls::View* ancestor) {
    for (brls::View* v = view; v != nullptr; v = v->getParent()) {
        if (v == ancestor) return true;
    }
    return false;
}

// ---- Status chip -----------------------------------------------------------

brls::Box* makeStatusChip(const std::string& text, ChipTone tone, float marginLeft) {
    NVGcolor bg, fg, border;
    chipColors(tone, bg, fg, border);

    auto* chip = new brls::Box();
    chip->setCornerRadius(style::kRadiusChip);
    chip->setPadding(3.0f, 10.0f, 3.0f, 10.0f);
    chip->setBackgroundColor(bg);
    chip->setShrink(0.0f);
    chip->setAlignItems(brls::AlignItems::CENTER);
    chip->setJustifyContent(brls::JustifyContent::CENTER);
    if (marginLeft > 0.0f) chip->setMarginLeft(marginLeft);
    if (border.a > 0.0f) {
        chip->setBorderThickness(1.0f);
        chip->setBorderColor(border);
    }

    auto* lbl = new brls::Label();
    lbl->setFontSize(style::kFontCaption);
    lbl->setSingleLine(true);
    lbl->setIsWrapping(false);
    lbl->setMaxLines(1);
    lbl->setAutoAnimate(false);
    lbl->setTextColor(fg);
    lbl->setText(text);
    chip->addView(lbl);
    return chip;
}

// ---- Sidebar ---------------------------------------------------------------

HubSidebarPanel::HubSidebarPanel(float width) {
    this->setWidth(width);
    this->setHeightPercentage(100.0f);
    this->setShrink(0.0f);
    this->setAxis(brls::Axis::COLUMN);
    this->setCornerRadius(14.0f);
    applyTheme();

    scroll_ = new brls::ScrollingFrame();
    scroll_->setWidthPercentage(100.0f);
    scroll_->setHeight(0.0f);
    scroll_->setGrow(1.0f);
    scroll_->setShrink(1.0f);
    scroll_->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);

    list_ = new brls::Box();
    list_->setAxis(brls::Axis::COLUMN);
    list_->setWidthPercentage(100.0f);
    list_->setHeight(brls::View::AUTO);
    list_->setPadding(8.0f, 22.0f, 12.0f, 10.0f);

    scroll_->setContentView(list_);
    this->addView(scroll_);
}

void HubSidebarPanel::applyTheme() {
    const bool isLight = style::isLight();
    this->setBackgroundColor(isLight ? nvgRGBA(255, 255, 255, 225) : nvgRGBA(12, 24, 29, 175));
    this->setBorderThickness(1.0f);
    this->setBorderColor(style::cardBorder());
}

brls::Box* makeSidebarSectionHeader(const std::string& titleText) {
    auto* box = new brls::Box();
    box->setFocusable(false);
    box->setAxis(brls::Axis::ROW);
    box->setAlignItems(brls::AlignItems::CENTER);
    box->setWidthPercentage(100.0f);
    box->setPadding(6.0f, 8.0f, 4.0f, 8.0f);

    auto* bar = new brls::Box();
    bar->setWidth(3.0f);
    bar->setHeight(14.0f);
    bar->setCornerRadius(1.5f);
    bar->setBackgroundColor(ThemeManager::instance().getAccentColor());
    bar->setMarginRight(7.0f);
    box->addView(bar);

    auto* lbl = new brls::Label();
    lbl->setFontSize(style::kFontCaption);
    lbl->setLetterSpacing(0.6f);
    lbl->setSingleLine(true);
    lbl->setIsWrapping(false);
    lbl->setMaxLines(1);
    lbl->setAutoAnimate(false);
    lbl->setTextColor(style::textAccent());
    lbl->setGrow(1.0f);
    lbl->setShrink(1.0f);
    lbl->setText(titleText);
    box->addView(lbl);

    return box;
}

brls::Box* makeSidebarDivider() {
    auto* sep = new brls::Box();
    sep->setFocusable(false);
    sep->setWidthPercentage(100.0f);
    sep->setHeight(1.0f);
    sep->setMarginTop(6.0f);
    sep->setMarginBottom(6.0f);
    sep->setBackgroundColor(style::cardBorder());
    return sep;
}

// ---- HubSidebarRow ---------------------------------------------------------

HubSidebarRow::HubSidebarRow(const std::string& iconId,
                             const std::string& title,
                             const std::string& countText,
                             NVGcolor iconColor,
                             bool isMain,
                             std::function<void()> onFocus,
                             std::function<void()> onActivate,
                             std::function<void()> onTouchSelect,
                             bool iconPreserveOwnColors)
    : iconId_(iconId),
      iconColor_(hubReadableAccent(iconColor)),
      iconPreserveOwnColors_(iconPreserveOwnColors),
      lastCountText_(countText),
      onFocus_(std::move(onFocus)),
      onActivate_(std::move(onActivate)),
      onTouchSelect_(std::move(onTouchSelect)) {
    this->setFocusable(true);
    this->setHideHighlight(true);
    this->setWidthPercentage(100.0f);
    this->setHeight(isMain ? 48.0f : 46.0f);
    this->setMarginBottom(isMain ? 4.0f : 3.0f);
    this->setPadding(0.0f, 12.0f, 0.0f, 10.0f);
    this->setCornerRadius(11.0f);
    this->setAxis(brls::Axis::ROW);
    this->setAlignItems(brls::AlignItems::CENTER);

    auto* iconSpacer = new brls::Box();
    iconSpacer->setWidth(30.0f);
    iconSpacer->setHeight(30.0f);
    iconSpacer->setMarginRight(10.0f);
    iconSpacer->setShrink(0.0f);
    this->addView(iconSpacer);

    titleLabel_ = new brls::Label();
    titleLabel_->setFontSize(style::kFontBody);
    titleLabel_->setSingleLine(true);
    titleLabel_->setIsWrapping(false);
    titleLabel_->setMaxLines(1);
    titleLabel_->setAutoAnimate(false);
    titleLabel_->setGrow(1.0f);
    titleLabel_->setShrink(1.0f);
    titleLabel_->setMarginRight(6.0f);
    titleLabel_->setTextColor(style::textPrimary());
    titleLabel_->setText(title);
    this->addView(titleLabel_);

    badgeBox_ = new brls::Box();
    badgeBox_->setCornerRadius(style::kRadiusChip);
    badgeBox_->setPadding(1.0f, 6.0f, 1.0f, 6.0f);
    badgeBox_->setMarginRight(6.0f);
    badgeBox_->setShrink(0.0f);
    badgeBox_->setVisibility(brls::Visibility::GONE);
    badgeLabel_ = new brls::Label();
    badgeLabel_->setFontSize(12.0f);
    badgeLabel_->setSingleLine(true);
    badgeLabel_->setIsWrapping(false);
    badgeLabel_->setMaxLines(1);
    badgeLabel_->setAutoAnimate(false);
    badgeBox_->addView(badgeLabel_);
    this->addView(badgeBox_);

    countLabel_ = new brls::Label();
    countLabel_->setFontSize(style::kFontCaption);
    countLabel_->setSingleLine(true);
    countLabel_->setIsWrapping(false);
    countLabel_->setMaxLines(1);
    countLabel_->setAutoAnimate(false);
    countLabel_->setShrink(0.0f);
    countLabel_->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    countLabel_->setTextColor(style::textSecondary());
    countLabel_->setText(countText);
    this->addView(countLabel_);

    this->registerClickAction([this](brls::View*) {
        if (selected_) {
            if (onActivate_) onActivate_();
        } else {
            if (onTouchSelect_) onTouchSelect_();
            else if (onActivate_) onActivate_();
        }
        return true;
    });
}

void HubSidebarRow::setSelected(bool selected) {
    if (selected_ == selected) return;
    selected_ = selected;
    updateTextColors();
    this->invalidate();
}

void HubSidebarRow::setCountText(const std::string& text) {
    if (text == lastCountText_) return;
    lastCountText_ = text;
    if (countLabel_) countLabel_->setText(text);
}

void HubSidebarRow::setRightNavigationHandler(std::function<brls::View*()> handler) {
    onNavigateRight_ = std::move(handler);
}

brls::View* HubSidebarRow::getNextFocus(brls::FocusDirection direction, brls::View* currentView) {
    if (direction == brls::FocusDirection::RIGHT && onNavigateRight_) {
        if (brls::View* target = onNavigateRight_()) {
            return target;
        }
    }
    return Box::getNextFocus(direction, currentView);
}

void HubSidebarRow::setStatusDot(bool visible, NVGcolor color) {
    dotVisible_ = visible;
    dotColor_ = color;
    this->invalidate();
}

void HubSidebarRow::setBadge(const std::string& text, NVGcolor bg, NVGcolor fg) {
    if (!badgeBox_ || !badgeLabel_) return;
    if (text.empty()) {
        badgeBox_->setVisibility(brls::Visibility::GONE);
        return;
    }
    badgeBox_->setBackgroundColor(bg);
    badgeLabel_->setTextColor(fg);
    badgeLabel_->setText(text);
    badgeBox_->setVisibility(brls::Visibility::VISIBLE);
}

void HubSidebarRow::onFocusGained() {
    Box::onFocusGained();
    if (titleLabel_) titleLabel_->setAnimated(true);
    updateTextColors();
    if (onFocus_) onFocus_();
}

void HubSidebarRow::onFocusLost() {
    Box::onFocusLost();
    if (titleLabel_) titleLabel_->setAnimated(false);
    updateTextColors();
}

void HubSidebarRow::updateTextColors() {
    const bool focused = isFocused();
    if (titleLabel_) {
        titleLabel_->setTextColor((focused || selected_) ? style::textAccent() : style::textPrimary());
    }
    if (countLabel_) {
        countLabel_->setTextColor(focused ? style::textAccent() : style::textSecondary());
    }
}

void HubSidebarRow::draw(NVGcontext* vg, float x, float y, float width, float height,
                         brls::Style style, brls::FrameContext* ctx) {
    const bool focused = isFocused();
    const bool isLight = style::isLight();
    const NVGcolor accent = ThemeManager::instance().getAccentColor();

    if (focused) {
        NVGpaint glow = nvgBoxGradient(
            vg, x - 1.0f, y - 1.0f, width + 2.0f, height + 2.0f,
            11.0f, 6.0f,
            this->a(hubWithAlpha(accent, isLight ? 45 : 75)),
            this->a(hubWithAlpha(accent, 0)));
        nvgBeginPath(vg);
        nvgRect(vg, x - 8.0f, y - 8.0f, width + 16.0f, height + 16.0f);
        nvgFillPaint(vg, glow);
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 11.0f);
        NVGcolor bg = isLight
            ? nvgRGBA(255, 255, 255, 255)
            : hubBlendColor(ThemeManager::instance().getCardBgColor(), accent, 0.16f);
        nvgFillColor(vg, this->a(bg));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 11.0f);
        nvgStrokeColor(vg, this->a(accent));
        nvgStrokeWidth(vg, 2.2f);
        nvgStroke(vg);
    } else if (selected_) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 11.0f);
        nvgFillColor(vg, this->a(ThemeManager::instance().getAccentDimColor()));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 11.0f);
        nvgStrokeColor(vg, this->a(hubWithAlpha(accent, isLight ? 105 : 95)));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + 2.5f, y + 9.0f, 4.0f, height - 18.0f, 2.0f);
        nvgFillColor(vg, this->a(accent));
        nvgFill(vg);
    }

    // 30x30 rounded icon tile
    const float iconX = x + 10.0f;
    const float iconY = y + (height - 30.0f) * 0.5f;
    if (iconPreserveOwnColors_) {
        // Console hardware illustrations look crispest on a subtle tinted plate
        nvgBeginPath(vg);
        nvgRoundedRect(vg, iconX, iconY, 30.0f, 30.0f, 8.0f);
        nvgFillColor(vg, this->a(hubWithAlpha(iconColor_, (focused || selected_) ? (isLight ? 52 : 76) : (isLight ? 28 : 42))));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, iconX, iconY, 30.0f, 30.0f, 8.0f);
        nvgStrokeColor(vg, this->a(hubWithAlpha(iconColor_, (focused || selected_) ? 150 : 65)));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);

        drawVectorIcon(vg, iconId_, iconX + 15.0f, iconY + 15.0f, 0.58f,
                       this->a(iconColor_), this->a(nvgRGBA(16, 22, 30, 220)));
    } else if (focused || selected_) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, iconX, iconY, 30.0f, 30.0f, 8.0f);
        nvgFillColor(vg, this->a(iconColor_));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, iconX + 1.0f, iconY + 1.0f, 28.0f, 13.0f, 7.0f);
        nvgFillPaint(vg, this->a(nvgLinearGradient(
            vg, iconX, iconY, iconX, iconY + 14.0f,
            nvgRGBA(255, 255, 255, 60), nvgRGBA(255, 255, 255, 0))));
        nvgFill(vg);

        drawVectorIcon(vg, iconId_, iconX + 15.0f, iconY + 15.0f, 0.44f,
                       this->a(nvgRGB(255, 255, 255)), this->a(iconColor_));
    } else {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, iconX, iconY, 30.0f, 30.0f, 8.0f);
        nvgFillColor(vg, this->a(hubWithAlpha(iconColor_, isLight ? 28 : 42)));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, iconX, iconY, 30.0f, 30.0f, 8.0f);
        nvgStrokeColor(vg, this->a(hubWithAlpha(iconColor_, isLight ? 55 : 65)));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);

        drawVectorIcon(vg, iconId_, iconX + 15.0f, iconY + 15.0f, 0.44f,
                       this->a(iconColor_), this->a(nvgRGBA(16, 22, 30, 200)));
    }

    if (dotVisible_) {
        const float dx = iconX + 27.0f;
        const float dy = iconY + 3.0f;
        nvgBeginPath(vg);
        nvgCircle(vg, dx, dy, 4.6f);
        nvgFillColor(vg, this->a(isLight ? nvgRGB(255, 255, 255) : nvgRGB(18, 24, 32)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, dx, dy, 3.2f);
        nvgFillColor(vg, this->a(dotColor_));
        nvgFill(vg);
    }

    Box::draw(vg, x, y, width, height, style, ctx);
}

// ---- HubHeroButton ---------------------------------------------------------

HubHeroButton::HubHeroButton(const std::string& text,
                             NVGcolor focusTextColor,
                             std::function<void()> onClick,
                             std::function<void()> onBack)
    : focusTextColor_(focusTextColor),
      lastText_(text),
      onClick_(std::move(onClick)),
      onBack_(std::move(onBack)) {
    this->setFocusable(true);
    this->setHideHighlight(true);
    this->setHeight(48.0f);
    this->setPadding(0.0f, 22.0f, 0.0f, 22.0f);
    this->setCornerRadius(12.0f);
    this->setShrink(0.0f);
    this->setAxis(brls::Axis::ROW);
    this->setAlignItems(brls::AlignItems::CENTER);
    this->setJustifyContent(brls::JustifyContent::CENTER);

    label_ = new brls::Label();
    label_->setFontSize(style::kFontBody);
    label_->setSingleLine(true);
    label_->setIsWrapping(false);
    label_->setMaxLines(1);
    label_->setAutoAnimate(false);
    label_->setTextColor(nvgRGB(22, 28, 40));
    label_->setText(text);
    this->addView(label_);

    this->registerClickAction([this](brls::View*) {
        if (onClick_) onClick_();
        return true;
    });

    this->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        if (onBack_) {
            onBack_();
            return true;
        }
        return false;
    });
}

void HubHeroButton::setContent(const std::string& text,
                               NVGcolor focusTextColor,
                               std::function<void()> onClick,
                               std::function<void()> onBack) {
    focusTextColor_ = focusTextColor;
    onClick_ = std::move(onClick);
    onBack_ = std::move(onBack);
    if (label_ && lastText_ != text) {
        lastText_ = text;
        label_->setText(text);
    }
    this->invalidate();
}

void HubHeroButton::draw(NVGcontext* vg, float x, float y, float width, float height,
                         brls::Style style, brls::FrameContext* ctx) {
    const float targetScale = isFocused() ? 1.05f : 1.0f;
    scale_ += (targetScale - scale_) * 0.25f;
    const float targetGlow = isFocused() ? 1.0f : 0.0f;
    glow_ += (targetGlow - glow_) * 0.25f;

    const float cx = x + width * 0.5f;
    const float cy = y + height * 0.5f;

    nvgSave(vg);
    nvgTranslate(vg, cx, cy);
    nvgScale(vg, scale_, scale_);
    nvgTranslate(vg, -cx, -cy);

    NVGpaint shadow = nvgBoxGradient(
        vg, x, y + 3.0f, width, height, 12.0f, 10.0f,
        this->a(nvgRGBA(0, 0, 0, isFocused() ? 95 : 55)),
        this->a(nvgRGBA(0, 0, 0, 0)));
    nvgBeginPath(vg);
    nvgRect(vg, x - 12.0f, y - 6.0f, width + 24.0f, height + 24.0f);
    nvgFillPaint(vg, shadow);
    nvgFill(vg);

    if (glow_ > 0.01f) {
        NVGcolor glowCol = style::isLight() ? nvgRGB(255, 255, 255) : ThemeManager::instance().getAccentColor();
        NVGpaint focusGlow = nvgBoxGradient(
            vg, x - 2.0f, y - 2.0f, width + 4.0f, height + 4.0f, 12.0f, 8.0f,
            this->a(hubWithAlpha(glowCol, static_cast<unsigned char>(130.0f * glow_))),
            this->a(hubWithAlpha(glowCol, 0)));
        nvgBeginPath(vg);
        nvgRect(vg, x - 12.0f, y - 12.0f, width + 24.0f, height + 24.0f);
        nvgFillPaint(vg, focusGlow);
        nvgFill(vg);
    }

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, 12.0f);
    nvgFillColor(vg, this->a(isFocused() ? nvgRGB(255, 255, 255) : nvgRGBA(255, 255, 255, 238)));
    nvgFill(vg);

    if (glow_ > 0.01f) {
        NVGcolor ringCol = style::isLight() ? nvgRGB(255, 255, 255) : ThemeManager::instance().getAccentColor();
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 12.0f);
        nvgStrokeColor(vg, this->a(hubWithAlpha(ringCol, static_cast<unsigned char>(255.0f * glow_))));
        nvgStrokeWidth(vg, 2.8f);
        nvgStroke(vg);
    }

    if (label_) {
        NVGcolor textCol = isFocused()
            ? (style::isLight() ? focusTextColor_ : nvgRGB(15, 22, 32))
            : nvgRGB(22, 28, 40);
        label_->setTextColor(textCol);
    }

    Box::draw(vg, x, y, width, height, style, ctx);
    nvgRestore(vg);
}

// ---- HubHeroBanner ---------------------------------------------------------

HubHeroBanner::HubHeroBanner()
    : alive_(std::make_shared<std::atomic<bool>>(true)) {
    this->setFocusable(false);
    this->setWidthPercentage(100.0f);
    this->setHeight(178.0f);
    this->setCornerRadius(18.0f);
    this->setAxis(brls::Axis::COLUMN);
    this->setMarginBottom(16.0f);

    // Explicit 178px height so Yoga never misresolves 100% height inside rightPanel
    auto* fgRow = new brls::Box();
    fgRow->setFocusable(false);
    fgRow->setWidthPercentage(100.0f);
    fgRow->setHeight(178.0f);
    fgRow->setPadding(22.0f, 26.0f, 22.0f, 26.0f);
    fgRow->setAxis(brls::Axis::ROW);
    fgRow->setAlignItems(brls::AlignItems::CENTER);
    fgRow->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

    auto* infoCol = new brls::Box();
    infoCol->setAxis(brls::Axis::COLUMN);
    infoCol->setJustifyContent(brls::JustifyContent::CENTER);
    infoCol->setGrow(1.0f);
    infoCol->setShrink(1.0f);
    infoCol->setMarginRight(24.0f);

    pillsRow_ = new brls::Box();
    pillsRow_->setAxis(brls::Axis::ROW);
    pillsRow_->setAlignItems(brls::AlignItems::CENTER);
    pillsRow_->setVisibility(brls::Visibility::GONE);
    infoCol->addView(pillsRow_);

    titleLbl_ = new brls::Label();
    titleLbl_->setFontSize(30.0f);
    titleLbl_->setSingleLine(true);
    titleLbl_->setIsWrapping(false);
    titleLbl_->setMaxLines(1);
    titleLbl_->setAutoAnimate(false);
    titleLbl_->setTextColor(nvgRGB(255, 255, 255));
    titleLbl_->setMarginTop(0.0f);
    infoCol->addView(titleLbl_);

    descLbl_ = new brls::Label();
    descLbl_->setFontSize(style::kFontBody);
    descLbl_->setMaxLines(2);
    descLbl_->setLineHeight(1.25f);
    descLbl_->setAutoAnimate(false);
    descLbl_->setTextColor(nvgRGBA(255, 255, 255, 225));
    descLbl_->setMarginTop(5.0f);
    descLbl_->setVisibility(brls::Visibility::GONE);
    infoCol->addView(descLbl_);

    fgRow->addView(infoCol);

    ctaBtn_ = new HubHeroButton(
        "",
        nvgRGB(255, 255, 255),
        [this]() { if (onCta_) onCta_(); },
        [this]() { if (onBack_) onBack_(); }
    );
    ctaBtn_->setVisibility(brls::Visibility::GONE);
    fgRow->addView(ctaBtn_);

    this->addView(fgRow);
}

HubHeroBanner::HubHeroBanner(const std::string& iconId,
                             const std::string& title,
                             const std::string& desc,
                             const std::vector<ChipSpec>& chips,
                             NVGcolor baseColor,
                             const std::string& ctaText,
                             std::function<void()> onCta,
                             std::function<void()> onBack)
    : HubHeroBanner() {
    Content c;
    c.iconId = iconId;
    c.title = title;
    c.desc = desc;
    c.chips = chips;
    c.baseColor = baseColor;
    c.ctaText = ctaText;
    c.onCta = std::move(onCta);
    c.onBack = std::move(onBack);
    setContent(c, false);
}

HubHeroBanner::~HubHeroBanner() {
    if (alive_) alive_->store(false);
}

HubBannerPalette HubHeroBanner::blendedPalette(float t) const {
    if (!hasPrev_ || t >= 1.0f) return currPal_;
    return {
        hubBlendColor(prevPal_.startCol, currPal_.startCol, t),
        hubBlendColor(prevPal_.midCol, currPal_.midCol, t),
        hubBlendColor(prevPal_.endCol, currPal_.endCol, t)
    };
}

void HubHeroBanner::setContent(const Content& c, bool animateCrossfade) {
    const HubBannerPalette targetPal = c.paletteOverride.has_value()
        ? *c.paletteOverride
        : hubPaletteFromColor(c.baseColor);

    if (animateCrossfade && hasContent_) {
        float prevT = 1.0f;
        if (hasPrev_) {
            float elapsed = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - transitionStart_).count();
            prevT = cubicOut(elapsed / kBannerCrossfadeMs);
        }
        prevPal_ = blendedPalette(prevT);
        prevIconId_ = currIconId_;
        prevArtPath_ = currArtPath_;
        hasPrev_ = true;
        transitionStart_ = std::chrono::steady_clock::now();
    } else {
        hasPrev_ = false;
        prevPal_ = targetPal;
        prevIconId_.clear();
        prevArtPath_.clear();
    }

    currIconId_ = c.iconId;
    currArtPath_ = c.artResPath;
    currPal_ = targetPal;
    hasContent_ = true;
    onCta_ = c.onCta;
    onBack_ = c.onBack;
    artFading_ = false;

    if (!currArtPath_.empty()) {
        auto tex = BannerArtCache::instance().getTexture(currArtPath_);
        if (tex.handle <= 0) {
            auto alive = alive_;
            std::string pathCopy = currArtPath_;
            BannerArtCache::instance().request(pathCopy, alive, [this, alive, pathCopy]() {
                if (!alive->load()) return;
                if (currArtPath_ == pathCopy) {
                    artFadeStart_ = std::chrono::steady_clock::now();
                    artFading_ = true;
                    this->invalidate();
                }
            });
        }
    }

    if (pillsRow_ && lastChips_ != c.chips) {
        lastChips_ = c.chips;
        pillsRow_->clearViews();
        for (const auto& chip : c.chips) {
            if (chip.text.empty()) continue;
            pillsRow_->addView(makeStatusChip(
                chip.text, chip.tone,
                pillsRow_->getChildren().empty() ? 0.0f : 8.0f));
        }
        const bool hasPills = !pillsRow_->getChildren().empty();
        pillsRow_->setVisibility(hasPills ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        if (titleLbl_) titleLbl_->setMarginTop(hasPills ? 10.0f : 0.0f);
    }

    if (titleLbl_ && lastTitle_ != c.title) {
        lastTitle_ = c.title;
        titleLbl_->setText(c.title);
    }

    if (descLbl_) {
        std::string cleanDesc = flattenSingleParagraph(c.desc);
        if (cleanDesc.empty()) {
            if (!lastDesc_.empty() || descLbl_->getVisibility() != brls::Visibility::GONE) {
                lastDesc_.clear();
                descLbl_->setText("");
                descLbl_->setVisibility(brls::Visibility::GONE);
            }
        } else {
            if (descLbl_->getVisibility() != brls::Visibility::VISIBLE) {
                descLbl_->setVisibility(brls::Visibility::VISIBLE);
            }
            if (lastDesc_ != cleanDesc) {
                lastDesc_ = cleanDesc;
                descLbl_->setText(cleanDesc);
            }
        }
    }

    if (ctaBtn_) {
        if (!c.ctaText.empty() && c.onCta) {
            ctaBtn_->setVisibility(brls::Visibility::VISIBLE);
            ctaBtn_->setContent(
                c.ctaText,
                currPal_.startCol,
                [this]() { if (onCta_) onCta_(); },
                [this]() { if (onBack_) onBack_(); }
            );
        } else {
            ctaBtn_->setVisibility(brls::Visibility::GONE);
        }
    }

    this->invalidate();
}

void HubHeroBanner::drawArtLayer(NVGcontext* vg,
                                 float x, float y, float width, float height,
                                 const std::string& artPath,
                                 const std::string& iconId,
                                 const HubBannerPalette& pal,
                                 float layerAlpha) {
    if (layerAlpha <= 0.005f) return;

    BannerArtCache::TexInfo tex;
    if (!artPath.empty()) {
        tex = BannerArtCache::instance().getTexture(artPath);
    }

    if (tex.handle > 0 && tex.width > 0 && tex.height > 0) {
        const float artW = std::min(470.0f, width * 0.62f);
        const float scale = std::max(artW / static_cast<float>(tex.width),
                                     height / static_cast<float>(tex.height));
        const float drawW = static_cast<float>(tex.width) * scale;
        const float drawH = static_cast<float>(tex.height) * scale;
        const float ox = x + width - drawW;
        const float oy = y + (height - drawH) * 0.5f;

        NVGpaint imgPaint = nvgImagePattern(vg, ox, oy, drawW, drawH, 0.0f, tex.handle, layerAlpha);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 18.0f);
        nvgFillPaint(vg, this->a(imgPaint));
        nvgFill(vg);
        return;
    }

    // Fallback atmospheric spotlight + vector watermark when artwork is absent or still decoding
    const unsigned char spotA = static_cast<unsigned char>(42.0f * layerAlpha);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, 18.0f);
    nvgFillPaint(vg, this->a(nvgRadialGradient(
        vg, x + width * 0.68f, y + height * 0.46f, 18.0f, width * 0.54f,
        nvgRGBA(255, 255, 255, spotA), nvgRGBA(255, 255, 255, 0))));
    nvgFill(vg);

    if (!iconId.empty()) {
        nvgSave(vg);
        nvgIntersectScissor(vg, x, y, width, height);
        nvgGlobalAlpha(vg, 0.20f * layerAlpha * this->getAlpha());
        drawVectorIcon(vg, iconId, x + width * 0.70f, y + height * 0.50f, 2.25f,
                       nvgRGBA(255, 255, 255, 220),
                       hubWithAlpha(pal.midCol, 220));
        nvgRestore(vg);
    }
}

void HubHeroBanner::draw(NVGcontext* vg, float x, float y, float width, float height,
                         brls::Style style, brls::FrameContext* ctx) {
    float t = 1.0f;
    if (hasPrev_) {
        const float elapsed = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - transitionStart_).count();
        t = cubicOut(elapsed / kBannerCrossfadeMs);
        if (t >= 1.0f) {
            hasPrev_ = false;
            t = 1.0f;
        }
    }

    float artFade = 1.0f;
    if (artFading_) {
        const float elapsed = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - artFadeStart_).count();
        artFade = cubicOut(elapsed / kBannerCrossfadeMs);
        if (artFade >= 1.0f) {
            artFading_ = false;
            artFade = 1.0f;
        }
    }

    const HubBannerPalette pal = blendedPalette(t);

    // 1. Soft ambient drop shadow
    NVGpaint shadow = nvgBoxGradient(
        vg, x + 2.0f, y + 6.0f, width - 4.0f, height, 18.0f, 18.0f,
        this->a(nvgRGBA(12, 18, 32, style::isLight() ? 48 : 110)),
        this->a(nvgRGBA(12, 18, 32, 0)));
    nvgBeginPath(vg);
    nvgRect(vg, x - 18.0f, y - 6.0f, width + 36.0f, height + 36.0f);
    nvgFillPaint(vg, shadow);
    nvgFill(vg);

    // 2. Base gradient rounded banner
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, 18.0f);
    nvgFillPaint(vg, this->a(nvgLinearGradient(
        vg, x, y, x + width, y + height, pal.startCol, pal.endCol)));
    nvgFill(vg);

    // 3. Artwork / watermark layer(s) drawn inside the unified rounded banner contour
    if (hasPrev_ && t < 1.0f) {
        const bool sameArt = (!currArtPath_.empty() && currArtPath_ == prevArtPath_ &&
                              BannerArtCache::instance().getTexture(currArtPath_).handle > 0);
        if (sameArt) {
            drawArtLayer(vg, x, y, width, height, currArtPath_, currIconId_, pal, 1.0f);
        } else {
            drawArtLayer(vg, x, y, width, height, prevArtPath_, prevIconId_, pal, 1.0f - t);
            drawArtLayer(vg, x, y, width, height, currArtPath_, currIconId_, pal, t * artFade);
        }
    } else {
        if (artFading_ && artFade < 1.0f) {
            drawArtLayer(vg, x, y, width, height, "", currIconId_, pal, 1.0f - artFade);
        }
        drawArtLayer(vg, x, y, width, height, currArtPath_, currIconId_, pal, artFade);
    }

    // 4. Subtle left-side text-readability color wash + bottom dark vignette
    const bool currArtReady = !currArtPath_.empty() &&
        BannerArtCache::instance().getTexture(currArtPath_).handle > 0;
    if (currArtReady || (hasPrev_ && !prevArtPath_.empty())) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 18.0f);
        nvgFillPaint(vg, this->a(nvgLinearGradient(
            vg, x + width * 0.25f, y, x + width * 0.65f, y,
            hubWithAlpha(pal.startCol, 150), hubWithAlpha(pal.startCol, 0))));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, 18.0f);
        nvgFillPaint(vg, this->a(nvgLinearGradient(
            vg, x, y + height * 0.45f, x, y + height,
            nvgRGBA(0, 0, 0, 0), nvgRGBA(0, 0, 0, 48))));
        nvgFill(vg);
    }

    // 5. Top glass sheen & inner light rim
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x + 1.0f, y + 1.0f, width - 2.0f, height * 0.42f, 17.0f);
    nvgFillPaint(vg, this->a(nvgLinearGradient(
        vg, x, y, x, y + height * 0.42f,
        nvgRGBA(255, 255, 255, currArtReady ? 30 : 40), nvgRGBA(255, 255, 255, 0))));
    nvgFill(vg);

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x + 0.5f, y + 0.5f, width - 1.0f, height - 1.0f, 18.0f);
    nvgStrokeColor(vg, this->a(nvgRGBA(255, 255, 255, 62)));
    nvgStrokeWidth(vg, 1.2f);
    nvgStroke(vg);

    Box::draw(vg, x, y, width, height, style, ctx);

    if (hasPrev_ || artFading_) {
        this->invalidate();
    }
}

// ---- Section Heading & Managed List Row -----------------------------------

brls::Box* makeHubSectionHeading(const std::string& titleText,
                                 NVGcolor accentColor,
                                 const std::string& rightMeta) {
    auto* headingRow = new brls::Box();
    headingRow->setFocusable(false);
    headingRow->setAxis(brls::Axis::ROW);
    headingRow->setAlignItems(brls::AlignItems::CENTER);
    headingRow->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    headingRow->setWidthPercentage(100.0f);
    headingRow->setHeight(28.0f);
    headingRow->setMarginBottom(10.0f);

    auto* left = new brls::Box();
    left->setAxis(brls::Axis::ROW);
    left->setAlignItems(brls::AlignItems::CENTER);

    auto* mark = new brls::Box();
    mark->setWidth(4.0f);
    mark->setHeight(16.0f);
    mark->setCornerRadius(2.0f);
    mark->setBackgroundColor(accentColor);
    mark->setMarginRight(8.0f);
    left->addView(mark);

    auto* lbl = new brls::Label();
    lbl->setFontSize(style::kFontSub);
    lbl->setLetterSpacing(0.6f);
    lbl->setSingleLine(true);
    lbl->setIsWrapping(false);
    lbl->setMaxLines(1);
    lbl->setAutoAnimate(false);
    lbl->setTextColor(style::textPrimary());
    lbl->setText(titleText);
    left->addView(lbl);

    headingRow->addView(left);

    if (!rightMeta.empty()) {
        auto* meta = new brls::Label();
        meta->setFontSize(style::kFontCaption);
        meta->setSingleLine(true);
        meta->setIsWrapping(false);
        meta->setMaxLines(1);
        meta->setAutoAnimate(false);
        meta->setTextColor(style::textSecondary());
        meta->setText(rightMeta);
        headingRow->addView(meta);
    }

    return headingRow;
}

HubManagedRow::HubManagedRow(const std::string& iconId,
                             NVGcolor iconColor,
                             bool iconPreserveOwnColors,
                             const std::string& title,
                             const std::string& subtitle,
                             const std::vector<std::pair<std::string, ChipTone>>& inlineChips,
                             const std::string& rightMeta,
                             const std::vector<std::pair<std::string, ChipTone>>& rightChips,
                             bool isAccentAction)
    : iconId_(iconId),
      iconColor_(hubReadableAccent(iconColor)),
      iconPreserveOwnColors_(iconPreserveOwnColors),
      isAccentAction_(isAccentAction) {
    this->setFocusable(true);
    this->setHideHighlight(true);
    this->setAxis(brls::Axis::ROW);
    this->setAlignItems(brls::AlignItems::CENTER);
    this->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    this->setWidthPercentage(100.0f);
    this->setMinHeight(72.0f);
    this->setPadding(10.0f, 16.0f, 10.0f, 14.0f);
    this->setMarginBottom(8.0f);
    this->setCornerRadius(style::kRadiusCard);

    auto* leftRow = new brls::Box();
    leftRow->setAxis(brls::Axis::ROW);
    leftRow->setAlignItems(brls::AlignItems::CENTER);
    leftRow->setGrow(1.0f);
    leftRow->setShrink(1.0f);

    if (!iconId_.empty()) {
        auto* iconSpacer = new brls::Box();
        iconSpacer->setWidth(36.0f);
        iconSpacer->setHeight(36.0f);
        iconSpacer->setMarginRight(12.0f);
        iconSpacer->setShrink(0.0f);
        leftRow->addView(iconSpacer);
    }

    auto* textCol = new brls::Box();
    textCol->setAxis(brls::Axis::COLUMN);
    textCol->setGrow(1.0f);
    textCol->setShrink(1.0f);

    auto* titleRow = new brls::Box();
    titleRow->setAxis(brls::Axis::ROW);
    titleRow->setAlignItems(brls::AlignItems::CENTER);

    titleLabel_ = new brls::Label();
    titleLabel_->setFontSize(style::kFontItemTitle - 1.0f);
    titleLabel_->setSingleLine(true);
    titleLabel_->setIsWrapping(false);
    titleLabel_->setMaxLines(1);
    titleLabel_->setAutoAnimate(false);
    titleLabel_->setShrink(1.0f);
    titleLabel_->setTextColor(isAccentAction_ ? style::textAccent() : style::textPrimary());
    titleLabel_->setText(title);
    titleRow->addView(titleLabel_);

    for (const auto& [chipTxt, tone] : inlineChips) {
        if (chipTxt.empty()) continue;
        titleRow->addView(makeStatusChip(chipTxt, tone, 8.0f));
    }
    textCol->addView(titleRow);

    if (!subtitle.empty()) {
        auto* subLbl = new brls::Label();
        subLbl->setFontSize(style::kFontCaption);
        subLbl->setSingleLine(true);
        subLbl->setIsWrapping(false);
        subLbl->setMaxLines(1);
        subLbl->setAutoAnimate(false);
        subLbl->setMarginTop(4.0f);
        subLbl->setTextColor(style::textSecondary());
        subLbl->setText(subtitle);
        textCol->addView(subLbl);
    }

    leftRow->addView(textCol);
    this->addView(leftRow);

    if (!rightMeta.empty() || !rightChips.empty()) {
        auto* rightBox = new brls::Box();
        rightBox->setAxis(brls::Axis::ROW);
        rightBox->setAlignItems(brls::AlignItems::CENTER);
        rightBox->setMarginLeft(14.0f);
        rightBox->setShrink(0.0f);

        if (!rightMeta.empty()) {
            auto* metaLbl = new brls::Label();
            metaLbl->setFontSize(style::kFontCaption);
            metaLbl->setSingleLine(true);
            metaLbl->setIsWrapping(false);
            metaLbl->setMaxLines(1);
            metaLbl->setAutoAnimate(false);
            metaLbl->setTextColor(style::textSecondary());
            metaLbl->setText(rightMeta);
            rightBox->addView(metaLbl);
        }

        for (const auto& [chipTxt, tone] : rightChips) {
            if (chipTxt.empty()) continue;
            rightBox->addView(makeStatusChip(chipTxt, tone, rightBox->getChildren().empty() ? 0.0f : 10.0f));
        }

        this->addView(rightBox);
    }
}

void HubManagedRow::onFocusGained() {
    Box::onFocusGained();
    if (titleLabel_) {
        titleLabel_->setAnimated(true);
        titleLabel_->setTextColor(style::textAccent());
    }
}

void HubManagedRow::onFocusLost() {
    Box::onFocusLost();
    if (titleLabel_) {
        titleLabel_->setAnimated(false);
        titleLabel_->setTextColor(isAccentAction_ ? style::textAccent() : style::textPrimary());
    }
}

void HubManagedRow::draw(NVGcontext* vg, float x, float y, float width, float height,
                         brls::Style style, brls::FrameContext* ctx) {
    const float targetGlow = isFocused() ? 1.0f : 0.0f;
    glow_ += (targetGlow - glow_) * 0.25f;

    const bool isLight = style::isLight();
    const NVGcolor accent = ThemeManager::instance().getAccentColor();

    if (glow_ > 0.01f) {
        NVGpaint glowPaint = nvgBoxGradient(
            vg, x - 2.0f, y - 2.0f, width + 4.0f, height + 4.0f,
            style::kRadiusCard, 6.0f,
            this->a(hubWithAlpha(accent, static_cast<unsigned char>(75.0f * glow_))),
            this->a(hubWithAlpha(accent, 0)));
        nvgBeginPath(vg);
        nvgRect(vg, x - 10.0f, y - 10.0f, width + 20.0f, height + 20.0f);
        nvgFillPaint(vg, glowPaint);
        nvgFill(vg);
    }

    NVGcolor bg = style::cardBg();
    if (isAccentAction_) {
        bg = hubBlendColor(bg, accent, isLight ? 0.08f : 0.14f);
    } else if (isFocused()) {
        bg = isLight ? nvgRGBA(255, 255, 255, 255) : hubBlendColor(bg, accent, 0.10f);
    }

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, style::kRadiusCard);
    nvgFillColor(vg, this->a(bg));
    nvgFill(vg);

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, style::kRadiusCard);
    if (glow_ > 0.01f) {
        nvgStrokeColor(vg, this->a(hubWithAlpha(accent, static_cast<unsigned char>(255.0f * glow_))));
        nvgStrokeWidth(vg, 2.4f);
    } else {
        nvgStrokeColor(vg, this->a(isAccentAction_ ? hubWithAlpha(accent, 110) : style::cardBorder()));
        nvgStrokeWidth(vg, 1.0f);
    }
    nvgStroke(vg);

    if (!iconId_.empty()) {
        const float ix = x + 14.0f;
        const float iy = y + (height - 36.0f) * 0.5f;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, ix, iy, 36.0f, 36.0f, 9.0f);
        nvgFillColor(vg, this->a(hubWithAlpha(iconColor_, isLight ? 28 : 44)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, ix, iy, 36.0f, 36.0f, 9.0f);
        nvgStrokeColor(vg, this->a(hubWithAlpha(iconColor_, isLight ? 60 : 80)));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);
        drawVectorIcon(vg, iconId_, ix + 18.0f, iy + 18.0f,
                       iconPreserveOwnColors_ ? 0.65f : 0.50f,
                       this->a(iconColor_), this->a(nvgRGBA(16, 22, 30, 210)));
    }

    Box::draw(vg, x, y, width, height, style, ctx);
}

} // namespace ui
