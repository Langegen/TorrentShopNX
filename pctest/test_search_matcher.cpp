#include "../source/catalog/search_matcher.hpp"
#include <borealis/extern/nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace catalog::search;

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond)                                                                          \
    do {                                                                                     \
        ++g_checks;                                                                          \
        if (!(cond)) {                                                                       \
            ++g_failed;                                                                      \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << "  " #cond << "\n";       \
        }                                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                                       \
    do {                                                                                     \
        ++g_checks;                                                                          \
        const auto va = (a);                                                                 \
        const auto vb = (b);                                                                 \
        if (!(va == vb)) {                                                                   \
            ++g_failed;                                                                      \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << "  " #a " == " #b << "\n"; \
        }                                                                                    \
    } while (0)

static std::string cleanTitleForTest(const std::string& title) {
    size_t pos = title.find('[');
    if (pos == std::string::npos || pos == 0) return title;
    std::string cleaned = title.substr(0, pos);
    while (!cleaned.empty() && std::isspace(static_cast<unsigned char>(cleaned.back()))) {
        cleaned.pop_back();
    }
    return cleaned.empty() ? title : cleaned;
}

struct Hit {
    std::string title;
    SearchMatchTier tier;
    int score;
};

static void runCatalogSearch(const std::vector<std::string>& titles,
                             const std::string& query,
                             std::vector<Hit>& outExact,
                             std::vector<Hit>& outSimilar) {
    outExact.clear();
    outSimilar.clear();
    const auto& pq = preparedSearchQuery(query);
    for (const auto& t : titles) {
        const std::string cleaned = cleanTitleForTest(t);
        auto res = evaluateTextMatch(cleaned, pq);
        if (res.tier == SearchMatchTier::Exact) {
            outExact.push_back({cleaned, res.tier, res.score});
        } else if (res.tier == SearchMatchTier::Similar) {
            outSimilar.push_back({cleaned, res.tier, res.score});
        }
    }
    std::stable_sort(outExact.begin(), outExact.end(), [](const Hit& a, const Hit& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.title < b.title;
    });
    finalizeSimilarMatches(
        outSimilar,
        [](const Hit& h) { return h.score; },
        [](const Hit& h) -> const std::string& { return h.title; });
}

static bool containsTitle(const std::vector<Hit>& hits, const std::string& substr) {
    for (const auto& h : hits) {
        if (h.title.find(substr) != std::string::npos) return true;
    }
    return false;
}

static void testNormalization() {
    NormalizedText n;
    normalizeForSearch("Pokémon: Let's Go, Pikachu! — Чёрная книга", n);
    CHECK(n.spaced == U"pokemon lets go pikachu черная книга");
    CHECK(n.joined == U"pokemonletsgopikachuчернаякнига");
    CHECK_EQ(n.tokens.size(), size_t(6));

    normalizeForSearch("Ōkami HD / Straße [NSZ]", n);
    CHECK(n.spaced == U"okami hd strasse nsz");

    normalizeForSearch("Final Fantasy VII", n);
    CHECK_EQ(n.tokens.size(), size_t(3));
    CHECK_EQ(n.tokens[2].numericAlias, uint8_t(7));
}

static void testExactAndSimilarCases() {
    const std::vector<std::string> catalog = {
        "Deadly Premonition Origins / Deadly Premonition 2: A Blessing In Disguise [NSZ][RUS (Mod.)/ENG]",
        "Deadly Days [NSZ][RUS/Multi10]",
        "Pecaminosa a Deadly Hand [NSZ][ENG]",
        "Hollow Knight [NSZ][RUS/Multi10]",
        "Hollow Knight Silksong [NSZ][RUS/Multi10]",
        "Apple Knight [NSP][ENG]",
        "Fallen Knight [NSP][ENG]",
        "Super Mario Bros. Wonder [NSZ][RUS/Multi11]",
        "Mario Kart 8 Deluxe [NSP][RUS/Multi]",
        "Wonder Boy Returns Remix [NSP][ENG]",
        "The Legend of Zelda: Breath of the Wild [NSP][RUS/Multi]",
        "The Legend of Zelda: Link's Awakening [NSP][RUS/Multi]",
        "One Last Breath [NSZ][ENG]",
        "Final Fantasy VII (7) [NSP][ENG]",
        "Final Fantasy VIII (8) Remastered [NSP][ENG]",
        "Final Fantasy IX (9) [NSP][ENG]",
        "Final Fantasy X (10) HD Remaster [NSP][ENG]",
        "The Witcher 3: Wild Hunt - Complete Edition / Ведьмак 3: Дикая Охота [NSP][RUS]",
        "Blair Witch (Ведьма из Блэр) [NSZ][RUS]",
        "Black Book (Чёрная книга) [NSZ][RUS/Multi3]",
        "Ys IX (9) Monstrum Nox [NSP][ENG]",
        "Ys Origin [NSP][ENG]",
        "Crystal Ortha [NSP][ENG]",
        "Super Mario Odyssey [NSP][RUS/Multi]",
        "Potion Craft [NSZ][RUS/Multi]",
        "Minecraft [NSZ][RUS/Multi]",
        "Spider-Man: Shattered Dimensions [NSP][ENG]",
        "Pokémon: Let's Go, Eevee! [NSP][ENG]",
        "Metroid Dread [NSZ][RUS/Multi]",
        "TES 5 The Elder Scrolls V: Skyrim Anniversary Edition [NSZ][RUS]",
        "Bayonetta 3 [NSZ][RUS]",
    };

    std::vector<Hit> exact, similar;

    // 1. User's motivating example: "dedly premonition"
    runCatalogSearch(catalog, "dedly premonition", exact, similar);
    CHECK(exact.empty());
    CHECK(!similar.empty());
    CHECK(similar[0].title.find("Deadly Premonition") != std::string::npos);

    // 2. Exact title still lands in Exact tier
    runCatalogSearch(catalog, "deadly premonition", exact, similar);
    CHECK_EQ(exact.size(), size_t(1));
    CHECK(exact[0].title.find("Deadly Premonition") != std::string::npos);

    // 3. Transposition + deletion: "daedly premoniton"
    runCatalogSearch(catalog, "daedly premoniton", exact, similar);
    CHECK(exact.empty());
    CHECK(!similar.empty());
    CHECK(similar[0].title.find("Deadly Premonition") != std::string::npos);

    // 4. Extra/non-matching sequel number: "deadly premonition 3"
    runCatalogSearch(catalog, "deadly premonition 3", exact, similar);
    CHECK(exact.empty());
    CHECK(!similar.empty());
    CHECK(similar[0].title.find("Deadly Premonition") != std::string::npos);

    // 5. Typo + adaptive pruning: "holow knight" must NOT include "Apple Knight"
    runCatalogSearch(catalog, "holow knight", exact, similar);
    CHECK(exact.empty());
    CHECK_EQ(similar.size(), size_t(2));
    CHECK(containsTitle(similar, "Hollow Knight"));
    CHECK(!containsTitle(similar, "Apple Knight"));

    // 6. Missing space + typo: "hollowknght"
    runCatalogSearch(catalog, "hollowknght", exact, similar);
    CHECK(exact.empty());
    CHECK_EQ(similar.size(), size_t(2));
    CHECK(containsTitle(similar, "Hollow Knight"));

    // 7. Non-adjacent words: "mario wonder"
    runCatalogSearch(catalog, "mario wonder", exact, similar);
    CHECK_EQ(exact.size(), size_t(1));
    CHECK(exact[0].title.find("Super Mario Bros. Wonder") != std::string::npos);
    CHECK(containsTitle(similar, "Mario Kart"));

    // 8. Franchise boost in partial matches: "zelda breath"
    runCatalogSearch(catalog, "zelda breath", exact, similar);
    CHECK_EQ(exact.size(), size_t(1));
    CHECK(exact[0].title.find("Breath of the Wild") != std::string::npos);
    CHECK(!similar.empty());
    CHECK(similar[0].title.find("Zelda") != std::string::npos);

    // 9. Roman <-> Arabic numerals: "final fantasy 7"
    runCatalogSearch(catalog, "final fantasy 7", exact, similar);
    CHECK_EQ(exact.size(), size_t(1));
    CHECK(exact[0].title.find("Final Fantasy VII") != std::string::npos);
    CHECK(containsTitle(similar, "Final Fantasy VIII"));
    CHECK(containsTitle(similar, "Final Fantasy IX"));

    // 10. Cyrillic ё/е + typo
    runCatalogSearch(catalog, "черная книга", exact, similar);
    CHECK_EQ(exact.size(), size_t(1));
    CHECK(exact[0].title.find("Чёрная книга") != std::string::npos);

    runCatalogSearch(catalog, "ведьмк", exact, similar);
    CHECK(exact.empty());
    CHECK(!similar.empty());
    CHECK(similar[0].title.find("Ведьмак 3") != std::string::npos);

    // 11. Short query "ys" should match Ys series ONLY, not "Crystal" or "Odyssey"
    runCatalogSearch(catalog, "ys", exact, similar);
    CHECK_EQ(exact.size(), size_t(2));
    CHECK(!containsTitle(exact, "Crystal"));
    CHECK(!containsTitle(exact, "Odyssey"));
    CHECK(similar.empty());

    // 12. Diacritics + apostrophe + hyphenless joined exact match
    runCatalogSearch(catalog, "pokemon lets go", exact, similar);
    CHECK_EQ(exact.size(), size_t(1));
    runCatalogSearch(catalog, "spiderman", exact, similar);
    CHECK_EQ(exact.size(), size_t(1));

    // 13. Other common typos
    runCatalogSearch(catalog, "metriod", exact, similar);
    CHECK(containsTitle(similar, "Metroid Dread"));
    runCatalogSearch(catalog, "skirim", exact, similar);
    CHECK(containsTitle(similar, "Skyrim"));
    runCatalogSearch(catalog, "bayoneta", exact, similar);
    CHECK(containsTitle(similar, "Bayonetta 3"));

    // 14. Word boundary outranks substring inside word
    runCatalogSearch(catalog, "craft", exact, similar);
    CHECK_EQ(exact.size(), size_t(2));
    CHECK(exact[0].title.find("Potion Craft") != std::string::npos);
    CHECK(exact[1].title.find("Minecraft") != std::string::npos);

    // 15. Cap at 24 similar items
    std::vector<Hit> capped;
    for (int i = 0; i < 40; ++i) {
        capped.push_back({"Game " + std::to_string(i), SearchMatchTier::Similar, 400 - i});
    }
    finalizeSimilarMatches(
        capped,
        [](const Hit& h) { return h.score; },
        [](const Hit& h) -> const std::string& { return h.title; });
    CHECK_EQ(capped.size(), kMaxSimilarResults);
}

static void testRealCatalogSmoke() {
    std::ifstream f("data/switch_games_ru.json", std::ios::binary);
    if (!f) return; // Optional in environments without local catalog data

    nlohmann::json j = nlohmann::json::parse(f, nullptr, false);
    if (j.is_discarded()) return;
    const auto& arr = j.is_array() ? j : (j.contains("games") ? j["games"] : nlohmann::json::array());
    if (arr.empty()) return;

    std::vector<std::string> titles;
    titles.reserve(arr.size());
    for (const auto& item : arr) {
        if (item.is_object() && item.contains("title") && item["title"].is_string()) {
            titles.push_back(item["title"].get<std::string>());
        }
    }

    std::vector<Hit> exact, similar;
    auto t0 = std::chrono::steady_clock::now();
    runCatalogSearch(titles, "dedly premonition", exact, similar);
    auto t1 = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

    CHECK(exact.empty());
    CHECK(!similar.empty());
    CHECK(similar[0].title.find("Deadly Premonition") != std::string::npos);
    CHECK(ms < 100);
    std::cout << "[test_search_matcher] Real catalog (" << titles.size()
              << " titles) 'dedly premonition' took " << ms << " ms -> "
              << similar[0].title << "\n";
}

int main() {
    testNormalization();
    testExactAndSimilarCases();
    testRealCatalogSmoke();
    std::cout << "test_search_matcher: " << g_checks << " checks, " << g_failed << " failed\n";
    return g_failed ? 1 : 0;
}
