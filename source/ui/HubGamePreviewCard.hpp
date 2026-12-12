#pragma once

#include <borealis.hpp>
#include <functional>
#include <memory>
#include <string>
#include "../GameData.hpp"

namespace ui {

// Shared 5-across preview game card used inside the Retro and PC Master-Detail panes.
// Matches PreviewGameCard in CollectionsView (158x302 px, glass card, focus glow & scale).
class HubGamePreviewCard : public brls::Box {
public:
    HubGamePreviewCard(const Game& game,
                       int colIndex,
                       const std::shared_ptr<bool>& imageToken,
                       bool fitCover,
                       const std::string& retroConsoleId,
                       bool isInstalledOnSd,
                       std::function<void()> onFavoriteToggled,
                       std::function<void()> onBackToSidebar);

    void onFocusGained() override;
    void onFocusLost() override;
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    Game game_;
    std::string retroConsoleId_;
    brls::Label* titleLabel_ = nullptr;
    float scale_ = 1.0f;
    float glow_ = 0.0f;
};

} // namespace ui
