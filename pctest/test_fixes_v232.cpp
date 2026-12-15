#include <cassert>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

#include "catalog/catalog_fallback.hpp"
#include "config/config.h"
#include "net/image_policy.hpp"
#include "ui/downloads_layout_helper.hpp"

int main() {
    // 1. App release metadata & .nro download mirror URLs
    {
        catalog::resetMirrorSessionState();
        catalog::setMirrorPreference(catalog::MirrorPreference::Auto);
        catalog::setPreferChinaMirrors(false);

        const std::string apiUrl = "https://api.github.com/repos/Langegen/TorrentShopNX/releases/latest";
        auto metaDefault = catalog::getAppReleaseMetadataUrls(apiUrl);
        assert(metaDefault.size() == 3);
        assert(metaDefault[0] == apiUrl);
        assert(metaDefault[1].find("gitlab.com/i3sey/catalog-data") != std::string::npos);
        assert(metaDefault[2].find("gitverse.ru/api/repos/i3sey/catalog-data") != std::string::npos);

        catalog::setPreferChinaMirrors(true);
        auto metaChina = catalog::getAppReleaseMetadataUrls(apiUrl);
        assert(metaChina.size() == 3);
        assert(metaChina[0].find("gitlab.com/i3sey/catalog-data") != std::string::npos);
        assert(metaChina[1].find("gitverse.ru/api/repos/i3sey/catalog-data") != std::string::npos);
        assert(metaChina[2] == apiUrl);

        const std::string dlUrl = "https://github.com/Langegen/TorrentShopNX/releases/download/v2.31/TorrentShopNX.nro";
        auto dlChina = catalog::getAppReleaseDownloadUrls(dlUrl);
        assert(dlChina.size() == 5);
        assert(dlChina[0].find("gitlab.com/i3sey/catalog-data/-/raw/main/releases/TorrentShopNX.nro") != std::string::npos);
        assert(dlChina[1].find("gitverse.ru/api/repos/i3sey/catalog-data/raw/branch/main/releases/TorrentShopNX.nro") != std::string::npos);
        assert(dlChina[2] == "https://gh-proxy.com/" + dlUrl);
        assert(dlChina[3] == "https://ghfast.top/" + dlUrl);
        assert(dlChina[4] == dlUrl);

        catalog::setPreferChinaMirrors(false);
        catalog::setMirrorPreference(catalog::MirrorPreference::GitHub);
        auto dlGlobal = catalog::getAppReleaseDownloadUrls(dlUrl);
        assert(dlGlobal.size() == 5);
        assert(dlGlobal[0] == dlUrl);
        assert(dlGlobal[1] == "https://gh-proxy.com/" + dlUrl);
        assert(dlGlobal[2] == "https://ghfast.top/" + dlUrl);

        auto customOnly = catalog::getAppReleaseMetadataUrls("https://example.org/custom.json");
        assert(customOnly.size() == 1 && customOnly[0] == "https://example.org/custom.json");

        catalog::setMirrorPreference(catalog::MirrorPreference::Auto);
    }

    // 2. HostCooldownTracker escalation across soft cooldowns (2s -> 3s -> 3600s) + idle decay
    {
        net::HostCooldownTracker tracker;
        using Clock = net::HostCooldownTracker::Clock;
        const auto t0 = Clock::now();
        bool hard = false;
        Clock::time_point until{};

        // Fail #1 -> 2s soft cooldown
        auto f1 = tracker.markFailed("i5.imageban.ru", t0);
        assert(f1.consecutiveFails == 1 && f1.cooldownSec == 2);
        assert(tracker.isInCooldown("i5.imageban.ru", t0 + std::chrono::seconds(1), hard, until));
        assert(!hard);

        // After 2.5s cooldown expires, entry must stay intact for escalation!
        assert(!tracker.isInCooldown("i5.imageban.ru", t0 + std::chrono::seconds(3), hard, until));

        // Fail #2 -> 3s soft cooldown
        auto f2 = tracker.markFailed("i5.imageban.ru", t0 + std::chrono::seconds(3));
        assert(f2.consecutiveFails == 2 && f2.cooldownSec == 3);
        assert(!tracker.isInCooldown("i5.imageban.ru", t0 + std::chrono::seconds(7), hard, until));

        // Fail #3 -> 3600s hard cooldown
        auto f3 = tracker.markFailed("i5.imageban.ru", t0 + std::chrono::seconds(7));
        assert(f3.consecutiveFails == 3 && f3.cooldownSec == 3600);
        assert(tracker.isInCooldown("i5.imageban.ru", t0 + std::chrono::seconds(600), hard, until));
        assert(hard);

        // After >1h, hard cooldown clears
        assert(!tracker.isInCooldown("i5.imageban.ru", t0 + std::chrono::seconds(4000), hard, until));
        auto fAfter = tracker.markFailed("i5.imageban.ru", t0 + std::chrono::seconds(4000));
        assert(fAfter.consecutiveFails == 1 && fAfter.cooldownSec == 2);

        // Idle decay (>5 min since last fail) resets counter even before 3 fails
        assert(!tracker.isInCooldown("i5.imageban.ru", t0 + std::chrono::seconds(4500), hard, until));
        auto fDecay = tracker.markFailed("i5.imageban.ru", t0 + std::chrono::seconds(4500));
        assert(fDecay.consecutiveFails == 1);

        // markSuccess clears state completely
        tracker.markSuccess("i5.imageban.ru");
        assert(!tracker.isInCooldown("i5.imageban.ru", t0 + std::chrono::seconds(4501), hard, until));

        assert(net::isNonTransientImageCurlError(6));   // CURLE_COULDNT_RESOLVE_HOST
        assert(net::isNonTransientImageCurlError(35));  // CURLE_SSL_CONNECT_ERROR
        assert(net::isNonTransientImageCurlError(60));  // CURLE_PEER_FAILED_VERIFICATION
        assert(net::isNonTransientImageCurlError(63));  // CURLE_FILESIZE_EXCEEDED
        assert(!net::isNonTransientImageCurlError(28)); // CURLE_OPERATION_TIMEDOUT

        // Image dimension safety, target resize, and HTTP 400/404/410 policies
        assert(net::isImageDimensionsSafeToDecode(1920, 1080));
        assert(net::isImageDimensionsSafeToDecode(4096, 2160));
        assert(!net::isImageDimensionsSafeToDecode(0, 100));
        assert(!net::isImageDimensionsSafeToDecode(-1, 100));
        assert(!net::isImageDimensionsSafeToDecode(9000, 100));
        assert(!net::isImageDimensionsSafeToDecode(5000, 5000)); // 25 MP > 20 MP limit

        auto tFullLarge = net::computeImageTargetSize(3840, 2160, true);
        assert(tFullLarge.needsResize && tFullLarge.width == 1280 && tFullLarge.height == 720);
        auto tFullOk = net::computeImageTargetSize(1000, 800, true);
        assert(!tFullOk.needsResize && tFullOk.width == 1000 && tFullOk.height == 800);

        auto tThumbWide = net::computeImageTargetSize(1280, 720, false);
        assert(tThumbWide.needsResize && tThumbWide.width == 256 && tThumbWide.height == 144);
        auto tThumbPortrait = net::computeImageTargetSize(600, 900, false);
        assert(tThumbPortrait.needsResize && tThumbPortrait.width == 171 && tThumbPortrait.height == 256);
        auto tThumbOk = net::computeImageTargetSize(160, 200, false);
        assert(!tThumbOk.needsResize && tThumbOk.width == 160 && tThumbOk.height == 200);

        assert(net::isPermanentImageHttpFailure(400));
        assert(net::isPermanentImageHttpFailure(404));
        assert(net::isPermanentImageHttpFailure(410));
        assert(!net::isPermanentImageHttpFailure(403));
        assert(!net::isPermanentImageHttpFailure(429));
        assert(!net::isPermanentImageHttpFailure(500));
        assert(!net::isPermanentImageHttpFailure(503));
        assert(!net::isPermanentImageHttpFailure(0));

        assert(net::shouldSuppressImageErrorBody(400));
        assert(net::shouldSuppressImageErrorBody(404));
        assert(net::shouldSuppressImageErrorBody(410));
        assert(!net::shouldSuppressImageErrorBody(500));
        assert(!net::shouldSuppressImageErrorBody(0));

        assert(net::shouldImmediatelyFallbackImageHttp(0));
        assert(net::shouldImmediatelyFallbackImageHttp(400));
        assert(net::shouldImmediatelyFallbackImageHttp(404));
        assert(net::shouldImmediatelyFallbackImageHttp(410));
        assert(net::shouldImmediatelyFallbackImageHttp(429));
        assert(net::shouldImmediatelyFallbackImageHttp(503));
        assert(!net::shouldImmediatelyFallbackImageHttp(500));
    }

    // 3. DownloadsView flat layout & auto-expand cap
    {
        assert(ui::shouldAutoExpandDownloadGroup(true, false, 12));
        assert(ui::shouldAutoExpandDownloadGroup(false, true, 5));
        assert(!ui::shouldAutoExpandDownloadGroup(true, false, 13));
        assert(!ui::shouldAutoExpandDownloadGroup(true, false, 279));
        assert(!ui::shouldAutoExpandDownloadGroup(false, false, 4));

        std::vector<std::string> queueTopics;
        std::vector<size_t> indices;
        for (size_t i = 0; i < 300; ++i) {
            queueTopics.push_back("mhr_dlc_" + std::to_string(i));
            indices.push_back(i);
        }

        // Collapsed group of 300 items -> exactly 1 row
        std::vector<ui::DownloadsGroupLayoutInput> groups = {
            { "mhr_group", false, indices }
        };
        auto collapsedRows = ui::buildDownloadsDisplayRows(groups, [&](size_t idx) { return queueTopics[idx]; });
        assert(collapsedRows.size() == 1);
        assert(collapsedRows[0].kind == ui::DownloadsDisplayRow::Kind::GroupHeader);
        assert(collapsedRows[0].stableKey == "G:mhr_group");

        // Expanded group of 300 items -> 301 flat rows with unique stableKeys
        groups[0].is_expanded = true;
        auto expandedRows = ui::buildDownloadsDisplayRows(groups, [&](size_t idx) { return queueTopics[idx]; });
        assert(expandedRows.size() == 301);
        assert(expandedRows[0].kind == ui::DownloadsDisplayRow::Kind::GroupHeader);
        assert(expandedRows[1].kind == ui::DownloadsDisplayRow::Kind::Component);
        assert(expandedRows[1].stableKey == "C:mhr_dlc_0");
        assert(expandedRows[300].stableKey == "C:mhr_dlc_299");
        std::unordered_set<std::string> uniqueKeys;
        for (const auto& r : expandedRows) uniqueKeys.insert(r.stableKey);
        assert(uniqueKeys.size() == 301);
    }

    // 4. ConfigManager::ScopedSaveBatch coalesces multiple setters into 1 disk write
    {
        const std::string tmpCfg = "pctest/tmp_test_config_batch.ini";
        std::error_code ec;
        std::filesystem::remove(tmpCfg, ec);
        std::filesystem::remove(tmpCfg + ".tmp", ec);
        std::filesystem::remove(tmpCfg + ".bak", ec);

        _putenv_s("TSNX_CONFIG_PATH", tmpCfg.c_str());
        auto& cfg = config::ConfigManager::instance();
        const uint64_t before = cfg.saveCountForTest();

        {
            config::ConfigManager::ScopedSaveBatch outer(cfg);
            {
                config::ConfigManager::ScopedSaveBatch inner(cfg);
                cfg.setLastCatalogFullTime(111111);
                cfg.setLastCatalogDiffTime(222222);
                cfg.setLastCatalogUpdateDate("2026-12-15");
                cfg.setCatalogAppVersion("2.32");
                assert(cfg.saveCountForTest() == before); // inner batch exits without flushing
            }
            assert(cfg.saveCountForTest() == before); // still inside outer batch
        }
        assert(cfg.saveCountForTest() == before + 1); // exactly 1 write after all 4 setters

        // Empty batch without any dirty writes causes 0 saves
        {
            config::ConfigManager::ScopedSaveBatch noop(cfg);
        }
        assert(cfg.saveCountForTest() == before + 1);

        cfg.load();
        assert(cfg.getLastCatalogFullTime() == 111111);
        assert(cfg.getLastCatalogDiffTime() == 222222);
        assert(cfg.getLastCatalogUpdateDate() == "2026-12-15");
        assert(cfg.getCatalogAppVersion() == "2.32");

        std::filesystem::remove(tmpCfg, ec);
        std::filesystem::remove(tmpCfg + ".tmp", ec);
        std::filesystem::remove(tmpCfg + ".bak", ec);
    }

    std::cout << "test_fixes_v232: ALL PASSED\n";
    return 0;
}
