#pragma once

#include <borealis.hpp>
#include <functional>
#include <string>

namespace ui {

// Right-edge touch/mouse fast scrollbar overlay for a brls::RecyclerFrame.
// Never accepts gamepad focus. Pauses ImageDownloader while actively dragging
// so rapid scrolling stays smooth and responsive.
class TouchFastScrollbar : public brls::Box {
public:
    // Maps normalized scroll fraction t in [0.0, 1.0] to an optional floating
    // badge string (e.g. "A", "М", "2024"). Return empty string for no bubble.
    using BadgeProvider = std::function<std::string(float t)>;

    TouchFastScrollbar(brls::RecyclerFrame* recycler, BadgeProvider badgeProvider = nullptr);
    ~TouchFastScrollbar() override;

    void willDisappear(bool resetState = false) override;
    void setBadgeProvider(BadgeProvider provider);
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

    // Convenience helper: attaches a TouchFastScrollbar as an absolute overlay
    // aligned to the right edge of `recycler`'s parent Box.
    static TouchFastScrollbar* attach(brls::RecyclerFrame* recycler,
                                      BadgeProvider badgeProvider = nullptr,
                                      float topInset = 86.0f,
                                      float bottomInset = 14.0f,
                                      float rightInset = 4.0f);

private:
    bool isScrollable(float& outMaxScroll, float& outViewHeight, float& outContentHeight) const;
    float fractionFromScreenY(float screenY);
    void scrollToFraction(float t);
    void setDragging(bool active);
    void updateBadgeForFraction(float t);

    brls::RecyclerFrame* recycler_ = nullptr;
    BadgeProvider badgeProvider_;

    float lastY_ = 0.0f;
    float lastHeight_ = 0.0f;
    bool dragging_ = false;
    bool imagesPaused_ = false;
    float dragFraction_ = 0.0f;
    std::string currentBadge_;
    brls::Event<bool>::Subscription focusSub_;
    bool focusSubValid_ = false;
};

// Extracts uppercase ASCII letter, Cyrillic letter (UTF-8 А-Я/Ё), or "#" from an already cleaned title.
std::string extractSortInitial(const std::string& cleanedTitle);

} // namespace ui
