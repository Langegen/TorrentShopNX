#include <cstring>
#include <cctype>
#include <cstdint>
#include "../utils/atomic_file.h"
#include "retro_emulator_manager.h"
#include "catalog_fallback.hpp"
#include "../utils/app_paths.h"
#include "../utils/file_ops.h"
#include "../utils/log.h"
#include "../net/http_client.h"
#include "../config/config.h"
#include <borealis/extern/nlohmann/json.hpp>
#include <sys/stat.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>

namespace catalog {

namespace {

// "0.8.0" < "0.8.1", "3.0.2" < "3.0.10"; non-numeric parts compare as text.
bool versionLess(const std::string& a, const std::string& b) {
    std::istringstream sa(a), sb(b);
    std::string pa, pb;
    while (true) {
        bool ha = static_cast<bool>(std::getline(sa, pa, '.'));
        bool hb = static_cast<bool>(std::getline(sb, pb, '.'));
        if (!ha && !hb) return false;
        if (!ha) return true;
        if (!hb) return false;
        bool na = !pa.empty() && std::all_of(pa.begin(), pa.end(), ::isdigit);
        bool nb = !pb.empty() && std::all_of(pb.begin(), pb.end(), ::isdigit);
        if (na && nb) {
            long va = std::stol(pa), vb = std::stol(pb);
            if (va != vb) return va < vb;
        } else if (pa != pb) {
            return pa < pb;
        }
    }
}

} // namespace

RetroEmulatorManager& RetroEmulatorManager::instance() {
    static RetroEmulatorManager inst;
    return inst;
}

namespace {

// Paths a package (built-in or from the downloaded manifest) may write to or
// delete: only inside the emulator folders we manage, never a root itself.
// The manifest arrives over HTTPS without certificate checks, so its paths
// are not trusted blindly.
bool isManagedEmulatorPath(const std::string& path) {
    if (path.rfind("sdmc:/", 0) != 0) return false;
    if (path.find("..") != std::string::npos || path.find('\\') != std::string::npos) return false;
    static const char* const kRoots[] = {"sdmc:/switch/", "sdmc:/tico/", "sdmc:/retroarch/"};
    for (const char* root : kRoots) {
        const size_t n = std::strlen(root);
        if (path.size() > n && path.compare(0, n, root) == 0) return true;
    }
    return false;
}

// Folders shared by many packages: they must never be removed as a whole.
bool isSharedEmulatorDir(std::string dir) {
    while (dir.size() > 6 && dir.back() == '/') dir.pop_back();
    static const char* const kShared[] = {
        "sdmc:", "sdmc:/switch", "sdmc:/switch/wine", "sdmc:/tico", "sdmc:/retroarch",
        "sdmc:/tico/modules", "sdmc:/tico/system", "sdmc:/tico/roms",
        "sdmc:/retroarch/cores", "sdmc:/retroarch/system", "sdmc:/switch/TorrentShopNX",
    };
    for (const char* s : kShared) {
        if (dir == s) return true;
    }
    return !isManagedEmulatorPath(dir);
}

std::string asciiLower(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

bool endsWithIgnoreCase(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    return asciiLower(s.substr(s.size() - suffix.size())) == asciiLower(suffix);
}

std::vector<std::string> candidateInstallPaths(const EmulatorPackage& p) {
    std::vector<std::string> out;
    auto pushUnique = [&](const std::string& path) {
        if (path.empty()) return;
        if (std::find(out.begin(), out.end(), path) == out.end()) {
            out.push_back(path);
        }
    };

    pushUnique(p.install_path);

    // Non-archive .nro placed in sdmc:/switch/<subdir>/<file>.nro may also live directly
    // under sdmc:/switch/<file>.nro or use lowercase casing.
    const std::string switchPrefix = "sdmc:/switch/";
    if (!p.is_archive && p.install_path.rfind(switchPrefix, 0) == 0 && endsWithIgnoreCase(p.install_path, ".nro")) {
        std::string rel = p.install_path.substr(switchPrefix.size());
        size_t slash = rel.rfind('/');
        if (slash != std::string::npos) {
            std::string fname = rel.substr(slash + 1);
            pushUnique(switchPrefix + fname);
            pushUnique(switchPrefix + asciiLower(fname));
            pushUnique(switchPrefix + asciiLower(rel));
        }
    }

    if (p.id == "tico") {
        pushUnique("sdmc:/switch/tico.nro");
        pushUnique("sdmc:/switch/Tico/tico.nro");
        pushUnique("sdmc:/switch/Tico/Tico.nro");
        pushUnique("sdmc:/switch/Tico.nro");
    } else if (p.id == "duckstation") {
        pushUnique("sdmc:/switch/duckstation/switch/duckstation/duckstation.nro");
    } else if (p.id == "ppsspp") {
        pushUnique("sdmc:/switch/ppsspp/PPSSPP.nro");
        pushUnique("sdmc:/switch/ppsspp/PPSSPP_GL.nro");
        pushUnique("sdmc:/switch/ppsspp/switch/ppsspp/PPSSPP.nro");
    } else if (p.id == "mgba") {
        pushUnique("sdmc:/switch/mGBA/mgba.nro");
        pushUnique("sdmc:/switch/mGBA/mGBA.nro");
    }

    return out;
}

} // namespace

std::string RetroEmulatorManager::resolvePlatformPath(const std::string& path) {
#ifdef __SWITCH__
    return path;
#else
    if (path.rfind("sdmc:/", 0) == 0) {
        return "./" + path.substr(6);
    }
    return path;
#endif
}

RetroEmulatorManager::RetroEmulatorManager() {
    initPackages();
    loadInstalledVersions();
    loadLocalManifest();
    healInstalledEmulators();
}

void RetroEmulatorManager::initPackages() {
    packages_ = {
        // --- 0. Tico Emulation Frontend ---
        {
            "tico",
            "Tico Frontend",
            "ticohq",
            "0.8.2",
            "Ретро-лаунчер: запускает игры всех консолей каталога, кроме PS Vita и Wii U, через модули эмуляторов",
            "tico",
            "https://github.com/ticohq/tico/releases/latest/download/tico.nro",
            "tico.nro",
            "sdmc:/switch/tico/tico.nro",
            "",
            false,
            42803022,
            {"nes", "snes", "n64", "gbc", "gba", "nds", "3ds", "gamecube", "wii", "ps1", "psp", "sega_ms", "sega_gg", "sega_md", "sega_cd", "sega_32x", "dreamcast"},
            nvgRGBA(124, 77, 255, 255),
            "tico_bios"
        },

        // --- 1. Nintendo 3DS ---
        {
            "dekopon",
            "Dekopon (Citra)",
            "PalindromicBreadLoaf",
            "2.2.3-RC1",
            "Высокопроизводительный форк Citra на базе Azahar для Nintendo Switch",
            "nintendo",
            "https://github.com/PalindromicBreadLoaf/dekopon/releases/download/v2.2.3-RC1/dekopon.nro",
            "dekopon.nro",
            "sdmc:/switch/dekopon/dekopon.nro",
            "",
            false,
            47 * 1024 * 1024,
            {"3ds"},
            nvgRGBA(244, 67, 54, 255)
        },

        // --- 2. Sony PlayStation 2 ---
        {
            "nethersx2",
            "NetherSX2",
            "NaGaa95",
            "1.2.5",
            "Нативный порт NetherSX2 для Switch с поддержкой 4 ядер CPU и SDL-интерфейсом",
            "sony",
            "https://github.com/NaGaa95/NetherSX2_nx/releases/download/1.2.5/NetherSX2.nro",
            "NetherSX2.nro",
            "sdmc:/switch/NetherSX2/NetherSX2.nro",
            "",
            false,
            98 * 1024 * 1024,
            {"ps2"},
            nvgRGBA(0, 36, 100, 255)
        },

        // --- 3. Nintendo GameCube & Wii ---
        {
            "dolphin",
            "Dolphin Standalone",
            "NaGaa95",
            "1.0.4",
            "Нативный эмулятор GameCube и Wii на базе Mesa Horizon SDK",
            "nintendo",
            "https://github.com/NaGaa95/dolphin-nx/releases/download/1.0.4/dolphin.nro",
            "dolphin.nro",
            "sdmc:/switch/dolphin/dolphin.nro",
            "",
            false,
            47 * 1024 * 1024,
            {"gamecube", "wii"},
            nvgRGBA(103, 58, 183, 255)
        },

        // --- 4. Sony PlayStation Vita ---
        {
            "vita3k",
            "Vita3K Standalone",
            "NaGaa95",
            "1.5.1",
            "Экспериментальный эмулятор PS Vita с поддержкой архивов ZIP, VPK и PKG",
            "sony",
            "https://github.com/NaGaa95/Vita3K-nx/releases/download/1.5.1/Vita3K.nro",
            "Vita3K.nro",
            "sdmc:/switch/Vita3K/Vita3K.nro",
            "",
            false,
            89100960,
            {"psvita"},
            nvgRGBA(0, 150, 214, 255),
            "vita_fw",
            {},
            "NaGaa95/Vita3K-nx",
            "Vita3K.nro"
        },

        // --- 5. Nintendo Wii U ---
        {
            "cemu",
            "Cemu Standalone",
            "NaGaa95",
            "1.3.4",
            "Нативный порт эмулятора Wii U с поддержкой OpenGL NVC0 и Zink",
            "nintendo",
            "https://github.com/NaGaa95/Cemu-nx/releases/download/1.3.4/cemu.nro",
            "cemu.nro",
            "sdmc:/switch/cemu/cemu.nro",
            "",
            false,
            134706274,
            {"wiiu"},
            nvgRGBA(0, 172, 237, 255),
            "",
            {},
            "NaGaa95/Cemu-nx",
            "cemu.nro"
        },

        // --- 6. Nintendo DS ---
        {
            "drasticds",
            "DraStic DS",
            "NaGaa95",
            "1.1.1",
            "Скоростной порт DraStic для Switch с удобным сенсорным управлением",
            "nintendo",
            "https://github.com/NaGaa95/DrasticDS_nx/releases/download/1.1.1/DrasticDS.nro",
            "DrasticDS.nro",
            "sdmc:/switch/DrasticDS/DrasticDS.nro",
            "",
            false,
            87 * 1024 * 1024,
            {"nds"},
            nvgRGBA(0, 188, 212, 255),
            "drastic_bios"
        },

        // --- 7. Nintendo DS (Альтернативный) ---
        {
            "melonds",
            "melonDS",
            "ArcDelta / Gheoygos",
            "7.2.1",
            "DS/DSi эмулятор с поддержкой портретного режима FlipGrip и DSi NAND",
            "nintendo",
            "https://github.com/ArcDelta/melonDS/releases/download/7.2.1/melonDS.nro",
            "melonDS.nro",
            "sdmc:/switch/melonds/melonDS.nro",
            "",
            false,
            4 * 1024 * 1024,
            {"nds"},
            nvgRGBA(0, 188, 212, 255)
        },

        // --- 8. Sony PlayStation 1 ---
        {
            "duckstation",
            "DuckStation Standalone",
            "shooterspps",
            "prerelease-2",
            "Лучший автономный эмулятор PS1 с геометрической коррекцией PGXP и апскейлом",
            "sony",
            "https://github.com/shooterspps/duckstation/releases/download/prerelease-2/duckstation_switch_prerelease_2-a7feccf-260807.zip",
            "duckstation_switch.zip",
            "sdmc:/switch/duckstation/duckstation.nro",
            "sdmc:/switch/duckstation",
            true,
            11 * 1024 * 1024,
            {"ps1"},
            nvgRGBA(0, 55, 145, 255)
        },

        // --- 9. Sony PSP ---
        {
            "ppsspp",
            "PPSSPP-nx",
            "NaGaa95",
            "1.0.0",
            "Порт эмулятора Sony PlayStation Portable для Switch от NaGaa95. Высокая производительность и поддержка Vulkan",
            "sony",
            "https://github.com/NaGaa95/ppsspp-nx/releases/download/1.0.0/PPSSPP.nro",
            "PPSSPP.nro",
            "sdmc:/switch/ppsspp/PPSSPP.nro",
            "",
            false,
            33554432,
            {"psp"},
            nvgRGBA(30, 136, 229, 255)
        },

        // --- 10. Sega Dreamcast, Naomi, Atomiswave ---
        {
            "flycast",
            "Flycast Standalone",
            "flyinghead",
            "2.7",
            "Полноскоростной эмулятор Dreamcast с поддержкой widescreen и Naomi/Atomiswave",
            "sega",
            "https://github.com/flyinghead/flycast/releases/download/v2.7/flycast-2.7.nro",
            "flycast.nro",
            "sdmc:/switch/flycast/flycast.nro",
            "",
            false,
            15 * 1024 * 1024,
            {"dreamcast"},
            nvgRGBA(255, 87, 34, 255)
        },

        // --- 11. Super Nintendo ---
        {
            "psnes",
            "pSNES",
            "Cpasjuste",
            "7.2",
            "Легковесный автономный эмулятор SNES со встроенным красивым меню и шейдерами",
            "nintendo",
            "https://github.com/Cpasjuste/pemu/releases/download/v7.2/psnes.nro",
            "psnes.nro",
            "sdmc:/switch/pSNES/psnes.nro",
            "",
            false,
            8 * 1024 * 1024,
            {"snes"},
            nvgRGBA(124, 77, 255, 255)
        },

        // --- 12. NES / Famicom ---
        {
            "pnes",
            "pNES",
            "Cpasjuste",
            "7.2",
            "Легковесный автономный эмулятор NES с постерами и быстрой загрузкой",
            "nintendo",
            "https://github.com/Cpasjuste/pemu/releases/download/v7.2/pnes.nro",
            "pnes.nro",
            "sdmc:/switch/pNES/pnes.nro",
            "",
            false,
            8 * 1024 * 1024,
            {"nes"},
            nvgRGBA(230, 0, 18, 255)
        },

        // --- 13. Sega Genesis / Mega Drive / Master System / Game Gear / Sega CD ---
        {
            "pgen",
            "pGEN",
            "Cpasjuste",
            "7.2",
            "Автономный эмулятор линейки консолей Sega с поддержкой обложек и читов",
            "sega",
            "https://github.com/Cpasjuste/pemu/releases/download/v7.2/pgen.nro",
            "pgen.nro",
            "sdmc:/switch/pGEN/pgen.nro",
            "",
            false,
            8 * 1024 * 1024,
            {"sega_md", "sega_ms", "sega_gg", "sega_cd"},
            nvgRGBA(55, 71, 79, 255)
        },

        // --- 14. Game Boy, GBC, GBA ---
        {
            "mgba",
            "mGBA Standalone",
            "endrift",
            "0.10.5",
            "Золотой стандарт эмуляции Game Boy, Color и Advance с низким инпут-лагом",
            "nintendo",
            "https://github.com/mgba-emu/mgba/releases/download/0.10.5/mGBA-0.10.5-switch.7z",
            "mGBA-0.10.5-switch.7z",
            "sdmc:/switch/mGBA/mGBA.nro",
            "sdmc:/switch/mGBA",
            true,
            16 * 1024 * 1024,
            {"gba", "gbc"},
            nvgRGBA(63, 81, 181, 255)
        },

        // --- 15. Game Boy Advance (Альтернатива pemu) ---
        {
            "pgba",
            "pGBA",
            "Cpasjuste",
            "7.2",
            "Удобный эмулятор GBA из линейки pemu с отображением бокс-артов",
            "nintendo",
            "https://github.com/Cpasjuste/pemu/releases/download/v7.2/pgba.nro",
            "pgba.nro",
            "sdmc:/switch/pGBA/pgba.nro",
            "",
            false,
            8 * 1024 * 1024,
            {"gba"},
            nvgRGBA(63, 81, 181, 255)
        },

        // --- 16. Nintendo 64 (RetroArch ядро) ---
        {
            "mupen64plus_next",
            "Mupen64Plus-Next (Core)",
            "libretro / m4xw",
            "latest",
            "Оптимизированное ядро N64 с плагином GLideN64 для запуска через RetroArch",
            "retroarch",
            "https://buildbot.libretro.com/nightly/nintendo/switch/libnx/latest/mupen64plus_next_libretro_libnx.nro",
            "mupen64plus_next_libretro_libnx.nro",
            "sdmc:/retroarch/cores/mupen64plus_next_libretro_libnx.nro",
            "",
            false,
            12 * 1024 * 1024,
            {"n64"},
            nvgRGBA(0, 160, 75, 255)
        },

        // --- 17. Sega 32X (RetroArch ядро) ---
        {
            "picodrive",
            "Picodrive 32X (Core)",
            "libretro",
            "latest",
            "Ядро для эмуляции Sega 32X с точной синхронизацией SH-2 процессоров",
            "retroarch",
            "https://buildbot.libretro.com/nightly/nintendo/switch/libnx/latest/picodrive_libretro_libnx.nro",
            "picodrive_libretro_libnx.nro",
            "sdmc:/retroarch/cores/picodrive_libretro_libnx.nro",
            "",
            false,
            4 * 1024 * 1024,
            {"sega_32x"},
            nvgRGBA(255, 152, 0, 255)
        },

        // --- 18. Autorun (Wine-NX PC Games Runtime) ---
        {
            "autorun",
            "Autorun (Wine-NX)",
            "qret",
            "3.2026.10.16",
            "Среда запуска PC-игр (Wine-NX) для Nintendo Switch — устанавливается в sdmc:/switch/wine",
            "pc",
            "https://github.com/qret/autorun/releases/download/autorun_release_V3_2026-10-16/autorun_release_V3_2026-10-16.zip",
            "autorun_release_V3_2026-10-16.zip",
            "sdmc:/switch/wine/wine-nx-runtime.nro",
            "sdmc:/",
            true,
            17455766,
            {},
            nvgRGBA(14, 165, 233, 255),
            "",
            {},
            "qret/autorun",
            "*.zip"
        }
    };

    addTicoModulePackages();
    applyPackageDefaults();
}

bool RetroEmulatorManager::isVersionLess(const std::string& a, const std::string& b) {
    return versionLess(a, b);
}

std::string RetroEmulatorManager::ticoModulePackageId(const std::string& module_id) {
    return "tico_module_" + module_id;
}

// Since Tico 0.8 every emulator is a module: a folder in sdmc:/tico/modules/<id>/
// with module.json and the emulator .nro, published as tico-<name>-module.zip
// on GitHub. Sizes and versions below are the releases of October 2026;
// refreshGithubReleases() replaces them with the latest ones.
void RetroEmulatorManager::addTicoModulePackages() {
    struct ModuleDef {
        const char* id;
        const char* name;
        const char* repo;
        const char* asset;
        const char* version;
        int64_t size;
        std::vector<std::string> consoles;
    };
    static const std::vector<ModuleDef> modules = {
        {"fceumm",          "FCEUmm",          "ticohq/tico-fceumm",         "tico-fceumm-module.zip",        "3.0.2", 12307291, {"nes"}},
        {"snes9x",          "Snes9x",          "ticohq/tico-snes9x",         "tico-snes9x-module.zip",        "3.0.2", 12238312, {"snes"}},
        {"mupen64plus",     "Mupen64Plus",     "ticohq/tico-mupen64plus",    "tico-mupen64plus-module.zip",   "3.0.2", 17212902, {"n64"}},
        {"gambatte",        "Gambatte",        "ticohq/tico-gambatte",       "tico-gambatte-module.zip",      "3.0.2", 11668346, {"gbc"}},
        {"mgba",            "mGBA",            "ticohq/tico-mgba",           "tico-mgba-module.zip",          "3.0.2", 11648673, {"gba"}},
        {"drastic",         "DraStic",         "ticohq/tico-drasticDS",      "tico-drastic-module.zip",       "3.0.0", 14590150, {"nds"}},
        {"dekopon",         "Dekopon",         "danfromtico/tico-dekopon",   "tico-dekopon-module.zip",       "3.0.0", 17332757, {"3ds"}},
        {"dolphin",         "Dolphin",         "ticohq/tico-dolphin",        "tico-dolphin-module.zip",       "3.0.0", 19858293, {"gamecube", "wii"}},
        {"duckstation",     "DuckStation",     "ticohq/tico-duckstation",    "tico-duckstation-module.zip",   "3.0.0", 26414001, {"ps1"}},
        {"nethersx2",       "NetherSX2",       "ticohq/tico-NetherSX2",      "tico-nethersx2-module.zip",     "3.0.0", 30452100, {"ps2"}},
        {"ppsspp",          "PPSSPP",          "ticohq/tico-ppsspp",         "tico-ppsspp-module.zip",        "3.0.0", 26796853, {"psp"}},
        {"genesis_plus_gx", "Genesis Plus GX", "ticohq/tico-genesisplusgx",  "tico-genesisplusgx-module.zip", "3.0.2", 12545520, {"sega_md", "sega_ms", "sega_gg", "sega_cd"}},
        {"picodrive",       "PicoDrive",       "ticohq/tico-picodrive",      "tico-picodrive-module.zip",     "3.0.2", 11364290, {"sega_32x"}},
        {"flycast",         "Flycast",         "ticohq/tico-flycast",        "tico-flycast-module.zip",       "3.0.0", 14923038, {"dreamcast"}},
    };

    for (const auto& m : modules) {
        EmulatorPackage p;
        p.id = ticoModulePackageId(m.id);
        p.name = m.name;
        p.author = m.repo;
        p.version = m.version;
        p.description = std::string("Tico module: ") + m.name;
        p.category = "tico_module";
        p.download_url = std::string("https://github.com/") + m.repo + "/releases/latest/download/" + m.asset;
        p.filename = m.asset;
        p.install_path = std::string("sdmc:/tico/modules/") + m.id + "/module.json";
        p.extract_dir = "sdmc:/tico/modules";
        p.is_archive = true;
        p.file_size = m.size;
        p.supported_console_ids = m.consoles;
        p.color = nvgRGBA(124, 77, 255, 255);
        p.github_repo = m.repo;
        p.github_asset = m.asset;
        packages_.push_back(p);
    }

    for (auto& p : packages_) {
        if (p.id == "tico") {
            p.github_repo = "ticohq/tico";
            p.github_asset = "tico.nro";
        }
    }
}

bool RetroEmulatorManager::getPackageCopy(const std::string& emu_id, EmulatorPackage& out) const {
    std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
    for (const auto& p : packages_) {
        if (p.id == emu_id) {
            out = p;
            return true;
        }
    }
    return false;
}

std::vector<EmulatorPackage> RetroEmulatorManager::getBuiltinBiosPackages() const {
    return {
        // --- 0. Tico BIOS & System Pack ---
        {
            "tico_bios",
            "Tico BIOS & System Pack",
            "Dump / Libretro",
            "1.0",
            "Комплект BIOS и системных файлов для нативных ядер Tico: NetherSX2, DuckStation, Flycast, Genesis Plus GX, DraStic, mGBA, FCEUmm",
            "tico",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/scph5501.bin",
            "scph5501.bin",
            "sdmc:/tico/system/duckstation/scph5501.bin",
            "",
            false,
            7647232,
            {"ps1", "ps2", "dreamcast", "sega_cd", "nds", "gba", "nes"},
            nvgRGBA(124, 77, 255, 255),
            "",
            {
                // DuckStation (PS1)
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/scph5501.bin", "sdmc:/tico/system/duckstation/scph5501.bin", 524288},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/scph5501.bin", "sdmc:/switch/duckstation/bios/scph5501.bin", 524288},
                // NetherSX2 (PS2)
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/pcsx2/bios/ps2-0230a-20080220.bin", "sdmc:/tico/system/nethersx2/ps2-0230a-20080220.bin", 4194304},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/pcsx2/bios/ps2-0230a-20080220.bin", "sdmc:/switch/NetherSX2/bios/ps2-0230a-20080220.bin", 4194304},
                // Flycast (Dreamcast)
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/dc_boot.bin", "sdmc:/tico/system/flycast/dc_boot.bin", 2097152},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/flash.bin", "sdmc:/tico/system/flycast/flash.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/dc_boot.bin", "sdmc:/switch/flycast/data/dc_boot.bin", 2097152},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/flash.bin", "sdmc:/switch/flycast/data/flash.bin", 131072},
                // Genesis Plus GX (Sega CD)
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_U.bin", "sdmc:/tico/system/genesis_plus_gx/bios_CD_U.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_E.bin", "sdmc:/tico/system/genesis_plus_gx/bios_CD_E.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_J.bin", "sdmc:/tico/system/genesis_plus_gx/bios_CD_J.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_U.bin", "sdmc:/switch/pGEN/bios_CD_U.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_E.bin", "sdmc:/switch/pGEN/bios_CD_E.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_J.bin", "sdmc:/switch/pGEN/bios_CD_J.bin", 131072},
                // DraStic (Nintendo DS)
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios7.bin", "sdmc:/tico/system/drastic/nds_bios_arm7.bin", 16384},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios9.bin", "sdmc:/tico/system/drastic/nds_bios_arm9.bin", 4096},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/firmware.bin", "sdmc:/tico/system/drastic/nds_firmware.bin", 262144},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios7.bin", "sdmc:/switch/drastic/system/nds_bios_arm7.bin", 16384},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios9.bin", "sdmc:/switch/drastic/system/nds_bios_arm9.bin", 4096},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/firmware.bin", "sdmc:/switch/drastic/system/nds_firmware.bin", 262144},
                // mGBA (GBA)
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/gba_bios.bin", "sdmc:/tico/system/mgba/gba_bios.bin", 16384},
                // FCEUmm (FDS)
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/disksys.rom", "sdmc:/tico/system/fceumm/disksys.rom", 8192},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/disksys.rom", "sdmc:/switch/pNES/disksys.rom", 8192}
            }
        },

        // --- 1. PlayStation 2 BIOS (NetherSX2) ---
        {
            "ps2_bios",
            "PlayStation 2 BIOS Pack",
            "Sony / Dump",
            "v2.30",
            "Комплект BIOS PS2 (v2.30 NTSC-U) для запуска игр в NetherSX2",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/pcsx2/bios/ps2-0230a-20080220.bin",
            "ps2-0230a-20080220.bin",
            "sdmc:/tico/system/nethersx2/ps2-0230a-20080220.bin",
            "",
            false,
            4194304,
            {"ps2"},
            nvgRGBA(0, 36, 100, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/pcsx2/bios/ps2-0230a-20080220.bin", "sdmc:/tico/system/nethersx2/ps2-0230a-20080220.bin", 4194304},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/pcsx2/bios/ps2-0230a-20080220.bin", "sdmc:/switch/NetherSX2/bios/ps2-0230a-20080220.bin", 4194304}
            }
        },

        // --- 2. PlayStation 1 BIOS (DuckStation) ---
        {
            "ps1_bios",
            "PlayStation 1 BIOS (SCPH-5501)",
            "Sony / Dump",
            "v3.0",
            "Американский образ BIOS PS1 (SCPH-5501) для DuckStation",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/scph5501.bin",
            "scph5501.bin",
            "sdmc:/tico/system/duckstation/scph5501.bin",
            "",
            false,
            524288,
            {"ps1"},
            nvgRGBA(0, 55, 145, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/scph5501.bin", "sdmc:/tico/system/duckstation/scph5501.bin", 524288},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/scph5501.bin", "sdmc:/switch/duckstation/bios/scph5501.bin", 524288}
            }
        },

        // --- 3. PlayStation Vita Firmware (Vita3K) ---
        {
            "vita_fw",
            "PS Vita Firmware PUP",
            "Sony Interactive Ent.",
            "3.74",
            "Официальный пакет обновления прошивки PS Vita для первой настройки Vita3K",
            "bios",
            "http://dus01.psp2.update.playstation.net/update/psp2/image/2019_0924/sd_8b5f60b56c3da8365b973dba570c53a5/PSP2UPDAT.PUP?dest=us",
            "PSP2UPDAT.PUP",
            "sdmc:/switch/Vita3K/PSP2UPDAT.PUP",
            "",
            false,
            56768512,
            {"psvita"},
            nvgRGBA(0, 150, 214, 255)
        },

        // --- 4. Sega Dreamcast & Naomi (Flycast) ---
        {
            "dreamcast_bios",
            "Dreamcast BIOS & Flash",
            "Sega / Dump",
            "v1.01",
            "Системный BIOS (dc_boot.bin) и энергонезависимая память (flash.bin) для Flycast",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/dc_boot.bin",
            "dc_boot.bin",
            "sdmc:/tico/system/flycast/dc_boot.bin",
            "",
            false,
            2228224,
            {"dreamcast"},
            nvgRGBA(255, 87, 34, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/dc_boot.bin", "sdmc:/tico/system/flycast/dc_boot.bin", 2097152},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/flash.bin", "sdmc:/tico/system/flycast/flash.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/dc_boot.bin", "sdmc:/switch/flycast/data/dc_boot.bin", 2097152},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/dc/flash.bin", "sdmc:/switch/flycast/data/flash.bin", 131072}
            }
        },

        // --- 5. Sega CD (pGEN) ---
        {
            "segacd_bios",
            "Sega CD BIOS Pack",
            "Sega / Dump",
            "v2.00",
            "BIOS привода Sega CD / Mega CD (US, EUR, JPN) для запуска CD-образов",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_U.bin",
            "bios_CD_U.bin",
            "sdmc:/tico/system/genesis_plus_gx/bios_CD_U.bin",
            "",
            false,
            393216,
            {"sega_cd"},
            nvgRGBA(76, 175, 80, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_U.bin", "sdmc:/tico/system/genesis_plus_gx/bios_CD_U.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_E.bin", "sdmc:/tico/system/genesis_plus_gx/bios_CD_E.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_J.bin", "sdmc:/tico/system/genesis_plus_gx/bios_CD_J.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_U.bin", "sdmc:/switch/pGEN/bios_CD_U.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_E.bin", "sdmc:/switch/pGEN/bios_CD_E.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_J.bin", "sdmc:/switch/pGEN/bios_CD_J.bin", 131072}
            }
        },

        // --- 6. Nintendo DS (melonDS) ---
        {
            "nds_bios",
            "Nintendo DS BIOS & Firmware",
            "Nintendo / Dump",
            "v1.0",
            "Оригинальные ARM7/ARM9 BIOS и firmware.bin для melonDS (Wi-Fi, тайминги)",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios7.bin",
            "bios7.bin",
            "sdmc:/switch/melonds/bios7.bin",
            "",
            false,
            282624,
            {"nds"},
            nvgRGBA(0, 188, 212, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios7.bin", "sdmc:/switch/melonds/bios7.bin", 16384},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios9.bin", "sdmc:/switch/melonds/bios9.bin", 4096},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/firmware.bin", "sdmc:/switch/melonds/firmware.bin", 262144}
            }
        },

        // --- 7. Famicom Disk System (pNES) ---
        {
            "fds_bios",
            "Famicom Disk System BIOS",
            "Nintendo / Dump",
            "v1.0",
            "Образ BIOS дисковой системы FDS (disksys.rom) для запуска .fds игр в pNES",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/disksys.rom",
            "disksys.rom",
            "sdmc:/tico/system/fceumm/disksys.rom",
            "",
            false,
            8192,
            {"nes"},
            nvgRGBA(230, 0, 18, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/disksys.rom", "sdmc:/tico/system/fceumm/disksys.rom", 8192},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/disksys.rom", "sdmc:/switch/pNES/disksys.rom", 8192}
            }
        },

        // --- 8. Sega 32X & Sega CD (RetroArch) ---
        {
            "sega32x_bios",
            "RetroArch Sega CD & System BIOS",
            "Sega / Libretro",
            "v2.0",
            "Набор BIOS Sega CD и системных файлов для RetroArch (cores/system)",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_U.bin",
            "bios_CD_U.bin",
            "sdmc:/retroarch/cores/system/bios_CD_U.bin",
            "",
            false,
            393216,
            {"sega_32x", "sega_cd"},
            nvgRGBA(255, 152, 0, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_U.bin", "sdmc:/retroarch/cores/system/bios_CD_U.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_E.bin", "sdmc:/retroarch/cores/system/bios_CD_E.bin", 131072},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios_CD_J.bin", "sdmc:/retroarch/cores/system/bios_CD_J.bin", 131072}
            }
        },

        // --- 9. Nintendo DS (DraStic DS) ---
        {
            "drastic_bios",
            "DraStic DS BIOS & Firmware",
            "Nintendo / Dump",
            "v1.0",
            "Системные файлы ARM7/ARM9 BIOS и nds_firmware.bin для DraStic DS",
            "bios",
            "https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios7.bin",
            "nds_bios_arm7.bin",
            "sdmc:/tico/system/drastic/nds_bios_arm7.bin",
            "",
            false,
            282624,
            {"nds"},
            nvgRGBA(0, 188, 212, 255),
            "",
            {
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios7.bin", "sdmc:/tico/system/drastic/nds_bios_arm7.bin", 16384},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios9.bin", "sdmc:/tico/system/drastic/nds_bios_arm9.bin", 4096},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/firmware.bin", "sdmc:/tico/system/drastic/nds_firmware.bin", 262144},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios7.bin", "sdmc:/switch/drastic/system/nds_bios_arm7.bin", 16384},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/bios9.bin", "sdmc:/switch/drastic/system/nds_bios_arm9.bin", 4096},
                {"https://raw.githubusercontent.com/archtaurus/RetroPieBIOS/master/BIOS/firmware.bin", "sdmc:/switch/drastic/system/nds_firmware.bin", 262144}
            }
        }
    };
}

void RetroEmulatorManager::applyPackageDefaults() {
    for (auto& p : packages_) {
        if (p.id == "tico") {
            if (p.bios_id.empty()) p.bios_id = "tico_bios";
            p.category = "tico";
        } else if (p.id == "nethersx2") {
            if (p.bios_id.empty()) p.bios_id = "ps2_bios";
        } else if (p.id == "duckstation") {
            if (p.bios_id.empty()) p.bios_id = "ps1_bios";
        } else if (p.id == "vita3k") {
            if (p.bios_id.empty()) p.bios_id = "vita_fw";
        } else if (p.id == "flycast") {
            if (p.bios_id.empty()) p.bios_id = "dreamcast_bios";
        } else if (p.id == "pgen") {
            if (p.bios_id.empty()) p.bios_id = "segacd_bios";
        } else if (p.id == "drasticds") {
            if (p.bios_id.empty()) p.bios_id = "drastic_bios";
        } else if (p.id == "melonds") {
            if (p.bios_id.empty()) p.bios_id = "nds_bios";
        } else if (p.id == "pnes") {
            if (p.bios_id.empty()) p.bios_id = "fds_bios";
        } else if (p.id == "picodrive") {
            if (p.bios_id.empty()) p.bios_id = "sega32x_bios";
        } else if (p.id == "retroarch") {
            if (p.bios_id.empty()) p.bios_id = "sega32x_bios";
        }
    }

    for (const auto& bp : getBuiltinBiosPackages()) {
        auto it = std::find_if(packages_.begin(), packages_.end(),
            [&bp](const EmulatorPackage& p) { return p.id == bp.id; });
        if (it == packages_.end()) {
            packages_.push_back(bp);
        } else {
            if (it->companion_downloads.empty() && !bp.companion_downloads.empty()) {
                it->companion_downloads = bp.companion_downloads;
            }
        }
    }
}

const EmulatorPackage* RetroEmulatorManager::findPackage(const std::string& emu_id) const {
    for (const auto& p : packages_) {
        if (p.id == emu_id) return &p;
    }
    return nullptr;
}

const EmulatorPackage* RetroEmulatorManager::getPackageForConsole(const std::string& console_id) const {
    for (const auto& p : packages_) {
        for (const auto& cid : p.supported_console_ids) {
            if (cid == console_id) return &p;
        }
    }
    return nullptr;
}

std::string RetroEmulatorManager::readNroDisplayVersion(const std::string& resolved_path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(resolved_path, ec)) return "";
    uintmax_t raw_size = std::filesystem::file_size(resolved_path, ec);
    if (ec || raw_size < 0x80) return "";
    const uint64_t file_size = static_cast<uint64_t>(raw_size);

    std::ifstream in(resolved_path, std::ios::binary);
    if (!in.is_open()) return "";

    auto readLe32 = [](const uint8_t* p) -> uint32_t {
        return static_cast<uint32_t>(p[0]) |
               (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    };
    auto readLe64 = [&](const uint8_t* p) -> uint64_t {
        return static_cast<uint64_t>(readLe32(p)) |
               (static_cast<uint64_t>(readLe32(p + 4)) << 32);
    };

    uint8_t hdr[0x20] = {};
    in.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (in.gcount() != static_cast<std::streamsize>(sizeof(hdr))) return "";
    if (std::memcmp(hdr + 0x10, "NRO0", 4) != 0) return "";

    const uint32_t nro_size = readLe32(hdr + 0x18);
    if (nro_size < 0x80 || static_cast<uint64_t>(nro_size) + 0x38 > file_size) return "";

    in.seekg(static_cast<std::streamoff>(nro_size), std::ios::beg);
    if (!in) return "";

    uint8_t aset[0x38] = {};
    in.read(reinterpret_cast<char*>(aset), sizeof(aset));
    if (in.gcount() != static_cast<std::streamsize>(sizeof(aset))) return "";
    if (std::memcmp(aset, "ASET", 4) != 0) return "";

    const uint64_t nacp_off = readLe64(aset + 0x18);
    const uint64_t nacp_size = readLe64(aset + 0x20);
    if (nacp_size < 0x3070) return "";
    if (nacp_off > file_size - nro_size) return "";
    if (0x3070 > file_size - nro_size - nacp_off) return "";

    in.seekg(static_cast<std::streamoff>(static_cast<uint64_t>(nro_size) + nacp_off + 0x3060), std::ios::beg);
    if (!in) return "";

    char verBuf[0x10] = {};
    in.read(verBuf, sizeof(verBuf));
    if (in.gcount() != static_cast<std::streamsize>(sizeof(verBuf))) return "";

    size_t len = 0;
    while (len < sizeof(verBuf) && verBuf[len] != '\0') ++len;
    std::string ver(verBuf, len);

    while (!ver.empty() && std::isspace(static_cast<unsigned char>(ver.front()))) ver.erase(ver.begin());
    while (!ver.empty() && std::isspace(static_cast<unsigned char>(ver.back()))) ver.pop_back();

    if (ver.size() >= 2 && (ver[0] == 'v' || ver[0] == 'V') && std::isdigit(static_cast<unsigned char>(ver[1]))) {
        ver.erase(ver.begin());
    }

    if (ver.empty() || !std::isdigit(static_cast<unsigned char>(ver.front()))) return "";
    for (char ch : ver) {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 0x21 || uc > 0x7E) return "";
    }
    return ver;
}

std::string RetroEmulatorManager::findInstalledPath(const std::string& emu_id) const {
    std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
    const auto* p = findPackage(emu_id);
    if (!p || !p->companion_downloads.empty()) return "";

    std::error_code ec;
    for (const auto& candidate : candidateInstallPaths(*p)) {
        std::string resolved = resolvePlatformPath(candidate);
        if (std::filesystem::is_regular_file(resolved, ec) && std::filesystem::file_size(resolved, ec) > 0) {
            return candidate;
        }
        ec.clear();
    }
    return "";
}

std::string RetroEmulatorManager::getTargetInstallPath(const std::string& emu_id) const {
    std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
    const auto* p = findPackage(emu_id);
    if (!p) return "";
    if (!p->is_archive && p->companion_downloads.empty()) {
        std::string existing = findInstalledPath(emu_id);
        if (!existing.empty()) return existing;
    }
    return p->install_path;
}

bool RetroEmulatorManager::isInstalled(const std::string& emu_id) const {
    std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
    const auto* p = findPackage(emu_id);
    if (!p) return false;

    // For multi-file packages (e.g. BIOS sets with companion downloads),
    // verify that all companion files exist on disk with non-zero size
    if (!p->companion_downloads.empty()) {
        for (const auto& comp : p->companion_downloads) {
            std::string cpath = resolvePlatformPath(comp.install_path);
            struct stat cst;
            if (stat(cpath.c_str(), &cst) != 0 || cst.st_size <= 0) return false;
        }
        return true;
    }

    return !findInstalledPath(emu_id).empty();
}

std::string RetroEmulatorManager::getInstalledVersion(const std::string& emu_id) const {
    std::lock_guard<std::mutex> lock(versions_mutex_);
    auto it = installed_versions_.find(emu_id);
    if (it != installed_versions_.end()) {
        return it->second;
    }
    return "";
}

EmulatorInstallStatus RetroEmulatorManager::getInstallStatus(const std::string& emu_id) const {
    std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
    if (!isInstalled(emu_id)) {
        return EmulatorInstallStatus::NOT_INSTALLED;
    }

    const auto* p = findPackage(emu_id);
    if (!p) return EmulatorInstallStatus::INSTALLED;

    // BIOS packages are static dump files and do not have software updates
    if (p->category == "bios" || p->id == "tico_bios") {
        return EmulatorInstallStatus::INSTALLED;
    }

    std::string installedVer = getInstalledVersion(emu_id);
    if (!installedVer.empty() && p->version != "latest" && installedVer != p->version &&
        (p->github_repo.empty() || versionLess(installedVer, p->version))) {
        return EmulatorInstallStatus::UPDATE_AVAILABLE;
    }

    return EmulatorInstallStatus::INSTALLED;
}

void RetroEmulatorManager::recordInstalledVersion(const std::string& emu_id, const std::string& version) {
    {
        std::lock_guard<std::mutex> lock(versions_mutex_);
        installed_versions_[emu_id] = version;
        saveInstalledVersions();
    }
    if (emu_id == "tico") {
        tsnx_ensure_dir(TSNX_TICO_ROMS_DIR);
        tsnx_ensure_dir(TSNX_TICO_COVERS_DIR);
        tsnx_ensure_dir(TSNX_TICO_SYSTEM_DIR);
    } else if (emu_id == "tico_bios") {
        tsnx_ensure_dir(TSNX_TICO_SYSTEM_DIR);
    }
}

void RetroEmulatorManager::loadInstalledVersions() {
    std::lock_guard<std::mutex> lock(versions_mutex_);
    installed_versions_.clear();
    std::string path = resolvePlatformPath(TSNX_DATA_DIR "/installed_emulators.txt");

    std::ifstream in(path);
    if (!in.is_open()) return;

    std::string line;
    while (std::getline(in, line)) {
        size_t eq = line.find('=');
        if (eq != std::string::npos) {
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            if (!k.empty() && !v.empty()) {
                installed_versions_[k] = v;
            }
        }
    }
}

void RetroEmulatorManager::saveInstalledVersions() {
    std::string path = resolvePlatformPath(TSNX_DATA_DIR "/installed_emulators.txt");
    tsnx_ensure_parent_dirs(path.c_str());

    std::string body;
    for (const auto& [k, v] : installed_versions_) {
        body += k + "=" + v + "\n";
    }
    // Written atomically: a crash mid-write used to forget every installed
    // emulator.
    std::string err;
    if (!util::atomicWriteFile(path, body, &err)) {
        util::logLine("RetroEmulatorManager: cannot save installed versions: " + err);
    }
}

bool RetroEmulatorManager::uninstallEmulator(const std::string& emu_id, std::string& out_err) {
    std::lock_guard<std::recursive_mutex> pkgLock(packages_mutex_);
    const auto* p = findPackage(emu_id);
    if (!p) {
        out_err = "Пакет не найден в базе";
        return false;
    }

    std::error_code ec;

    // If there are companion downloads, remove each of them
    if (!p->companion_downloads.empty()) {
        for (const auto& comp : p->companion_downloads) {
            std::string cpath = resolvePlatformPath(comp.install_path);
            if (std::filesystem::exists(cpath, ec)) {
                std::filesystem::remove(cpath, ec);
            }
        }
        std::string mainFile = resolvePlatformPath(p->install_path);
        if (std::filesystem::exists(mainFile, ec)) {
            std::filesystem::remove(mainFile, ec);
            if (ec) {
                out_err = "Ошибка удаления файла: " + ec.message();
                return false;
            }
        }
    } else {
        for (const auto& candidate : candidateInstallPaths(*p)) {
            std::string resolved = resolvePlatformPath(candidate);
            if (!std::filesystem::is_regular_file(resolved, ec)) {
                ec.clear();
                continue;
            }
            std::filesystem::remove(resolved, ec);
            if (ec) {
                out_err = "Ошибка удаления файла: " + ec.message();
                return false;
            }
            if (!p->is_archive) {
                const size_t slash = candidate.rfind('/');
                std::string parentSdmc = slash == std::string::npos ? std::string() : candidate.substr(0, slash);
                if (!parentSdmc.empty() && !isSharedEmulatorDir(parentSdmc)) {
                    std::string resolvedParent = resolvePlatformPath(parentSdmc);
                    if (std::filesystem::is_empty(resolvedParent, ec)) {
                        std::filesystem::remove(resolvedParent, ec);
                    }
                }
            }
        }
    }

    // Autorun extracts into sdmc:/switch/wine alongside the user's drive_c games:
    // remove only the runtime files we installed and leave drive_c/saves untouched.
    if (emu_id == "autorun") {
        static const char* const kAutorunRuntimeFiles[] = {
            "sdmc:/switch/wine/wine-nx-runtime.nro",
            "sdmc:/switch/wine/build-manifest.json",
            "sdmc:/switch/wine/target.txt",
            "sdmc:/switch/wine/README.txt",
        };
        for (const char* f : kAutorunRuntimeFiles) {
            std::string rp = resolvePlatformPath(f);
            if (std::filesystem::is_regular_file(rp, ec)) {
                std::filesystem::remove(rp, ec);
            }
            ec.clear();
        }
        std::string shareDir = resolvePlatformPath("sdmc:/switch/wine/share");
        if (std::filesystem::exists(shareDir, ec)) {
            std::filesystem::remove_all(shareDir, ec);
        }
        ec.clear();
    } else if (p->is_archive && !p->extract_dir.empty()) {
        std::string target = p->extract_dir;
        if (isSharedEmulatorDir(target)) {
            // Several packages extract here (every Tico module goes to
            // sdmc:/tico/modules): remove only this package's own folder, the
            // one that holds its install_path.
            const size_t slash = p->install_path.rfind('/');
            target = slash == std::string::npos ? std::string() : p->install_path.substr(0, slash);
        }
        if (!target.empty() && !isSharedEmulatorDir(target)) {
            std::string dir = resolvePlatformPath(target);
            if (std::filesystem::exists(dir, ec)) {
                std::filesystem::remove_all(dir, ec);
            }
        } else {
            util::logLine("emulators: uninstall " + emu_id + ": not removing shared folder " + p->extract_dir);
        }
    }

    {
        std::lock_guard<std::mutex> lock(versions_mutex_);
        installed_versions_.erase(emu_id);
        if (p->category == "bios") {
            installed_versions_.erase("tico_bios");
        }
        saveInstalledVersions();
    }
    util::logLine("RetroEmulatorManager: uninstalled " + emu_id);
    return true;
}

const EmulatorPackage* RetroEmulatorManager::getBiosPackageForEmulator(const std::string& emu_id) const {
    const auto* emu = findPackage(emu_id);
    if (!emu || emu->bios_id.empty()) return nullptr;
    return findPackage(emu->bios_id);
}

const EmulatorPackage* RetroEmulatorManager::getBiosPackageForConsole(const std::string& console_id) const {
    if (console_id == "ps1") return findPackage("ps1_bios");
    if (console_id == "ps2") return findPackage("ps2_bios");
    if (console_id == "dreamcast") return findPackage("dreamcast_bios");
    if (console_id == "sega_cd") return findPackage("segacd_bios");
    if (console_id == "nds") return findPackage("drastic_bios");
    if (console_id == "psvita") return findPackage("vita_fw");
    if (console_id == "nes") return findPackage("fds_bios");
    if (console_id == "sega_32x") return findPackage("sega32x_bios");
    return nullptr;
}

std::string RetroEmulatorManager::getManifestDownloadUrl() const {
    return "https://raw.githubusercontent.com/Langegen/console-games/main/data/emulators.json";
}

std::string RetroEmulatorManager::getLocalManifestPath() const {
    return resolvePlatformPath(std::string(TSNX_RETRO_DATA_DIR) + "/emulators.json");
}

bool RetroEmulatorManager::saveLocalManifest() {
    std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
    std::string finalPath = getLocalManifestPath();
    tsnx_ensure_parent_dirs(finalPath.c_str());

    try {
        nlohmann::json j = nlohmann::json::array();
        for (const auto& p : packages_) {
            nlohmann::json item;
            item["id"] = p.id;
            item["name"] = p.name;
            item["author"] = p.author;
            item["version"] = p.version;
            item["description"] = p.description;
            item["category"] = p.category;
            item["download_url"] = p.download_url;
            item["filename"] = p.filename;
            item["install_path"] = p.install_path;
            item["extract_dir"] = p.extract_dir;
            item["is_archive"] = p.is_archive;
            item["file_size"] = p.file_size;
            item["supported_console_ids"] = p.supported_console_ids;
            item["color"] = {
                static_cast<int>(p.color.r * 255.0f),
                static_cast<int>(p.color.g * 255.0f),
                static_cast<int>(p.color.b * 255.0f),
                static_cast<int>(p.color.a * 255.0f)
            };
            if (!p.bios_id.empty()) item["bios_id"] = p.bios_id;
            if (!p.companion_downloads.empty()) {
                nlohmann::json comps = nlohmann::json::array();
                for (const auto& cd : p.companion_downloads) {
                    nlohmann::json cj;
                    cj["download_url"] = cd.download_url;
                    cj["install_path"] = cd.install_path;
                    cj["file_size"] = cd.file_size;
                    comps.push_back(cj);
                }
                item["companion_downloads"] = comps;
            }
            j.push_back(item);
        }

        std::string tmpPath = finalPath + ".tmp";
        std::ofstream out(tmpPath, std::ios::trunc);
        if (!out.is_open()) return false;
        out << j.dump(2);
        out.close();

        std::error_code ec;
        std::filesystem::remove(finalPath, ec);
        std::filesystem::rename(tmpPath, finalPath, ec);
        util::logLine("RetroEmulatorManager: saved local manifest with " + std::to_string(packages_.size()) + " packages to " + finalPath);
        return true;
    } catch (const std::exception& e) {
        util::logLine(std::string("RetroEmulatorManager: saveLocalManifest error: ") + e.what());
    }
    return false;
}

bool RetroEmulatorManager::parseManifestFromJson(const std::string& json_str) {
    std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
    try {
        auto j = nlohmann::json::parse(json_str);
        if (!j.is_array()) return false;

        for (const auto& item : j) {
            std::string id = item.value("id", "");
            if (id.empty()) continue;

            auto it = std::find_if(packages_.begin(), packages_.end(),
                [&id](const EmulatorPackage& p) { return p.id == id; });

            if (it != packages_.end() && !it->github_repo.empty()) {
                // Tico and its modules: the built-in definition is authoritative; a cached
                // entry may only bring a newer release (never roll the version back).
                std::string v = item.value("version", "");
                if (!v.empty() && !versionLess(v, it->version)) {
                    it->version = v;
                    std::string url = item.value("download_url", "");
                    if (!url.empty()) it->download_url = url;
                    int64_t size = item.value("file_size", (int64_t)0);
                    if (size > 0) it->file_size = size;
                }
                continue;
            }

            if (it != packages_.end()) {
                if (item.contains("name") && !item["name"].get<std::string>().empty())
                    it->name = item["name"].get<std::string>();
                if (item.contains("author") && !item["author"].get<std::string>().empty())
                    it->author = item["author"].get<std::string>();
                if (item.contains("version") && !item["version"].get<std::string>().empty())
                    it->version = item["version"].get<std::string>();
                if (item.contains("description") && !item["description"].get<std::string>().empty())
                    it->description = item["description"].get<std::string>();
                if (item.contains("category") && !item["category"].get<std::string>().empty())
                    it->category = item["category"].get<std::string>();
                if (item.contains("download_url") && !item["download_url"].get<std::string>().empty())
                    it->download_url = item["download_url"].get<std::string>();
                if (item.contains("filename") && !item["filename"].get<std::string>().empty())
                    it->filename = item["filename"].get<std::string>();
                if (item.contains("install_path") && isManagedEmulatorPath(item["install_path"].get<std::string>()))
                    it->install_path = item["install_path"].get<std::string>();
                if (item.contains("extract_dir")) {
                    std::string dir = item["extract_dir"].get<std::string>();
                    if (dir.empty() || isManagedEmulatorPath(dir)) it->extract_dir = dir;
                }
                if (item.contains("is_archive"))
                    it->is_archive = item["is_archive"].get<bool>();
                if (item.contains("file_size") && item["file_size"].get<int64_t>() > 0)
                    it->file_size = item["file_size"].get<int64_t>();

                if (item.contains("supported_console_ids") && item["supported_console_ids"].is_array() && !item["supported_console_ids"].empty()) {
                    it->supported_console_ids = item["supported_console_ids"].get<std::vector<std::string>>();
                }

                if (item.contains("color") && item["color"].is_array() && item["color"].size() == 4) {
                    it->color = nvgRGBA(item["color"][0].get<int>(),
                                        item["color"][1].get<int>(),
                                        item["color"][2].get<int>(),
                                        item["color"][3].get<int>());
                }

                std::string bId = item.value("bios_id", "");
                if (!bId.empty()) it->bios_id = bId;

                if (item.contains("companion_downloads") && item["companion_downloads"].is_array() && !item["companion_downloads"].empty()) {
                    std::vector<CompanionDownload> comps;
                    for (const auto& cd : item["companion_downloads"]) {
                        CompanionDownload comp;
                        comp.download_url = cd.value("download_url", "");
                        comp.install_path = cd.value("install_path", "");
                        comp.file_size = cd.value("file_size", (int64_t)0);
                        if (!comp.download_url.empty() && isManagedEmulatorPath(comp.install_path)) {
                            comps.push_back(comp);
                        }
                    }
                    if (!comps.empty()) {
                        it->companion_downloads = comps;
                    }
                }
            } else {
                EmulatorPackage p;
                p.id = id;
                p.name = item.value("name", "");
                p.author = item.value("author", "");
                p.version = item.value("version", "");
                p.description = item.value("description", "");
                p.category = item.value("category", "nintendo");
                p.download_url = item.value("download_url", "");
                p.filename = item.value("filename", "");
                p.install_path = item.value("install_path", "");
                p.extract_dir = item.value("extract_dir", "");
                p.is_archive = item.value("is_archive", false);
                p.file_size = item.value("file_size", (int64_t)0);

                if (item.contains("supported_console_ids") && item["supported_console_ids"].is_array()) {
                    p.supported_console_ids = item["supported_console_ids"].get<std::vector<std::string>>();
                }

                if (item.contains("color") && item["color"].is_array() && item["color"].size() == 4) {
                    p.color = nvgRGBA(item["color"][0].get<int>(),
                                      item["color"][1].get<int>(),
                                      item["color"][2].get<int>(),
                                      item["color"][3].get<int>());
                } else {
                    p.color = nvgRGBA(128, 128, 128, 255);
                }

                p.bios_id = item.value("bios_id", "");

                if (item.contains("companion_downloads") && item["companion_downloads"].is_array()) {
                    for (const auto& cd : item["companion_downloads"]) {
                        CompanionDownload comp;
                        comp.download_url = cd.value("download_url", "");
                        comp.install_path = cd.value("install_path", "");
                        comp.file_size = cd.value("file_size", (int64_t)0);
                        if (!comp.download_url.empty() && isManagedEmulatorPath(comp.install_path)) {
                            p.companion_downloads.push_back(comp);
                        }
                    }
                }

                if (!p.download_url.empty() && isManagedEmulatorPath(p.install_path) &&
                    (p.extract_dir.empty() || isManagedEmulatorPath(p.extract_dir))) {
                    packages_.push_back(p);
                } else if (!p.download_url.empty()) {
                    util::logLine("RetroEmulatorManager: manifest package " + p.id + " skipped: unsafe install path");
                }
            }
        }

        applyPackageDefaults();
        util::logLine("RetroEmulatorManager: merged manifest into memory, total packages: " + std::to_string(packages_.size()));
        return true;
    } catch (const std::exception& e) {
        util::logLine(std::string("RetroEmulatorManager: parse error: ") + e.what());
    }
    return false;
}

bool RetroEmulatorManager::loadLocalManifest() {
    std::string path = getLocalManifestPath();
    std::ifstream in(path);
    if (!in.is_open()) return false;

    std::stringstream buffer;
    buffer << in.rdbuf();
    in.close();
    std::string str = buffer.str();
    if (str.empty()) return false;

    // Check if the cached manifest on disk is an obsolete pre-BIOS file or missing drastic_bios / tico_bios
    if (str.find("\"bios\"") == std::string::npos || str.find("\"ps2_bios\"") == std::string::npos || str.find("\"drastic_bios\"") == std::string::npos || str.find("\"tico_bios\"") == std::string::npos) {
        util::logLine("RetroEmulatorManager: detected obsolete local manifest without tico_bios, updating cache to latest built-in definitions");
        saveLocalManifest();
        return true;
    }

    return parseManifestFromJson(str);
}

bool RetroEmulatorManager::refreshManifest(std::function<void(float progress, const std::string& status)> progress_cb) {
    std::string url = getManifestDownloadUrl();
    std::string finalPath = getLocalManifestPath();
    std::string tmpPath = finalPath + ".tmp";

    tsnx_ensure_parent_dirs(tmpPath.c_str());

    util::logLine("RetroEmulatorManager: downloading manifest from " + url);
    if (progress_cb) progress_cb(0.1f, "Загрузка списка эмуляторов...");

    net::HttpClient client;
    client.setTimeout(60);

    bool dlOk = false;
    auto urls = catalog::getRetroDataFallbackUrls(url);
    for (const auto& candidate : urls) {
        if (g_appExiting.load()) break;
        util::logLine("RetroEmulatorManager: trying manifest from " + candidate);
        dlOk = client.downloadToFile(candidate, tmpPath, &g_appExiting, 60);
        if (dlOk && !g_appExiting.load()) {
            catalog::recordMirrorSuccess(candidate);
            break;
        }
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
    }
    if (!dlOk) {
        util::logLine("RetroEmulatorManager: failed to download manifest from " + url);
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        if (g_appExiting.load()) return false;
        return refreshGithubReleases();
    }

    if (progress_cb) progress_cb(0.7f, "Разбор данных манифеста...");

    std::ifstream in(tmpPath);
    if (!in.is_open()) {
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        return false;
    }

    std::stringstream buffer;
    buffer << in.rdbuf();
    in.close();

    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);

    bool parseOk = parseManifestFromJson(buffer.str());
    if (!parseOk) {
        util::logLine("RetroEmulatorManager: invalid JSON received from " + url);
        return false;
    }

    // Tico and its modules come from GitHub releases rather than the manifest.
    refreshGithubReleases(false);

    // Save the fully merged manifest to disk so all BIOSes are preserved
    saveLocalManifest();

    if (progress_cb) progress_cb(1.0f, "Манифест успешно обновлен");
    util::logLine("RetroEmulatorManager: manifest successfully refreshed and cached at " + finalPath);
    return true;
}

namespace {

std::string normalizeReleaseTag(const std::string& id, std::string tag) {
    if (tag.empty()) return tag;
    if (id == "autorun") {
        // e.g. "autorun_release_V3_2026-10-16" -> "3.2026.10.16"
        size_t start = 0;
        for (size_t i = 0; i + 1 < tag.size(); ++i) {
            if ((tag[i] == 'v' || tag[i] == 'V') && std::isdigit(static_cast<unsigned char>(tag[i + 1]))) {
                start = i + 1;
                break;
            }
        }
        std::string out;
        std::string num;
        for (size_t i = start; i <= tag.size(); ++i) {
            if (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
                num += tag[i];
            } else if (!num.empty()) {
                if (!out.empty()) out += '.';
                out += num;
                num.clear();
            }
        }
        if (!out.empty()) return out;
    }
    if (tag[0] == 'v' || tag[0] == 'V') tag = tag.substr(1);
    return tag;
}

} // namespace

bool RetroEmulatorManager::refreshGithubReleases(bool saveIfUpdated) {
    struct Target {
        std::string id, repo, asset;
        bool low_priority = false;
    };
    std::vector<Target> targets;
    {
        std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
        for (const auto& p : packages_) {
            if (!p.github_repo.empty()) {
                targets.push_back({p.id, p.github_repo, p.github_asset, p.category == "tico_module"});
            }
        }
    }
    // Check primary apps (e.g. tico, autorun) before module bundles in case GitHub rate-limits mid-run.
    std::stable_sort(targets.begin(), targets.end(), [](const Target& a, const Target& b) {
        return !a.low_priority && b.low_priority;
    });

    int updated = 0;
    for (const auto& t : targets) {
        if (g_appExiting.load()) break;
        net::HttpClient client;
        client.setTimeout(20);
        net::HttpResponse r = client.httpGet("https://api.github.com/repos/" + t.repo + "/releases/latest",
                                             {"Accept: application/vnd.github+json", "User-Agent: TorrentShopNX"});
        if (r.status_code != 200 || r.body.empty()) {
            util::logLine("RetroEmulatorManager: GitHub release check failed for " + t.repo +
                          " (HTTP " + std::to_string(r.status_code) + ")");
            if (r.status_code == 403 || r.status_code == 429) break; // rate limited: try again tomorrow
            continue;
        }
        try {
            auto j = nlohmann::json::parse(r.body);
            std::string tag = normalizeReleaseTag(t.id, j.value("tag_name", ""));
            int64_t size = 0;
            std::string url;
            std::string matchedAssetName;
            const bool wildcardSuffix = (t.asset.size() > 2 && t.asset.rfind("*.", 0) == 0);
            const std::string suffix = wildcardSuffix ? t.asset.substr(1) : std::string();
            if (j.contains("assets") && j["assets"].is_array()) {
                for (const auto& a : j["assets"]) {
                    const std::string assetName = a.value("name", "");
                    const bool match = wildcardSuffix
                        ? endsWithIgnoreCase(assetName, suffix)
                        : (assetName == t.asset);
                    if (match) {
                        size = a.value("size", (int64_t)0);
                        url = a.value("browser_download_url", "");
                        matchedAssetName = assetName;
                        break;
                    }
                }
            }
            if (tag.empty()) continue;
            std::lock_guard<std::recursive_mutex> lock(packages_mutex_);
            for (auto& p : packages_) {
                if (p.id != t.id) continue;
                p.version = tag;
                if (size > 0) p.file_size = size;
                if (!url.empty()) {
                    p.download_url = url;
                    if (!matchedAssetName.empty()) p.filename = matchedAssetName;
                }
                ++updated;
                break;
            }
        } catch (const std::exception& e) {
            util::logLine(std::string("RetroEmulatorManager: bad GitHub response: ") + e.what());
        }
    }
    util::logLine("RetroEmulatorManager: GitHub releases checked, " + std::to_string(updated) + " of " +
                  std::to_string(targets.size()) + " updated");
    if (updated > 0 && saveIfUpdated) saveLocalManifest();
    return updated > 0;
}

void RetroEmulatorManager::healInstalledEmulators() {
    std::error_code ec;

    // 1. PPSSPP: heal nested switch/ppsspp folder
    std::string pspBase = resolvePlatformPath("sdmc:/switch/ppsspp");
    std::string pspNested = resolvePlatformPath("sdmc:/switch/ppsspp/switch/ppsspp");
    if (std::filesystem::exists(pspNested, ec)) {
        std::string moveErr;
        util::movePath(pspNested, pspBase, moveErr);
        std::filesystem::remove_all(resolvePlatformPath("sdmc:/switch/ppsspp/switch"), ec);
        util::logLine("RetroEmulatorManager: auto-healed PPSSPP folder structure (moved assets and files to " + pspBase + ")");
    } else {
        // Also check if assets alone was left behind in switch/ppsspp/assets
        std::string pspAssetsNested = resolvePlatformPath("sdmc:/switch/ppsspp/switch/ppsspp/assets");
        std::string pspAssetsTarget = resolvePlatformPath("sdmc:/switch/ppsspp/assets");
        if (std::filesystem::exists(pspAssetsNested, ec) && !std::filesystem::exists(pspAssetsTarget, ec)) {
            std::string moveErr;
            util::movePath(pspAssetsNested, pspAssetsTarget, moveErr);
            std::filesystem::remove_all(resolvePlatformPath("sdmc:/switch/ppsspp/switch"), ec);
            util::logLine("RetroEmulatorManager: auto-healed PPSSPP assets folder");
        }
    }
    std::string pspAssetsNested2 = resolvePlatformPath("sdmc:/switch/ppsspp/switch/assets");
    if (std::filesystem::exists(pspAssetsNested2, ec) && !std::filesystem::exists(resolvePlatformPath("sdmc:/switch/ppsspp/assets"), ec)) {
        std::string moveErr;
        util::movePath(pspAssetsNested2, resolvePlatformPath("sdmc:/switch/ppsspp/assets"), moveErr);
        std::filesystem::remove_all(resolvePlatformPath("sdmc:/switch/ppsspp/switch"), ec);
        util::logLine("RetroEmulatorManager: auto-healed PPSSPP switch/assets folder");
    }
    std::string pspSwitchDir = resolvePlatformPath("sdmc:/switch/ppsspp/switch");
    if (std::filesystem::exists(pspSwitchDir, ec)) {
        std::filesystem::remove_all(pspSwitchDir, ec);
    }
    std::string pspGL = resolvePlatformPath("sdmc:/switch/ppsspp/PPSSPP_GL.nro");
    std::string pspTarget = resolvePlatformPath("sdmc:/switch/ppsspp/PPSSPP.nro");
    if (std::filesystem::exists(pspGL, ec) && !std::filesystem::exists(pspTarget, ec)) {
        std::filesystem::rename(pspGL, pspTarget, ec);
    }

    // 2. DuckStation: heal nested switch/duckstation folder
    std::string duckBase = resolvePlatformPath("sdmc:/switch/duckstation");
    std::string duckNested = resolvePlatformPath("sdmc:/switch/duckstation/switch/duckstation");
    if (std::filesystem::exists(duckNested, ec)) {
        std::string moveErr;
        util::movePath(duckNested, duckBase, moveErr);
        std::filesystem::remove_all(resolvePlatformPath("sdmc:/switch/duckstation/switch"), ec);
        util::logLine("RetroEmulatorManager: auto-healed DuckStation folder structure");
    }
    std::string duckSwitchDir = resolvePlatformPath("sdmc:/switch/duckstation/switch");
    if (std::filesystem::exists(duckSwitchDir, ec)) {
        std::filesystem::remove_all(duckSwitchDir, ec);
    }

    // 3. mGBA: heal nested mGBA-*-switch folder
    std::string mgbaBase = resolvePlatformPath("sdmc:/switch/mGBA");
    if (std::filesystem::exists(mgbaBase, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(mgbaBase, ec)) {
            if (entry.is_directory()) {
                std::string dirName = entry.path().filename().string();
                std::string dirLower = dirName;
                std::transform(dirLower.begin(), dirLower.end(), dirLower.begin(), ::tolower);
                if (dirLower.find("mgba") != std::string::npos) {
                    std::string moveErr;
                    util::movePath(entry.path().string(), mgbaBase, moveErr);
                    std::filesystem::remove_all(entry.path(), ec);
                    util::logLine("RetroEmulatorManager: auto-healed mGBA folder structure");
                    break;
                }
            }
        }
        // Normalize mgba.nro -> mGBA.nro if needed
        std::string lowerNro = resolvePlatformPath("sdmc:/switch/mGBA/mgba.nro");
        std::string upperNro = resolvePlatformPath("sdmc:/switch/mGBA/mGBA.nro");
        if (std::filesystem::exists(lowerNro, ec) && !std::filesystem::exists(upperNro, ec)) {
            std::filesystem::rename(lowerNro, upperNro, ec);
        }
    }

    // 4. Tico: ensure base directories exist if tico is present
    std::string ticoNroSdmc = findInstalledPath("tico");
    std::string ticoDir = resolvePlatformPath(TSNX_TICO_BASE_DIR);
    if (!ticoNroSdmc.empty() || std::filesystem::exists(ticoDir, ec)) {
        tsnx_ensure_dir(TSNX_TICO_ROMS_DIR);
        tsnx_ensure_dir(TSNX_TICO_COVERS_DIR);
        tsnx_ensure_dir(TSNX_TICO_SYSTEM_DIR);
    }

    // Only infer or heal Tico's version when an actual tico.nro binary is on disk.
    if (!ticoNroSdmc.empty()) {
        std::string nroVer = readNroDisplayVersion(resolvePlatformPath(ticoNroSdmc));
        bool hasV08Layout = std::filesystem::exists(resolvePlatformPath("sdmc:/tico/data/tico.vault"), ec);
        if (!hasV08Layout) {
            std::string modulesDir = resolvePlatformPath(TSNX_TICO_MODULES_DIR);
            if (std::filesystem::is_directory(modulesDir, ec)) {
                for (const auto& entry : std::filesystem::directory_iterator(modulesDir, ec)) {
                    std::error_code ec2;
                    if (entry.is_directory(ec2) && std::filesystem::exists(entry.path() / "module.json", ec2)) {
                        hasV08Layout = true;
                        break;
                    }
                }
            }
        }

        std::lock_guard<std::mutex> lock(versions_mutex_);
        auto it = installed_versions_.find("tico");
        if (it == installed_versions_.end()) {
            if (!nroVer.empty()) {
                installed_versions_["tico"] = nroVer;
                saveInstalledVersions();
            } else if (hasV08Layout) {
                installed_versions_["tico"] = "0.8.0";
                saveInstalledVersions();
            }
        } else if (versionLess(it->second, "0.8.0")) {
            if (!nroVer.empty() && !versionLess(nroVer, "0.8.0")) {
                it->second = nroVer;
                saveInstalledVersions();
            } else if (hasV08Layout) {
                it->second = "0.8.0";
                saveInstalledVersions();
            }
        } else if (!nroVer.empty() && versionLess(it->second, nroVer)) {
            it->second = nroVer;
            saveInstalledVersions();
        }
    }

    // 5. Tico BIOS: check if key Tico system BIOS files exist
    std::string ticoDuckstation = resolvePlatformPath("sdmc:/tico/system/duckstation/scph5501.bin");
    std::string ticoFlycast = resolvePlatformPath("sdmc:/tico/system/flycast/dc_boot.bin");
    if (std::filesystem::exists(ticoDuckstation, ec) || std::filesystem::exists(ticoFlycast, ec)) {
        std::lock_guard<std::mutex> lock(versions_mutex_);
        if (installed_versions_.find("tico_bios") == installed_versions_.end()) {
            installed_versions_["tico_bios"] = "1.0";
            saveInstalledVersions();
        }
    }
}

} // namespace catalog
