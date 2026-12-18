#include "TouchFastScrollbar.hpp"
#include "ThemeManager.hpp"
#include "../net/image_downloader.h"

#include <algorithm>
#include <cctype>

namespace ui {

namespace {
constexpr float kTouchWidth = 36.0f;
constexpr float kTrackPadY = 12.0f;
constexpr float kMinThumbHeight = 44.0f;
} // namespace

std::string extractSortInitial(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c <= 32 || c == '[' || c == '(' || c == '"' || c == '\'' ||
            c == '-' || c == '.' || c == '_' || c == '#' || c == '!' ||
            c == '?' || c == '~' || c == ':' || c == '/' || c == '\\' ||
            c == '+' || c == '=' || c == '*' || c == '@' || c == '$' ||
            c == '%' || c == '^' || c == '&') {
            ++i;
            continue;
        }
        if (std::isalpha(c)) {
            return std::string(1, static_cast<char>(std::toupper(c)));
        }
        if (std::isdigit(c)) {
            return "#";
        }
        if (c == 0xD0 && i + 1 < s.size()) {
            unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
            if (c2 == 0x81) {
                return "\xD0\x81";
            } else if (c2 >= 0x90 && c2 <= 0xAF) {
                return std::string{static_cast<char>(c), static_cast<char>(c2)};
            } else if (c2 >= 0xB0 && c2 <= 0xBF) {
                return std::string{static_cast<char>(0xD0), static_cast<char>(c2 - 0x20)};
            }
            return "#";
        }
        if (c == 0xD1 && i + 1 < s.size()) {
            unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
            if (c2 == 0x91) {
                return "\xD0\x81";
            } else if (c2 >= 0x80 && c2 <= 0x8F) {
                return std::string{static_cast<char>(0xD0), static_cast<char>(c2 + 0x20)};
            }
            return "#";
        }
        return "#";
    }
    return "#";
}

TouchFastScrollbar::TouchFastScrollbar(brls::RecyclerFrame* recycler, BadgeProvider badgeProvider)
    : recycler_(recycler), badgeProvider_(std::move(badgeProvider)) {
    setFocusable(false);
    setWidth(kTouchWidth);

    addGestureRecognizer(new brls::PanGestureRecognizer(
        [this](brls::PanGestureStatus status, brls::Sound* sound) {
            if (sound) *sound = brls::SOUND_NONE;
            float maxScroll = 0.0f, viewH = 0.0f, contentH = 0.0f;
            if (!isScrollable(maxScroll, viewH, contentH)) {
                setDragging(false);
                return;
            }
            if (status.state == brls::GestureState::START ||
                status.state == brls::GestureState::STAY) {
                setDragging(true);
                float t = fractionFromScreenY(status.position.y);
                scrollToFraction(t);
            } else if (status.state == brls::GestureState::END ||
                       status.state == brls::GestureState::FAILED ||
                       status.state == brls::GestureState::INTERRUPTED) {
                if (status.state == brls::GestureState::END) {
                    float t = fractionFromScreenY(status.position.y);
                    scrollToFraction(t);
                }
                setDragging(false);
            }
        },
        brls::PanAxis::ANY));

    addGestureRecognizer(new brls::TapGestureRecognizer(
        [this](brls::TapGestureStatus status, brls::Sound* sound) {
            if (sound) *sound = brls::SOUND_NONE;
            float maxScroll = 0.0f, viewH = 0.0f, contentH = 0.0f;
            if (!isScrollable(maxScroll, viewH, contentH)) return;
            if (status.state == brls::GestureState::END) {
                float t = fractionFromScreenY(status.position.y);
                scrollToFraction(t);
                setDragging(false);
            }
        }));

    focusSub_ = brls::Application::getWindowFocusChangedEvent()->subscribe([this](bool focused) {
        if (!focused) {
            setDragging(false);
        }
    });
    focusSubValid_ = true;
}

TouchFastScrollbar::~TouchFastScrollbar() {
    if (focusSubValid_) {
        brls::Application::getWindowFocusChangedEvent()->unsubscribe(focusSub_);
        focusSubValid_ = false;
    }
    dragging_ = false;
    if (imagesPaused_) {
        net::ImageDownloader::instance().resume();
        imagesPaused_ = false;
    }
}

void TouchFastScrollbar::willDisappear(bool resetState) {
    brls::Box::willDisappear(resetState);
    setDragging(false);
}

void TouchFastScrollbar::setBadgeProvider(BadgeProvider provider) {
    badgeProvider_ = std::move(provider);
}

void TouchFastScrollbar::setDragging(bool active) {
    if (dragging_ == active) return;
    dragging_ = active;
    if (dragging_) {
        if (!imagesPaused_) {
            net::ImageDownloader::instance().pause();
            imagesPaused_ = true;
        }
    } else {
        if (imagesPaused_) {
            net::ImageDownloader::instance().resume();
            imagesPaused_ = false;
        }
        currentBadge_.clear();
    }
    invalidate();
}

bool TouchFastScrollbar::isScrollable(float& outMaxScroll, float& outViewHeight, float& outContentHeight) const {
    if (!recycler_ || recycler_->getVisibility() != brls::Visibility::VISIBLE) return false;
    brls::Box* cb = recycler_->getContentBox();
    if (!cb) return false;
    outContentHeight = cb->getHeight();
    outViewHeight = std::max(1.0f, recycler_->getHeight() - recycler_->getPaddingTop() - recycler_->getPaddingBottom());
    outMaxScroll = std::max(0.0f, outContentHeight - outViewHeight);
    return outMaxScroll > 40.0f;
}

float TouchFastScrollbar::fractionFromScreenY(float screenY) {
    const float baseY = lastHeight_ > 0.0f ? lastY_ : getY();
    const float baseH = lastHeight_ > 0.0f ? lastHeight_ : getHeight();
    const float trackTop = baseY + kTrackPadY;
    const float trackH = std::max(1.0f, baseH - 2.0f * kTrackPadY);
    return std::clamp((screenY - trackTop) / trackH, 0.0f, 1.0f);
}

void TouchFastScrollbar::updateBadgeForFraction(float t) {
    if (badgeProvider_) {
        currentBadge_ = badgeProvider_(t);
    } else {
        currentBadge_.clear();
    }
}

void TouchFastScrollbar::scrollToFraction(float t) {
    float maxScroll = 0.0f, viewH = 0.0f, contentH = 0.0f;
    if (!isScrollable(maxScroll, viewH, contentH)) return;
    dragFraction_ = std::clamp(t, 0.0f, 1.0f);
    recycler_->setContentOffsetY(dragFraction_ * maxScroll, false);
    updateBadgeForFraction(dragFraction_);
    invalidate();
}

void TouchFastScrollbar::draw(NVGcontext* vg, float x, float y, float width, float height,
                              brls::Style style, brls::FrameContext* ctx) {
    brls::Box::draw(vg, x, y, width, height, style, ctx);
    lastY_ = y;
    lastHeight_ = height;

    float maxScroll = 0.0f, viewH = 0.0f, contentH = 0.0f;
    if (!isScrollable(maxScroll, viewH, contentH)) return;

    const float trackH = height - 2.0f * kTrackPadY;
    if (trackH <= kMinThumbHeight) return;

    const float frac = dragging_
        ? dragFraction_
        : std::clamp(recycler_->getContentOffsetY() / maxScroll, 0.0f, 1.0f);

    const float thumbH = std::clamp((viewH / contentH) * trackH, kMinThumbHeight, trackH * 0.45f);
    const float trackTop = y + kTrackPadY;
    const float thumbY = trackTop + frac * (trackH - thumbH);

    const bool isLight = ThemeManager::instance().isCurrentThemeLight();
    const NVGcolor accent = ThemeManager::instance().getAccentColor();

    const float trackW = dragging_ ? 8.0f : 6.0f;
    const float trackX = x + width - trackW - 6.0f;

    // Subtle track
    nvgBeginPath(vg);
    nvgRoundedRect(vg, trackX, trackTop, trackW, trackH, trackW * 0.5f);
    nvgFillColor(vg, isLight ? nvgRGBA(0, 0, 0, dragging_ ? 48 : 26)
                             : nvgRGBA(255, 255, 255, dragging_ ? 52 : 26));
    nvgFill(vg);

    // Thumb
    NVGcolor thumbColor = accent;
    thumbColor.a = dragging_ ? 0.96f : 0.72f;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, trackX, thumbY, trackW, thumbH, trackW * 0.5f);
    nvgFillColor(vg, thumbColor);
    nvgFill(vg);

    // Floating letter/index bubble while dragging
    if (dragging_ && !currentBadge_.empty()) {
        const float bubbleH = 54.0f;
        const float bubbleW = currentBadge_.size() > 2 ? std::max(58.0f, 18.0f + currentBadge_.size() * 13.0f) : 54.0f;
        const float bubbleX = trackX - bubbleW - 14.0f;
        const float rawBubbleY = thumbY + thumbH * 0.5f - bubbleH * 0.5f;
        const float bubbleY = std::clamp(rawBubbleY, trackTop, trackTop + trackH - bubbleH);

        // Soft drop shadow
        nvgBeginPath(vg);
        nvgRoundedRect(vg, bubbleX, bubbleY + 3.0f, bubbleW, bubbleH, 14.0f);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, 85));
        nvgFill(vg);

        // Bubble background
        nvgBeginPath(vg);
        nvgRoundedRect(vg, bubbleX, bubbleY, bubbleW, bubbleH, 14.0f);
        nvgFillColor(vg, accent);
        nvgFill(vg);

        // Subtle inner highlight border
        nvgBeginPath(vg);
        nvgRoundedRect(vg, bubbleX + 0.5f, bubbleY + 0.5f, bubbleW - 1.0f, bubbleH - 1.0f, 14.0f);
        nvgStrokeWidth(vg, 1.5f);
        nvgStrokeColor(vg, nvgRGBA(255, 255, 255, 90));
        nvgStroke(vg);

        // Text
        nvgFontFaceId(vg, brls::Application::getFont(brls::FONT_REGULAR));
        nvgFontSize(vg, currentBadge_.size() > 2 ? 18.0f : 26.0f);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, nvgRGBA(255, 255, 255, 255));
        nvgText(vg, bubbleX + bubbleW * 0.5f, bubbleY + bubbleH * 0.5f, currentBadge_.c_str(), nullptr);
    }
}

TouchFastScrollbar* TouchFastScrollbar::attach(brls::RecyclerFrame* recycler,
                                               BadgeProvider badgeProvider,
                                               float topInset,
                                               float bottomInset,
                                               float rightInset) {
    if (!recycler) return nullptr;
    auto* parent = dynamic_cast<brls::Box*>(recycler->getParent());
    if (!parent) return nullptr;

    auto* sb = new TouchFastScrollbar(recycler, std::move(badgeProvider));
    sb->setPositionType(brls::PositionType::ABSOLUTE);
    sb->setPositionTop(topInset);
    sb->setPositionBottom(bottomInset);
    sb->setPositionRight(rightInset);
    parent->addView(sb);
    return sb;
}

} // namespace ui
