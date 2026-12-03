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
    const std::string swStats =
        "https://raw.githubusercontent.com/Langegen/switch-game-collection/main/switch_games_stats.json";
    auto swUrls = catalog::getFallbackUrls(swStats);
    CHECK(swUrls.size() == 3);
    CHECK(swUrls[0] == swStats);
    CHECK(swUrls[1] == std::string(catalog::kGitLabCatalogBaseUrl) + "switch_games_stats.json");
    CHECK(swUrls[2] == std::string(catalog::kGitVerseCatalogBaseUrl) + "switch_games_stats.json");
    CHECK(swUrls[1].rfind("https://gitlab.com/i3sey/catalog-data/", 0) == 0);
    CHECK(swUrls[2].rfind("https://gitverse.ru/", 0) == 0);

    const std::string consoleStats =
        "https://raw.githubusercontent.com/Langegen/console-games/main/data/console_games_stats.json";
    auto csUrls = catalog::getRetroDataFallbackUrls(consoleStats);
    CHECK(csUrls.size() == 3);
    CHECK(csUrls[0] == consoleStats);
    CHECK(csUrls[1] == std::string(catalog::kGitLabCatalogBaseUrl) + "retro/data/console_games_stats.json");
    CHECK(csUrls[2] == std::string(catalog::kGitVerseCatalogBaseUrl) + "retro/data/console_games_stats.json");

    const std::string pspCatalog =
        "https://raw.githubusercontent.com/Langegen/console-games/main/data/psp_games.json";
    auto pspUrls = catalog::getRetroDataFallbackUrls(pspCatalog);
    CHECK(pspUrls.size() == 3);
    CHECK(pspUrls[0] == pspCatalog);
    CHECK(pspUrls[1] == std::string(catalog::kGitLabCatalogBaseUrl) + "retro/data/psp_games.json");
    CHECK(pspUrls[2] == std::string(catalog::kGitVerseCatalogBaseUrl) + "retro/data/psp_games.json");

    const std::string emulators =
        "https://raw.githubusercontent.com/Langegen/console-games/main/data/emulators.json";
    auto emuUrls = catalog::getRetroDataFallbackUrls(emulators);
    CHECK(emuUrls.size() == 3);
    CHECK(emuUrls[0] == emulators);
    CHECK(emuUrls[1] == std::string(catalog::kGitLabCatalogBaseUrl) + "retro/data/emulators.json");
    CHECK(emuUrls[2] == std::string(catalog::kGitVerseCatalogBaseUrl) + "retro/data/emulators.json");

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
    CHECK(net::catalogCoverFallback(glSwitch) == ghSwitch);
    CHECK(net::catalogCoverFallback(ghSwitch) == glSwitch);

    const std::string glRetro =
        "https://gitlab.com/i3sey/catalog-data/-/raw/main/retro/covers/psp/game_1.jpg";
    const std::string ghRetro =
        "https://raw.githubusercontent.com/Langegen/console-games/main/covers/psp/game_1.jpg";
    CHECK(net::catalogCoverFallback(glRetro) == ghRetro);
    CHECK(net::catalogCoverFallback(ghRetro) == glRetro);

    CHECK(net::catalogCoverFallback("https://example.org/other.jpg").empty());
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
