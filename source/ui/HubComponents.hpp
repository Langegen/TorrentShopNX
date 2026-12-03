#pragma once

#include <borealis.hpp>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ui {

// ---- Color helpers ---------------------------------------------------------

NVGcolor hubWithAlpha(NVGcolor c, unsigned char alpha);
NVGcolor hubBlendColor(NVGcolor a, NVGcolor b, float t);
NVGcolor hubTextOn(NVGcolor bg);
NVGcolor hubReadableAccent(NVGcolor base);

struct HubBannerPalette {
    NVGcolor startCol;
    NVGcolor midCol;
    NVGcolor endCol;
};

HubBannerPalette hubPaletteFromColor(NVGcolor baseColor);

bool hubIsDescendantOf(brls::View* view, brls::View* ancestor);

// ---- Status chips ----------------------------------------------------------

enum class ChipTone {
    Ok,
    Warn,
    Error,
    Accent,
    Neutral,
    OnBanner,
    OnBannerGold
};

// Creates a styled single-line chip box with padding and rounded corners.
brls::Box* makeStatusChip(const std::string& text, ChipTone tone, float marginLeft = 0.0f);

// ---- Sidebar ---------------------------------------------------------------

class HubSidebarPanel : public brls::Box {
public:
    explicit HubSidebarPanel(float width = 348.0f);
    void applyTheme();
    brls::ScrollingFrame* scroll() const { return scroll_; }
    brls::Box* list() const { return list_; }

private:
    brls::ScrollingFrame* scroll_ = nullptr;
    brls::Box* list_ = nullptr;
};

brls::Box* makeSidebarSectionHeader(const std::string& titleText);
brls::Box* makeSidebarDivider();

class HubSidebarRow : public brls::Box {
public:
    HubSidebarRow(const std::string& iconId,
                  const std::string& title,
                  const std::string& countText,
                  NVGcolor iconColor,
                  bool isMain,
                  std::function<void()> onFocus,
                  std::function<void()> onActivate,
                  std::function<void()> onTouchSelect,
                  bool iconPreserveOwnColors = false);

    void setSelected(bool selected);
    bool isSelected() const { return selected_; }
    void setCountText(const std::string& text);
    void setStatusDot(bool visible, NVGcolor color = nvgRGBA(0, 0, 0, 0));
    void setBadge(const std::string& text, NVGcolor bg, NVGcolor fg);
    void setRightNavigationHandler(std::function<brls::View*()> handler);

    brls::View* getNextFocus(brls::FocusDirection direction, brls::View* currentView) override;
    void onFocusGained() override;
    void onFocusLost() override;
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    void updateTextColors();

    std::string iconId_;
    NVGcolor iconColor_;
    bool iconPreserveOwnColors_ = false;
    bool selected_ = false;
    bool dotVisible_ = false;
    NVGcolor dotColor_ = nvgRGBA(0, 0, 0, 0);
    std::string lastCountText_;

    brls::Label* titleLabel_ = nullptr;
    brls::Box* badgeBox_ = nullptr;
    brls::Label* badgeLabel_ = nullptr;
    brls::Label* countLabel_ = nullptr;

    std::function<void()> onFocus_;
    std::function<void()> onActivate_;
    std::function<void()> onTouchSelect_;
    std::function<brls::View*()> onNavigateRight_;
};

// ---- Hero Banner -----------------------------------------------------------

class HubHeroButton : public brls::Box {
public:
    HubHeroButton(const std::string& text,
                  NVGcolor focusTextColor,
                  std::function<void()> onClick,
                  std::function<void()> onBack = nullptr);

    void setContent(const std::string& text,
                    NVGcolor focusTextColor,
                    std::function<void()> onClick,
                    std::function<void()> onBack = nullptr);

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    NVGcolor focusTextColor_;
    std::string lastText_;
    brls::Label* label_ = nullptr;
    std::function<void()> onClick_;
    std::function<void()> onBack_;
    float scale_ = 1.0f;
    float glow_ = 0.0f;
};

class HubHeroBanner : public brls::Box {
public:
    struct ChipSpec {
        std::string text;
        ChipTone tone = ChipTone::OnBanner;
        bool operator==(const ChipSpec& o) const { return text == o.text && tone == o.tone; }
    };

    struct Content {
        std::string iconId;
        std::string artResPath;
        std::string title;
        std::string desc;
        std::vector<ChipSpec> chips;
        NVGcolor baseColor{};
        std::optional<HubBannerPalette> paletteOverride;
        std::string ctaText;
        std::function<void()> onCta;
        std::function<void()> onBack;
    };

    HubHeroBanner();
    HubHeroBanner(const std::string& iconId,
                  const std::string& title,
                  const std::string& desc,
                  const std::vector<ChipSpec>& chips,
                  NVGcolor baseColor,
                  const std::string& ctaText,
                  std::function<void()> onCta,
                  std::function<void()> onBack = nullptr);
    ~HubHeroBanner() override;

    void setContent(const Content& content, bool animateCrossfade = true);

    brls::Box* button() const { return ctaBtn_; }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    HubBannerPalette blendedPalette(float t) const;
    void drawArtLayer(NVGcontext* vg, float x, float y, float width, float height,
                      const std::string& artPath, const std::string& iconId,
                      const HubBannerPalette& pal, float layerAlpha);

    std::shared_ptr<std::atomic<bool>> alive_;

    bool hasContent_ = false;
    bool hasPrev_ = false;
    std::string currIconId_;
    std::string currArtPath_;
    HubBannerPalette currPal_{};

    std::string prevIconId_;
    std::string prevArtPath_;
    HubBannerPalette prevPal_{};

    std::chrono::steady_clock::time_point transitionStart_{};
    bool artFading_ = false;
    std::chrono::steady_clock::time_point artFadeStart_{};

    std::string lastTitle_;
    std::string lastDesc_;
    std::vector<ChipSpec> lastChips_;

    brls::Box* pillsRow_ = nullptr;
    brls::Label* titleLbl_ = nullptr;
    brls::Label* descLbl_ = nullptr;
    HubHeroButton* ctaBtn_ = nullptr;
    std::function<void()> onCta_;
    std::function<void()> onBack_;
};

// ---- Section Heading & Managed List Row -----------------------------------

brls::Box* makeHubSectionHeading(const std::string& titleText,
                                 NVGcolor accentColor,
                                 const std::string& rightMeta = "");

class HubManagedRow : public brls::Box {
public:
    HubManagedRow(const std::string& iconId,
                  NVGcolor iconColor,
                  bool iconPreserveOwnColors,
                  const std::string& title,
                  const std::string& subtitle,
                  const std::vector<std::pair<std::string, ChipTone>>& inlineChips,
                  const std::string& rightMeta,
                  const std::vector<std::pair<std::string, ChipTone>>& rightChips,
                  bool isAccentAction = false);

    void onFocusGained() override;
    void onFocusLost() override;
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    std::string iconId_;
    NVGcolor iconColor_;
    bool iconPreserveOwnColors_ = false;
    bool isAccentAction_ = false;
    brls::Label* titleLabel_ = nullptr;
    float glow_ = 0.0f;
};

} // namespace ui
