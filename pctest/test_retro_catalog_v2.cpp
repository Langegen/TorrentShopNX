#include "GameData.hpp"
#include "catalog/filter_manager.hpp"
#include "catalog/genre_taxonomy.hpp"
#include "catalog/retro_catalog_manager.h"
#include "catalog/retro_catalog_normalizer.hpp"
#include "catalog/retro_layout.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

std::vector<Game> g_games;

namespace fs = std::filesystem;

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

static Game makeRetroGame(const std::string& title,
                          const std::string& topicId,
                          const std::string& genre = "Action",
                          const std::string& lang = "English",
                          const std::string& contentType = "game",
                          bool isRomset = false) {
    Game g;
    g.title = title;
    g.topic_id = topicId;
    g.magnet = "magnet:?xt=urn:btih:0123456789ABCDEF0123456789ABCDEF01234567&dn=" + topicId;
    g.url = "https://rutracker.org/forum/viewtopic.php?t=" + topicId;
    g.genre = genre;
    g.interface_lang = lang;
    g.content_type = contentType;
    g.is_romset = isRomset;
    g.size = "500 MB";
    g.year = "1998";
    return g;
}

static bool writeSyntheticV8Cache(const std::string& path, const Game& g) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    auto writeRaw = [f](const void* p, size_t n) { std::fwrite(p, 1, n, f); };
    auto writeStr = [&writeRaw](const std::string& s) {
        uint16_t len = static_cast<uint16_t>(std::min<size_t>(s.size(), 65535));
        writeRaw(&len, sizeof(len));
        if (len > 0) writeRaw(s.data(), len);
    };

    const char magic[8] = {'T', 'S', 'N', 'X', 'B', 'I', 'N', '2'};
    writeRaw(magic, 8);
    uint32_t version = 8;
    writeRaw(&version, sizeof(version));
    uint32_t count = 1;
    writeRaw(&count, sizeof(count));

    writeStr(g.title);
    writeStr(g.title_id);
    writeStr(g.size);
    writeStr(g.magnet);
    writeStr(g.topic_id);
    writeStr(g.url);
    writeStr(g.year);
    writeStr(g.genre);
    writeStr(g.developer);
    writeStr(g.publisher);
    writeStr(g.image_format);
    writeStr(g.interface_lang);
    writeStr(g.voice_lang);
    writeStr(g.cover);
    uint16_t scCount = 0;
    writeRaw(&scCount, sizeof(scCount));
    writeStr(g.description);
    writeStr(g.multiplayer);
    uint8_t isRom = g.is_romset ? 1 : 0;
    writeRaw(&isRom, sizeof(isRom));
    writeStr(g.content_type);
    writeStr(g.sort_key);
    writeRaw(&g.update_version, sizeof(g.update_version));
    writeStr(g.version);
    uint16_t tCount = 0;
    writeRaw(&tCount, sizeof(tCount));
    writeStr(g.languages);
    std::fclose(f);
    return true;
}

static void testNoiseAndCompilations() {
    using namespace catalog::retro;

    CHECK(isRetroNoiseRelease(makeRetroGame("KingStation 1.0", "1")));
    CHECK(isRetroNoiseRelease(makeRetroGame("ePSXe 2.0.5 [RUS]", "2")));
    CHECK(isRetroNoiseRelease(makeRetroGame("dolphin-master-5.0", "3")));
    CHECK(isRetroNoiseRelease(makeRetroGame("Citra Nightly", "4")));
    CHECK(isRetroNoiseRelease(makeRetroGame("PS2 BIOS Pack (All Regions)", "5")));
    CHECK(isRetroNoiseRelease(makeRetroGame("Wood R4 Kernel v1.62", "6")));

    CHECK(!isRetroNoiseRelease(makeRetroGame("Metal Gear Solid (USA)", "10")));
    CHECK(!isRetroNoiseRelease(makeRetroGame("Super Mario Bros. (World)", "11")));

    CHECK(isRetroCompilation(makeRetroGame("Сборник русифицированных игр Dendy [EmuELEC]", "20")));
    CHECK(isRetroCompilation(makeRetroGame("No-Intro NES Fullset (2024)", "21")));
    CHECK(isRetroCompilation(makeRetroGame("Антология игры Tetris", "22", "Puzzle", "Russian", "romset", true)));
    CHECK(isRetroCompilation(makeRetroGame("Super 100 in 1 Arcade Pack", "23")));

    CHECK(!isRetroCompilation(makeRetroGame("Metal Gear Solid (USA)", "24")));
    CHECK(!isRetroCompilation(makeRetroGame("Castlevania [RUS]", "25")));
}

static void testCanonicalGroupingAndNormalization() {
    using namespace catalog::retro;

    const std::string k1 = canonicalRetroGroupKey("Metal Gear Solid (USA)");
    const std::string k2 = canonicalRetroGroupKey("Metal Gear Solid [RUS] [Vector]");
    const std::string k3 = canonicalRetroGroupKey("1627 - Metal Gear Solid (EUR) (Disc 1 of 2)");
    CHECK(!k1.empty());
    CHECK_EQ(k1, k2);
    CHECK_EQ(k1, k3);

    CHECK(canonicalRetroGroupKey("Metal Gear Solid [Pilot Disc]") != k1);
    CHECK(canonicalRetroGroupKey("Metal Gear Solid [VR Mission]") != k1);
    CHECK(canonicalRetroGroupKey("Metal Gear Solid [Demo]") != k1);
    CHECK(canonicalRetroGroupKey("Resident Evil 2 (USA)") != canonicalRetroGroupKey("Resident Evil 3 (USA)"));

    std::vector<Game> games;
    games.push_back(makeRetroGame("ePSXe 2.0.5", "100"));
    games.push_back(makeRetroGame("PS2 BIOS Archive", "101"));
    games.push_back(makeRetroGame("Сборник лучших игр PS1 (No-Intro)", "102", "All", "Русский"));
    games.push_back(makeRetroGame("Metal Gear Solid (USA) (Disc 1)", "201", "Action -> Stealth", "English"));
    games.push_back(makeRetroGame("Metal Gear Solid [RUS] [Vector]", "202", "Action", "Русский"));
    games.push_back(makeRetroGame("Metal Gear Solid [Undub Hack]", "203", "Action", "English", "hack"));

    normalizeLegacyRetroGames("ps1", games);

    // 2 noise dropped, 1 compilation, 3 MGS merged into 1 -> total 2 entries
    CHECK_EQ(games.size(), static_cast<size_t>(2));

    const Game* mgs = nullptr;
    const Game* comp = nullptr;
    for (const auto& g : games) {
        if (g.is_romset) comp = &g;
        else mgs = &g;
    }
    CHECK(comp != nullptr);
    CHECK(mgs != nullptr);
    if (mgs) {
        CHECK_EQ(mgs->variants.size(), static_cast<size_t>(3));
        CHECK(!mgs->alt_titles.empty());
        CHECK(hasRussianVariant(*mgs));
        CHECK(hasHackVariant(*mgs));

        const size_t ruIdx = pickDefaultVariantIndex(*mgs, "ru");
        CHECK(ruIdx < mgs->variants.size());
        CHECK(mgs->variants[ruIdx].isTranslation());

        const size_t enIdx = pickDefaultVariantIndex(*mgs, "en-US");
        CHECK(enIdx < mgs->variants.size());
        CHECK(mgs->variants[enIdx].isOriginal());
    }
}

static void testSchemaV2SaxAndBinaryCache() {
    const std::string v2Json = R"JSON({
        "schema_version": 2,
        "console": "nes",
        "sources": {
            "romsets": [
                {
                    "id": "rs_nes_ru",
                    "topic_id": "6663717",
                    "magnet": "magnet:?xt=urn:btih:FE3AF8E18C9A488E6B899F7703E9E74A303644F7",
                    "url": "https://rutracker.org/forum/viewtopic.php?t=6663717"
                }
            ]
        },
        "games": [
            {
                "title": "Contra",
                "alt_titles": "Probotector | Контра",
                "size": "128 KB",
                "topic_id": "6663717",
                "magnet": "magnet:?xt=urn:btih:FE3AF8E18C9A488E6B899F7703E9E74A303644F7",
                "url": "https://rutracker.org/forum/viewtopic.php?t=6663717",
                "year": "1988",
                "genre": "Action -> Shooter",
                "interface_lang": "Русский, English",
                "rating": 95,
                "is_romset": false,
                "content_type": "game",
                "variants": [
                    {
                        "id": "v_ru",
                        "kind": "translation",
                        "label": "Русский (Chief-Net)",
                        "region": "RUS",
                        "lang": "Русский",
                        "author": "Chief-Net",
                        "format": "NES",
                        "size": "128 KB",
                        "source_id": "rs_nes_ru",
                        "file_path": "NES/Contra [T+Rus_Chief-Net].nes"
                    },
                    {
                        "id": "v_usa",
                        "kind": "original",
                        "label": "USA",
                        "region": "USA",
                        "lang": "English",
                        "format": "NES",
                        "size": "128 KB",
                        "source_id": "rs_nes_ru",
                        "file_path": "NES/Contra (USA).nes"
                    }
                ]
            }
        ]
    })JSON";

    std::vector<Game> parsed = parseGamesFromJsonString(v2Json);
    CHECK_EQ(parsed.size(), static_cast<size_t>(1));
    if (!parsed.empty()) {
        const Game& g = parsed[0];
        CHECK_EQ(g.title, std::string("Contra"));
        CHECK_EQ(g.alt_titles, std::string("Probotector | Контра"));
        CHECK_EQ(g.rating, static_cast<uint8_t>(95));
        CHECK_EQ(g.variants.size(), static_cast<size_t>(2));
        if (g.variants.size() == 2) {
            CHECK_EQ(g.variants[0].topic_id, std::string("6663717"));
            CHECK(!g.variants[0].magnet.empty());
            CHECK_EQ(g.variants[0].file_path, std::string("NES/Contra [T+Rus_Chief-Net].nes"));
            CHECK_EQ(g.variants[1].region, std::string("USA"));
        }
    }

    // Binary cache v9 round-trip
    const fs::path tmpDir = fs::temp_directory_path() / "tsnx_retro_v2_test";
    std::error_code ec;
    fs::create_directories(tmpDir, ec);
    const std::string binV9 = (tmpDir / "test_v9.bin").string();
    CHECK(saveGamesToBinaryFile(binV9, parsed));

    std::vector<Game> reloaded;
    bool needsUpgrade = true;
    CHECK(loadGamesFromBinaryFile(binV9, reloaded, &needsUpgrade));
    CHECK(!needsUpgrade);
    CHECK_EQ(reloaded.size(), static_cast<size_t>(1));
    if (!reloaded.empty()) {
        CHECK_EQ(reloaded[0].rating, static_cast<uint8_t>(95));
        CHECK_EQ(reloaded[0].alt_titles, std::string("Probotector | Контра"));
        CHECK_EQ(reloaded[0].variants.size(), static_cast<size_t>(2));
        if (reloaded[0].variants.size() == 2) {
            CHECK_EQ(reloaded[0].variants[0].author, std::string("Chief-Net"));
            CHECK_EQ(reloaded[0].variants[0].file_path, std::string("NES/Contra [T+Rus_Chief-Net].nes"));
        }
    }

    // Synthetic v8 backward compatibility check
    const std::string binV8 = (tmpDir / "test_v8.bin").string();
    Game v8Game = makeRetroGame("Super Mario Bros.", "55555");
    v8Game.languages = "English";
    v8Game.sort_key = computeSortKey(v8Game.title);
    CHECK(writeSyntheticV8Cache(binV8, v8Game));

    std::vector<Game> reloadedV8;
    bool v8NeedsUpgrade = false;
    CHECK(loadGamesFromBinaryFile(binV8, reloadedV8, &v8NeedsUpgrade));
    CHECK(v8NeedsUpgrade);
    CHECK_EQ(reloadedV8.size(), static_cast<size_t>(1));
    if (!reloadedV8.empty()) {
        CHECK_EQ(reloadedV8[0].title, std::string("Super Mario Bros."));
        CHECK_EQ(reloadedV8[0].languages, std::string("English"));
    }

    fs::remove_all(tmpDir, ec);
}

static void testRomsetFileResolution() {
    using namespace catalog::retro;

    std::vector<TorrentFileRef> files = {
        {0, "NES/Super Mario Bros. (World).nes", 40976},
        {1, "NES/Contra (USA).nes", 131088},
        {2, "PS1/MGS/MGS (Disc 1).cue", 120},
        {3, "PS1/MGS/MGS (Disc 1).bin", 450000000},
        {4, "Dendy Translation into Russian/Addams Family, The - Pugsley's Scavenger Hunt (U) [T-Rus uBAH009 (15.08.2013)].7z", 115422},
        {5, "DirA/DuplicateName.nes", 4096},
        {6, "DirB/DuplicateName.nes", 4096},
    };

    auto exact = resolveVariantTorrentFiles(files, "NES/Contra (USA).nes");
    CHECK_EQ(exact.size(), static_cast<size_t>(1));
    if (exact.size() == 1) CHECK_EQ(exact[0], 1);

    auto suffix = resolveVariantTorrentFiles(files, "Contra (USA).nes");
    CHECK_EQ(suffix.size(), static_cast<size_t>(1));
    if (suffix.size() == 1) CHECK_EQ(suffix[0], 1);

    auto folder = resolveVariantTorrentFiles(files, "PS1/MGS/");
    CHECK_EQ(folder.size(), static_cast<size_t>(2));
    if (folder.size() == 2) {
        CHECK_EQ(folder[0], 2);
        CHECK_EQ(folder[1], 3);
    }

    auto folderExtraRoot = resolveVariantTorrentFiles(files, "RootWrap/PS1/MGS/");
    CHECK_EQ(folderExtraRoot.size(), static_cast<size_t>(2));

    auto pipe = resolveVariantTorrentFiles(files, "NES/Contra (USA).nes|NES/Super Mario Bros. (World).nes");
    CHECK_EQ(pipe.size(), static_cast<size_t>(2));

    // Real-world case: viewtorrent.php includes torrent info.name root folder while libtorrent stores info.files without root.
    auto viewtorrentPath = resolveVariantTorrentFiles(
        files,
        "Dendy (NES)[Ver. 24.08.2023][RUS][ENG][UNL]/Dendy Translation into Russian/Addams Family, The - Pugsley's Scavenger Hunt (U) [T-Rus uBAH009 (15.08.2013)].7z");
    CHECK_EQ(viewtorrentPath.size(), static_cast<size_t>(1));
    if (viewtorrentPath.size() == 1) CHECK_EQ(viewtorrentPath[0], 4);

    // Multi-level wrapper directory in file_path
    auto multiWrap = resolveVariantTorrentFiles(
        files,
        "ExtraOuter/Dendy (NES)[Ver. 24.08.2023][RUS][ENG][UNL]/Dendy Translation into Russian/Addams Family, The - Pugsley's Scavenger Hunt (U) [T-Rus uBAH009 (15.08.2013)].7z");
    CHECK_EQ(multiWrap.size(), static_cast<size_t>(1));
    if (multiWrap.size() == 1) CHECK_EQ(multiWrap[0], 4);

    // Unique basename fallback succeeds cleanly even if intermediate folders changed
    auto uniqBase = resolveVariantTorrentFiles(files, "OldSubfolder/Contra (USA).nes");
    CHECK_EQ(uniqBase.size(), static_cast<size_t>(1));
    if (uniqBase.size() == 1) CHECK_EQ(uniqBase[0], 1);

    // Ambiguous basename does not guess blindly
    auto ambigBase = resolveVariantTorrentFiles(files, "OtherDir/DuplicateName.nes");
    CHECK(ambigBase.empty());

    auto missing = resolveVariantTorrentFiles(files, "NES/NonExistentGame.nes");
    CHECK(missing.empty());
}

static void testGenresAndFilters() {
    auto badges1 = catalog::getDisplayGenreBadgeItems("Action -> Shooter");
    CHECK_EQ(badges1.size(), static_cast<size_t>(2));

    auto badges2 = catalog::getDisplayGenreBadgeItems("RPG \xC2\xBB Tactical RPG");
    CHECK_EQ(badges2.size(), static_cast<size_t>(2));

    auto badges3 = catalog::getDisplayGenreBadgeItems("Survivor Horror, Beat-'em-up, All, Other, ISO");
    CHECK_EQ(badges3.size(), static_cast<size_t>(2));

    Game g = makeRetroGame("Castlevania: Symphony of the Night", "300", "Action-RPG", "");
    g.alt_titles = "Akumajo Dracula X";
    RetroVariant v1;
    v1.id = "v1";
    v1.kind = "translation";
    v1.label = "Русский (Shedevr)";
    v1.lang = "Русский";
    v1.author = "Shedevr";
    RetroVariant v2;
    v2.id = "v2";
    v2.kind = "hack";
    v2.label = "Hard Mode Mod";
    v2.lang = "English";
    v2.author = "Romhacker";
    g.variants.push_back(v1);
    g.variants.push_back(v2);

    const auto mask = catalog::gameLanguageMask(g);
    CHECK((mask & util::LangRus) != 0);
    CHECK((mask & util::LangEng) != 0);

    catalog::FilterSortState st;
    st.excludeRomsets = true;
    st.onlyHacks = true;
    st.onlyInstalled = true;
    CHECK(catalog::matchesNonSearchFilters(g, st, false, true));
    CHECK(!catalog::matchesNonSearchFilters(g, st, false, false));

    Game romset = makeRetroGame("SNES Complete", "301", "All", "English", "romset", true);
    CHECK(!catalog::matchesNonSearchFilters(romset, st, false, true));

    CHECK(catalog::evaluateGameSearch(g, "Akumajo").tier != catalog::search::SearchMatchTier::None);
    CHECK(catalog::evaluateGameSearch(g, "Shedevr").tier != catalog::search::SearchMatchTier::None);
}

static void testIsJsonFileV2() {
    using catalog::RetroCatalogManager;
    const fs::path tmpDir = fs::temp_directory_path() / "tsnx_v2_header_probe";
    std::error_code ec;
    fs::create_directories(tmpDir, ec);

    auto writeBytes = [](const fs::path& p, const std::string& data) {
        std::ofstream out(p, std::ios::binary);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    };

    const fs::path v1Path = tmpDir / "v1.json";
    writeBytes(v1Path, "[{\"title\":\"Game\",\"topic_id\":\"1\"}]");
    CHECK(!RetroCatalogManager::isJsonFileV2(v1Path.string()));

    const fs::path v2Path = tmpDir / "v2.json";
    writeBytes(v2Path, "{\"schema_version\":2,\"console\":\"ps1\",\"games\":[]}");
    CHECK(RetroCatalogManager::isJsonFileV2(v2Path.string()));

    const fs::path v2BomPath = tmpDir / "v2_bom.json";
    writeBytes(v2BomPath, "\xEF\xBB\xBF   \n{\n  \"schema_version\": 2,\n  \"console\": \"nes\"\n}");
    CHECK(RetroCatalogManager::isJsonFileV2(v2BomPath.string()));

    const fs::path v20Path = tmpDir / "v20.json";
    writeBytes(v20Path, "{\"schema_version\":20,\"games\":[]}");
    CHECK(!RetroCatalogManager::isJsonFileV2(v20Path.string()));

    CHECK(!RetroCatalogManager::isJsonFileV2((tmpDir / "does_not_exist.json").string()));

    fs::remove_all(tmpDir, ec);
}

int main(int argc, char** argv) {
    testNoiseAndCompilations();
    testCanonicalGroupingAndNormalization();
    testSchemaV2SaxAndBinaryCache();
    testRomsetFileResolution();
    testGenresAndFilters();
    testIsJsonFileV2();

    for (int i = 1; i < argc; ++i) {
        const std::string path = argv[i];
        std::vector<Game> fileGames = parseGamesFromFileStream(path);
        CHECK(!fileGames.empty());
        for (const auto& g : fileGames) {
            for (const auto& v : g.variants) {
                if (!v.file_path.empty()) {
                    CHECK(!v.magnet.empty());
                }
            }
        }
        std::cout << "Parsed " << path << ": " << fileGames.size() << " entries OK\n";
    }

    std::cout << "test_retro_catalog_v2: " << (g_checks - g_failed) << "/" << g_checks << " checks passed.\n";
    return g_failed == 0 ? 0 : 1;
}
