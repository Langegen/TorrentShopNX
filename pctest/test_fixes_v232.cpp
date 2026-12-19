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

        // Wave deduplication: 4 concurrent failures within the active cooldown window
        // must coalesce to 1 failure (cannot jump straight to the 1-hour hard ban).
        const auto tw = t0 + std::chrono::seconds(5000);
        auto w1a = tracker.markFailed("fastly.jsdelivr.net", tw);
        assert(w1a.consecutiveFails == 1 && w1a.cooldownSec == 2);
        auto w1b = tracker.markFailed("fastly.jsdelivr.net", tw + std::chrono::milliseconds(100));
        auto w1c = tracker.markFailed("fastly.jsdelivr.net", tw + std::chrono::milliseconds(200));
        auto w1d = tracker.markFailed("fastly.jsdelivr.net", tw + std::chrono::milliseconds(300));
        assert(w1b.consecutiveFails == 1 && w1c.consecutiveFails == 1 && w1d.consecutiveFails == 1);
        assert(tracker.isInCooldown("fastly.jsdelivr.net", tw + std::chrono::seconds(1), hard, until));
        assert(!hard);

        // Distinct waves after each cooldown expiry escalate 1 (2s) -> 2 (3s) -> 3 (3600s)
        auto w2 = tracker.markFailed("fastly.jsdelivr.net", tw + std::chrono::seconds(3));
        assert(w2.consecutiveFails == 2 && w2.cooldownSec == 3);
        auto w3 = tracker.markFailed("fastly.jsdelivr.net", tw + std::chrono::seconds(7));
        assert(w3.consecutiveFails == 3 && w3.cooldownSec == 3600);
        assert(tracker.isInCooldown("fastly.jsdelivr.net", tw + std::chrono::seconds(100), hard, until));
        assert(hard);

        // clear() clears both soft and hard cooldowns immediately
        tracker.markFailed("cdn.jsdelivr.net", tw);
        tracker.clear();
        assert(!tracker.isInCooldown("fastly.jsdelivr.net", tw + std::chrono::seconds(101), hard, until));
        assert(!tracker.isInCooldown("cdn.jsdelivr.net", tw + std::chrono::seconds(1), hard, until));

        // Host-level HTTP failures (403/502/504)
        assert(net::isHostLevelImageHttpFailure(403));
        assert(net::isHostLevelImageHttpFailure(502));
        assert(net::isHostLevelImageHttpFailure(504));
        assert(!net::isHostLevelImageHttpFailure(200));
        assert(!net::isHostLevelImageHttpFailure(400));
        assert(!net::isHostLevelImageHttpFailure(404));
        assert(!net::isHostLevelImageHttpFailure(410));
        assert(!net::isHostLevelImageHttpFailure(429));
        assert(!net::isHostLevelImageHttpFailure(500));
        assert(!net::isHostLevelImageHttpFailure(503));
        assert(!net::isHostLevelImageHttpFailure(0));

        // CoverMirrorOrder ordering for Switch & Retro covers
        {
            const std::string swCover =
                "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/covers/6953089.jpg";
            const std::string swGl =
                "https://gitlab.com/i3sey/catalog-data/-/raw/main/covers/switch/6953089.jpg";
            const std::string swFj =
                "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/covers/6953089.jpg";
            const std::string swCj =
                "https://cdn.jsdelivr.net/gh/Langegen/switch-game-collection@main/covers/6953089.jpg";

            auto ordGl = net::catalogCoverFallbacks(swCover, net::CoverMirrorOrder::GitLab);
            assert(ordGl.size() == 4 && ordGl[0] == swGl && ordGl[1] == swCover && ordGl[2] == swFj && ordGl[3] == swCj);

            auto ordGh = net::catalogCoverFallbacks(swGl, net::CoverMirrorOrder::GitHub);
            assert(ordGh.size() == 4 && ordGh[0] == swCover && ordGh[1] == swGl && ordGh[2] == swFj && ordGh[3] == swCj);

            auto ordJs = net::catalogCoverFallbacks(swCover, net::CoverMirrorOrder::JsDelivr);
            assert(ordJs.size() == 4 && ordJs[0] == swFj && ordJs[1] == swCj && ordJs[2] == swCover && ordJs[3] == swGl);

            auto ordDef = net::catalogCoverFallbacks(swCover, net::CoverMirrorOrder::Default);
            assert(ordDef.size() == 4 && ordDef[0] == swCover && ordDef[1] == swGl && ordDef[2] == swFj && ordDef[3] == swCj);

            const std::string retroCover =
                "https://raw.githubusercontent.com/Langegen/console-games/main/covers/ps1/game_1.jpg";
            const std::string retroGl =
                "https://gitlab.com/i3sey/catalog-data/-/raw/main/retro/covers/ps1/game_1.jpg";
            auto retroOrdGl = net::catalogCoverFallbacks(retroCover, net::CoverMirrorOrder::GitLab);
            assert(retroOrdGl.size() == 4 && retroOrdGl[0] == retroGl && retroOrdGl[1] == retroCover);
        }

        // Session-sticky catalog::effectiveCoverMirrorOrder()
        {
            catalog::resetMirrorSessionState();
            catalog::setMirrorPreference(catalog::MirrorPreference::GitLabMirror);
            catalog::setPreferChinaMirrors(true);
            assert(catalog::effectiveCoverMirrorOrder() == catalog::MirrorPreference::GitLabMirror);

            catalog::setMirrorPreference(catalog::MirrorPreference::GitHub);
            assert(catalog::effectiveCoverMirrorOrder() == catalog::MirrorPreference::GitHub);

            catalog::setMirrorPreference(catalog::MirrorPreference::Auto);
            assert(catalog::effectiveCoverMirrorOrder() == catalog::MirrorPreference::JsDelivr);

            catalog::recordMirrorSuccess("https://gitlab.com/i3sey/catalog-data/-/raw/main/covers/switch/6953089.jpg");
            assert(catalog::effectiveCoverMirrorOrder() == catalog::MirrorPreference::GitLabMirror);

            catalog::recordMirrorSuccess("https://raw.githubusercontent.com/Langegen/switch-game-collection/main/covers/6953089.jpg");
            assert(catalog::effectiveCoverMirrorOrder() == catalog::MirrorPreference::GitHub);

            catalog::setPreferChinaMirrors(false);
            catalog::resetMirrorSessionState();
            assert(catalog::effectiveCoverMirrorOrder() == catalog::MirrorPreference::Auto);
        }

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
        assert(tFullLarge.needsResize && tFullLarge.width == 1920 && tFullLarge.height == 1080);
        auto tFull1080 = net::computeImageTargetSize(1920, 1080, true);
        assert(!tFull1080.needsResize && tFull1080.width == 1920 && tFull1080.height == 1080);
        auto tFullOk = net::computeImageTargetSize(1000, 800, true);
        assert(!tFullOk.needsResize && tFullOk.width == 1000 && tFullOk.height == 800);
        auto tFullPortrait = net::computeImageTargetSize(1080, 1920, true);
        assert(tFullPortrait.needsResize && tFullPortrait.width == 608 && tFullPortrait.height == 1080);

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

        // URL normalization, multi-candidate original resolution, and proxy fallback policy
        assert(net::normalizeImageUrl("  https://wsrv.nl/?url=https://img-eshop.cdn.nintendo.net/i/abc.jpg&output=jpg  ") ==
               "http://wsrv.nl/?url=https://img-eshop.cdn.nintendo.net/i/abc.jpg&output=jpg");
        assert(net::normalizeImageUrl("https://i114.fastpic.ru/thumb/2020/1202/e7/abc.jpeg") ==
               "http://i114.fastpic.org/thumb/2020/1202/e7/abc.jpeg");
        assert(net::normalizeImageUrl("https://images.vfl.ru/ii/1606038511/09d8f0d6/32395405_s.jpg") ==
               "http://images.vfl.ru/ii/1606038511/09d8f0d6/32395405_s.jpg");

        {
            auto ibUrls = net::getOriginalImageUrls("https://i8.imageban.ru/thumbs/2026.12.13/0ba1c97487bd9c14f96fd9974df592fe.jpg");
            assert(ibUrls.size() == 2);
            assert(ibUrls[0] == "https://i8.imageban.ru/out/2026/12/13/0ba1c97487bd9c14f96fd9974df592fe.jpg");
            assert(ibUrls[1] == "https://i8.imageban.ru/out/2026/12/13/0ba1c97487bd9c14f96fd9974df592fe.png");
            assert(net::getOriginalImageUrl("https://i8.imageban.ru/thumbs/2026.12.13/0ba1c97487bd9c14f96fd9974df592fe.jpg") == ibUrls[0]);
        }
        {
            auto fpUrls = net::getOriginalImageUrls("https://i129.fastpic.org/thumb/2026/1208/40/abc.jpeg");
            assert(fpUrls.size() == 3);
            assert(fpUrls[0] == "http://i129.fastpic.org/big/2026/1208/40/abc.jpg");
            assert(fpUrls[1] == "http://i129.fastpic.org/big/2026/1208/40/abc.png");
            assert(fpUrls[2] == "http://i129.fastpic.org/big/2026/1208/40/abc.jpeg");
            assert(net::getOriginalImageUrl("https://i129.fastpic.org/thumb/2026/1208/40/abc.jpeg") == fpUrls[0]);
        }
        {
            auto vflS = net::getOriginalImageUrls("https://images.vfl.ru/ii/1606038511/09d8f0d6/32395405_s.jpg");
            assert(vflS.size() == 1 && vflS[0] == "http://images.vfl.ru/ii/1606038511/09d8f0d6/32395405.jpg");
            auto vflM = net::getOriginalImageUrls("http://images.vfl.photos/ii/1606038511/09d8f0d6/32395405_m.png");
            assert(vflM.size() == 1 && vflM[0] == "http://images.vfl.photos/ii/1606038511/09d8f0d6/32395405.png");
        }
        {
            const std::string wsrvUrl = "https://wsrv.nl/?url=https://img-eshop.cdn.nintendo.net/i/abc.jpg&output=jpg";
            auto wsrvOrigs = net::getOriginalImageUrls(wsrvUrl);
            assert(wsrvOrigs.size() == 1 &&
                   wsrvOrigs[0] == "http://wsrv.nl/?url=https://img-eshop.cdn.nintendo.net/i/abc.jpg&output=jpg");
            assert(net::imageProxyFallback(wsrvOrigs[0]) ==
                   "https://external-content.duckduckgo.com/iu/?u=https://img-eshop.cdn.nintendo.net/i/abc.jpg");
        }

        assert(net::isImageProxyUrl("http://wsrv.nl/?url=x"));
        assert(net::isImageProxyUrl("https://images.weserv.nl/?url=x"));
        assert(net::isImageProxyUrl("https://external-content.duckduckgo.com/iu/?u=x"));
        assert(!net::isImageProxyUrl("https://switch.cdn.fortheusers.org/packages/DBI/icon.png"));

        {
            const std::string ftu = "https://switch.cdn.fortheusers.org/packages/SaltyNX/icon.png";
            const std::string ddg = "https://external-content.duckduckgo.com/iu/?u=https%3A%2F%2Fswitch.cdn.fortheusers.org%2Fpackages%2FSaltyNX%2Ficon.png";
            const std::string wsrv = "http://wsrv.nl/?url=https%3A%2F%2Fswitch.cdn.fortheusers.org%2Fpackages%2FSaltyNX%2Ficon.png&output=png";
            const std::string sb = "https://switchbru.com/appstore/packages/SaltyNX/icon.png";

            assert(net::shouldSkipFallbackForHttpStatus(ftu, 404, ddg));
            assert(net::shouldSkipFallbackForHttpStatus(ftu, 404, wsrv));
            assert(net::shouldSkipFallbackForHttpStatus(ftu, 410, ddg));
            assert(!net::shouldSkipFallbackForHttpStatus(ftu, 404, sb));
            assert(!net::shouldSkipFallbackForHttpStatus(ftu, 0, ddg));
            assert(!net::shouldSkipFallbackForHttpStatus(ftu, 503, wsrv));

            assert(!net::shouldSkipFallbackForHttpStatus(wsrv, 404, ddg));
            assert(!net::shouldSkipFallbackForHttpStatus(
                "http://i129.fastpic.org/big/2026/1208/40/abc.jpg", 404,
                "http://i129.fastpic.org/big/2026/1208/40/abc.png"));
            assert(!net::shouldSkipFallbackForHttpStatus(
                "http://i129.fastpic.org/big/2026/1208/40/abc.jpg", 404,
                "http://i129.fastpic.org/thumb/2026/1208/40/abc.jpeg"));
        }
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
