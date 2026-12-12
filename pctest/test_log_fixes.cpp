#include "catalog/catalog_fallback.hpp"
#include "net/image_policy.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

static int g_fails = 0;

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
            ++g_fails;                                                          \
        }                                                                       \
    } while (0)

static void testCatalogFallbacks() {
    catalog::resetMirrorSessionState();
    catalog::setMirrorPreference(catalog::MirrorPreference::Auto);
    catalog::setPreferChinaMirrors(false);

    const std::string swStats =
        "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/switch_games_stats.json";
    auto swUrls = catalog::getFallbackUrls(swStats);
    CHECK(swUrls.size() == 5);
    CHECK(swUrls[0] == swStats);
    CHECK(swUrls[1] == "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/switch_games_stats.json");
    CHECK(swUrls[2] == "https://cdn.jsdelivr.net/gh/Langegen/switch-game-collection@main/switch_games_stats.json");
    CHECK(swUrls[3] == std::string(catalog::kGitLabCatalogBaseUrl) + "switch_games_stats.json");
    CHECK(swUrls[4] == std::string(catalog::kGitVerseCatalogBaseUrl) + "switch_games_stats.json");

    // China auto-preference and JsDelivr mode put fastly.jsdelivr.net first
    catalog::setPreferChinaMirrors(true);
    auto cnUrls = catalog::getFallbackUrls(swStats);
    CHECK(cnUrls.size() == 5);
    CHECK(cnUrls[0] == "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/switch_games_stats.json");
    CHECK(cnUrls[1] == "https://cdn.jsdelivr.net/gh/Langegen/switch-game-collection@main/switch_games_stats.json");
    CHECK(cnUrls[2] == swStats);

    // Session sticky winner promotes GitLab once it succeeds in Auto mode
    catalog::setPreferChinaMirrors(false);
    catalog::recordMirrorSuccess(std::string(catalog::kGitLabCatalogBaseUrl) + "top_100.json");
    auto stickyUrls = catalog::getFallbackUrls(swStats);
    CHECK(stickyUrls[0] == std::string(catalog::kGitLabCatalogBaseUrl) + "switch_games_stats.json");
    catalog::resetMirrorSessionState();

    // PC catalog (GitHub-only, no i3sey/catalog-data mirror) still gets jsDelivr mirrors
    const std::string pcUrl = "https://raw.githubusercontent.com/Langegen/pc-games/main/data/pc_games.json";
    auto pcUrls = catalog::getGithubMirrorFallbackUrls(pcUrl);
    CHECK(pcUrls.size() == 3);
    CHECK(pcUrls[0] == pcUrl);
    CHECK(pcUrls[1] == "https://fastly.jsdelivr.net/gh/Langegen/pc-games@main/data/pc_games.json");
    CHECK(pcUrls[2] == "https://cdn.jsdelivr.net/gh/Langegen/pc-games@main/data/pc_games.json");

    const std::string consoleStats =
        "https://raw.githubusercontent.com/Langegen/console-games/main/data/console_games_stats.json";
    auto csUrls = catalog::getRetroDataFallbackUrls(consoleStats);
    CHECK(csUrls.size() == 5);
    CHECK(csUrls[0] == consoleStats);
    CHECK(csUrls[1] == "https://fastly.jsdelivr.net/gh/Langegen/console-games@main/data/console_games_stats.json");
    CHECK(csUrls[3] == std::string(catalog::kGitLabCatalogBaseUrl) + "retro/data/console_games_stats.json");
    CHECK(csUrls[4] == std::string(catalog::kGitVerseCatalogBaseUrl) + "retro/data/console_games_stats.json");

    // refs/heads/<branch> form used by collections_manager / Switch catalog defaults
    const std::string top100 =
        "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/top_100.json";
    auto jsd = catalog::toJsDelivrUrls(top100);
    CHECK(jsd.size() == 2);
    CHECK(jsd[0] == "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/top_100.json");
    CHECK(jsd[1] == "https://cdn.jsdelivr.net/gh/Langegen/switch-game-collection@main/top_100.json");

    const std::string nonJsonUrl = "https://custom.invalid/retro/feed.xml";
    auto nonJsonUrls = catalog::getRetroDataFallbackUrls(nonJsonUrl);
    CHECK(nonJsonUrls.size() == 1);
    CHECK(nonJsonUrls[0] == nonJsonUrl);
    CHECK(catalog::getRetroDataFallbackUrls("").empty());
}

static void testCoverFallbacks() {
    const std::string glSwitch =
        "https://gitlab.com/i3sey/catalog-data/-/raw/main/covers/switch/0100000000010000.jpg";
    const std::string ghSwitch =
        "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/covers/0100000000010000.jpg";
    const std::string fjSwitch =
        "https://fastly.jsdelivr.net/gh/Langegen/switch-game-collection@main/covers/0100000000010000.jpg";
    CHECK(net::catalogCoverFallback(glSwitch) == ghSwitch);
    CHECK(net::catalogCoverFallback(ghSwitch) == glSwitch);

    auto swChain = net::catalogCoverFallbacks(glSwitch, true);
    CHECK(swChain.size() == 4);
    CHECK(swChain[0] == fjSwitch);

    const std::string glRetro =
        "https://gitlab.com/i3sey/catalog-data/-/raw/main/retro/covers/psp/game_1.jpg";
    const std::string ghRetro =
        "https://raw.githubusercontent.com/Langegen/console-games/main/covers/psp/game_1.jpg";
    CHECK(net::catalogCoverFallback(glRetro) == ghRetro);
    CHECK(net::catalogCoverFallback(ghRetro) == glRetro);

    auto retroChain = net::catalogCoverFallbacks(ghRetro, false);
    CHECK(retroChain.size() == 4);
    CHECK(retroChain[0] == ghRetro);
    CHECK(retroChain[1] == glRetro);

    CHECK(net::catalogCoverFallback("https://example.org/other.jpg").empty());
    CHECK(net::catalogCoverFallbacks("https://example.org/other.jpg").empty());
    CHECK(net::catalogCoverFallback("https://gitlab.com/i3sey/catalog-data/-/raw/main/covers/switch/").empty());
}

static void testRateLimitPolicy() {
    CHECK(net::parseRetryAfterSeconds("HTTP/1.1 429 Too Many Requests\r\nRetry-After: 45\r\n") == 45);
    CHECK(net::parseRetryAfterSeconds("X-Test: 1\nretry-after:   120\r\nX-End: 2\n") == 120);
    CHECK(net::parseRetryAfterSeconds("Retry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\n") == 0);
    CHECK(net::parseRetryAfterSeconds("Retry-After: 0\r\n") == 0);
    CHECK(net::parseRetryAfterSeconds("Retry-After: abc\r\n") == 0);
    CHECK(net::parseRetryAfterSeconds("") == 0);
    CHECK(net::parseRetryAfterSeconds("Retry-After: 999999\r\n") == 86400);

    CHECK(net::computeRateLimitCooldownSec(1, 0) == 15);
    CHECK(net::computeRateLimitCooldownSec(2, 0) == 30);
    CHECK(net::computeRateLimitCooldownSec(3, 0) == 60);
    CHECK(net::computeRateLimitCooldownSec(5, 0) == 60);
    CHECK(net::computeRateLimitCooldownSec(1, 2) == 15);
    CHECK(net::computeRateLimitCooldownSec(1, 45) == 45);
    CHECK(net::computeRateLimitCooldownSec(2, 500) == 120);
    CHECK(net::computeRateLimitCooldownSec(3, 20) == 60);
}

static void testNotFoundCache() {
    net::NotFoundUrlCache cache;
    CHECK(net::NotFoundUrlCache::kMaxEntries == 512);
    CHECK(cache.size() == 0);
    CHECK(!cache.contains(""));

    cache.insert("");
    CHECK(cache.size() == 0);

    for (size_t i = 0; i < net::NotFoundUrlCache::kMaxEntries; ++i) {
        cache.insert("https://example.invalid/item_" + std::to_string(i) + ".png");
    }
    CHECK(cache.size() == net::NotFoundUrlCache::kMaxEntries);
    // Re-inserting an existing entry should not evict or grow size.
    cache.insert("https://example.invalid/item_0.png");
    CHECK(cache.size() == net::NotFoundUrlCache::kMaxEntries);
    CHECK(cache.contains("https://example.invalid/item_0.png"));

    // Inserting a new entry evicts item_0 (FIFO).
    cache.insert("https://example.invalid/item_new.png");
    CHECK(cache.size() == net::NotFoundUrlCache::kMaxEntries);
    CHECK(!cache.contains("https://example.invalid/item_0.png"));
    CHECK(cache.contains("https://example.invalid/item_1.png"));
    CHECK(cache.contains("https://example.invalid/item_new.png"));
}

static void testSourcesJsonClean() {
    std::ifstream f("resources/sources.json");
    CHECK(f.is_open());
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string raw = ss.str();
    CHECK(raw.find("example.org") == std::string::npos);
    auto j = nlohmann::json::parse(raw);
    CHECK(j.contains("sources"));
    CHECK(j["sources"].is_array());
    CHECK(j["sources"].empty());
}

int main() {
    testCatalogFallbacks();
    testCoverFallbacks();
    testRateLimitPolicy();
    testNotFoundCache();
    testSourcesJsonClean();
    if (g_fails == 0) {
        std::printf("test_log_fixes: ALL PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "test_log_fixes: %d FAILED\n", g_fails);
    return 1;
}
