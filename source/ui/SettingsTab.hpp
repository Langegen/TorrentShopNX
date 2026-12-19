#pragma once

#include <borealis.hpp>
#include <functional>

namespace ui {

struct AppReleaseInfo {
    bool ok = false;
    std::string version;
    std::string url;
    std::string sha256;
    std::string sourceUrl;
    int lastStatus = 0;
};

AppReleaseInfo fetchLatestAppRelease(const std::string& primaryUrl,
                                     const std::atomic<bool>* cancelFlag = nullptr);

void downloadAndInstallAppUpdate(const std::string& url, const std::string& version,
                                 std::function<void(bool)> onFinished = nullptr,
                                 const std::string& expectedSha256 = "");

class SettingsTab : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("tabs/settings.xml");

    SettingsTab();
    ~SettingsTab() override;
    void onContentAvailable() override;
    void willAppear(bool resetState = false) override;
    void willDisappear(bool resetState = false) override;

private:
    std::shared_ptr<bool> aliveToken_;
    BRLS_BIND(brls::TabFrame, tabFrame, "tabFrame");

    brls::View* buildGeneralTab();
    brls::View* buildUpdatesTab();
    brls::View* buildAppearanceTab();
    brls::View* buildDownloadsTab();
    brls::View* buildRetroTab();
    brls::View* buildStorageTab();
    brls::View* buildReportTab();
    brls::View* buildAboutTab();
};

} // namespace ui
