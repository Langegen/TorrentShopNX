#pragma once

#include <borealis.hpp>
#include <functional>
#include "../GameData.hpp"
#include "../catalog/filter_manager.hpp"
#include "../utils/switch_utils.h"
#include "../catalog/port_version.hpp"

namespace installer { struct InstalledPort; }

namespace ui {

class GameDetailView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("game_detail_view.xml");

    GameDetailView(const Game& game, const std::string& retro_console_id = "", uint64_t handoff_context = 0);
    ~GameDetailView();
    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;
    void willDisappear(bool resetState = false) override;
    void onPause() override;
    void onResume() override;
    static brls::View* create(); // XML support stub

    void updateFavoriteButton();
    // Retro games: "Download" or "On SD" when the game is already on the card.
    void updateRetroDownloadButton();
    void confirmRetroRemoval();

private:
    // Switch games: looks the title id up on the console in the background,
    // then marks the card ("Installed" badge, button text and color).
    void checkInstalled();
    // `appId`: the release's game that is installed (a multi-game release holds several)
    void applyInstalledState(const util::InstalledGameInfo& info, uint64_t appId);
    void applyPortInstalledState(const installer::InstalledPort& port, bool installed);
    void updateModButtons(uint64_t appId = 0);
    void updateHandoffButton(bool available);
    void updateNavigationRoutes();
    void rebuildMetaBox();
    void applySelectedRetroVariant();
    std::string activeRetroInstallKey() const;
    void attachBadgeTap(brls::Box* badge, std::function<void()> onTap);
    void openFilteredCatalog(const catalog::FilterSortState& state, const std::string& filterLabel);

    Game game_;
    uint64_t handoffContext_ = 0;
    bool handoffCandidate_ = false;
    bool paused_ = false;
    std::string retro_console_id_;
    bool hasRetroVariants_ = false;
    size_t selectedVariantIdx_ = 0;
    std::shared_ptr<bool> imageToken;
    std::shared_ptr<bool> alive_;
    bool isSwitchRelease_ = false;
    bool isPcRelease_ = false;
    bool installCheckRunning_ = false;
    brls::Box* installedBadge_ = nullptr;
    catalog::PortUpdateStatus portUpdateStatus_ = catalog::PortUpdateStatus::VersionUnavailable;
    std::string portInstalledVersion_;
    std::string portInstalledVariant_;
    std::time_t portInstalledAt_ = 0;
    uint64_t resolvedAppId_ = 0;
    util::SdkVersion installedGameSdk_;

    BRLS_BIND(brls::ScrollingFrame, scroll, "scroll");
    BRLS_BIND(brls::Box, contentBox, "contentBox");
    BRLS_BIND(brls::Image, cover, "cover");
    BRLS_BIND(brls::Label, title, "title");
    BRLS_BIND(brls::Box, badgesBox, "badgesBox");
    BRLS_BIND(brls::Box, coverFrame, "coverFrame");
    BRLS_BIND(brls::Box, metaBox, "metaBox");
    BRLS_BIND(brls::Label, description, "description");
    BRLS_BIND(brls::Label, descriptionHeader, "descriptionHeader");
    BRLS_BIND(brls::Box, screenshotsContainer, "screenshotsContainer");
    BRLS_BIND(brls::Box, screenshotsBox, "screenshotsBox");
    BRLS_BIND(brls::HScrollingFrame, screenshotsScroll, "screenshotsScroll");
    BRLS_BIND(brls::Button, btnDownload, "btnDownload");
    BRLS_BIND(brls::Button, btnHbpDetail, "btnHbpDetail");
    BRLS_BIND(brls::Button, btnVersion, "btnVersion");
    BRLS_BIND(brls::Button, btnQr, "btnQr");
    BRLS_BIND(brls::Button, btnFavorite, "btnFavorite");
    BRLS_BIND(brls::Button, btnModCd, "btnModCd");
    BRLS_BIND(brls::Button, btnModKit, "btnModKit");

    brls::View* firstScr_ = nullptr;
};

} // namespace ui
