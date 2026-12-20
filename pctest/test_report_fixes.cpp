#include <atomic>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "catalog/catalog_fallback.hpp"
#include "net/image_policy.hpp"
#include "utils/extraction_journal.h"
#include "utils/file_ops.h"
#include "utils/log.h"
#include "utils/storage_utils.h"

namespace fs = std::filesystem;

std::atomic<bool> g_appExiting{false};

namespace util {

void logLine(const std::string&) {}

std::string normalizeFsPath(const std::string& path) {
    std::string out = path;
    for (char& c : out) {
        if (c == '\\') c = '/';
    }
    return out;
}

bool safeCreateDirectories(const std::string& path) {
    std::error_code ec;
    fs::create_directories(fs::u8path(path), ec);
    return !ec || fs::is_directory(fs::u8path(path), ec);
}

} // namespace util

namespace {

int g_fail = 0;

void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

void writeFile(const fs::path& p, size_t n, char ch = 'a') {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    std::string buf(n, ch);
    out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
}

void testStorageHelpers(const fs::path& root) {
    const fs::path cacheDir = root / "cache";
    std::error_code ec;
    fs::remove_all(cacheDir, ec);
    fs::create_directories(cacheDir, ec);

    // Loose files directly inside cacheDir
    writeFile(cacheDir / "switch_games_stats.json", 120);
    writeFile(cacheDir / "pc_games_stats.json", 80);
    // Nested subdirectories
    writeFile(cacheDir / "homebrew" / "repo.json", 300);
    writeFile(cacheDir / "thumbnails" / "a" / "b.png", 500);

    check(util::dirLooseFilesSize(cacheDir.string()) == 200,
          "dirLooseFilesSize counts only top-level regular files");

    const uint64_t freedLoose = util::deleteLooseFilesInDir(cacheDir.string());
    check(freedLoose == 200, "deleteLooseFilesInDir returns freed loose bytes");
    check(util::dirLooseFilesSize(cacheDir.string()) == 0,
          "deleteLooseFilesInDir removes all top-level files");
    check(fs::exists(cacheDir / "homebrew" / "repo.json"),
          "deleteLooseFilesInDir leaves subdirectories intact");
    check(fs::exists(cacheDir / "thumbnails" / "a" / "b.png"),
          "deleteLooseFilesInDir leaves nested files intact");

    // Add a loose file again and clear everything recursively
    writeFile(cacheDir / "library_scan.json", 100);
    const uint64_t expectedAll = 100 + 300 + 500;
    const uint64_t freedAll = util::deleteDirContents(cacheDir.string());
    check(freedAll == expectedAll,
          "deleteDirContents accounts for bytes in subdirectories and loose files");
    check(fs::is_directory(cacheDir), "deleteDirContents keeps the directory itself");
    check(util::dirSizeRecursive(cacheDir.string()) == 0,
          "deleteDirContents leaves directory empty");
}

void testImagePolicy() {
    // HTML / challenge / proxy payloads -> cooldown = true, symlink = false
    check(net::shouldCooldownHostOnInvalidImagePayload("  <!DOCTYPE html><html><body>err</body></html>"),
          "HTML doctype triggers host cooldown");
    check(net::shouldCooldownHostOnInvalidImagePayload("<html><title>404</title></html>"),
          "HTML tag triggers host cooldown");
    check(net::shouldCooldownHostOnInvalidImagePayload("Please wait - Cloudflare Just a moment..."),
          "Cloudflare challenge triggers host cooldown");
    check(net::shouldCooldownHostOnInvalidImagePayload("Access Denied by proxy"),
          "Access denied page triggers host cooldown");

    // Git symlink payloads (33-54 bytes, text image paths) -> cooldown = false, symlink = true
    const std::string symlink1 = "Game Name (USA).png";
    const std::string symlink2 = "../Nintendo - NES/Named_Boxarts/Super Mario Bros. (World).png\n";
    const std::string symlink3 = "covers/sample.WEBP";
    check(!net::shouldCooldownHostOnInvalidImagePayload(symlink1),
          "git symlink .png does not trigger host cooldown");
    check(net::isLikelyGitSymlinkPayload(symlink1),
          "git symlink .png detected");
    check(!net::shouldCooldownHostOnInvalidImagePayload(symlink2),
          "git symlink with newline does not trigger host cooldown");
    check(net::isLikelyGitSymlinkPayload(symlink2),
          "git symlink with newline detected");
    check(net::isLikelyGitSymlinkPayload(symlink3),
          "git symlink case-insensitive .WEBP detected");

    // Random binary, empty, over-256B, or HTML -> symlink = false
    check(!net::isLikelyGitSymlinkPayload(""), "empty payload is not git symlink");
    const std::string binPayload("\x89PNG\r\n\x1a\n\0\0\0\rIHDR.png", 17);
    check(!net::isLikelyGitSymlinkPayload(binPayload), "binary payload with NUL is not git symlink");
    check(!net::shouldCooldownHostOnInvalidImagePayload(binPayload),
          "binary payload with NUL does not trigger host cooldown");
    const std::string tooLong(300, 'x');
    check(!net::isLikelyGitSymlinkPayload(tooLong + ".png"), "over-256B payload is not git symlink");
    check(!net::isLikelyGitSymlinkPayload("<html>foo.png</html>"), "HTML payload is not git symlink");
}

void testLargeGithubFallback() {
    const std::string pcUrl =
        "https://raw.githubusercontent.com/Langegen/pc-games/main/pc_games.json";

    catalog::resetMirrorSessionState();
    catalog::setMirrorPreference(catalog::MirrorPreference::Auto);
    catalog::setPreferChinaMirrors(false);

    auto defUrls = catalog::getLargeGithubFileFallbackUrls(pcUrl);
    check(defUrls.size() == 3, "large GitHub default has 3 URLs (no jsDelivr)");
    check(defUrls[0] == pcUrl, "large GitHub default tries direct URL first");
    check(defUrls[1] == "https://gh-proxy.com/" + pcUrl, "large GitHub default uses gh-proxy second");
    check(defUrls[2] == "https://ghfast.top/" + pcUrl, "large GitHub default uses ghfast third");

    catalog::setPreferChinaMirrors(true);
    auto chinaUrls = catalog::getLargeGithubFileFallbackUrls(pcUrl);
    check(chinaUrls.size() == 3, "large GitHub China mode has 3 URLs (no jsDelivr)");
    check(chinaUrls[0] == "https://gh-proxy.com/" + pcUrl, "large GitHub China tries gh-proxy first");
    check(chinaUrls[1] == "https://ghfast.top/" + pcUrl, "large GitHub China tries ghfast second");
    check(chinaUrls[2] == pcUrl, "large GitHub China tries direct URL third");

    catalog::setPreferChinaMirrors(false);
    catalog::setMirrorPreference(catalog::MirrorPreference::GitLabMirror);
    auto glUrls = catalog::getLargeGithubFileFallbackUrls(pcUrl);
    check(glUrls.size() == 3 && glUrls[0] == "https://gh-proxy.com/" + pcUrl,
          "large GitHub GitLabMirror prefers proxies first");

    catalog::setMirrorPreference(catalog::MirrorPreference::JsDelivr);
    auto jdUrls = catalog::getLargeGithubFileFallbackUrls(pcUrl);
    check(jdUrls.size() == 5, "large GitHub explicit JsDelivr includes both jsDelivr hosts");
    check(jdUrls[0].find("fastly.jsdelivr.net") != std::string::npos,
          "large GitHub explicit JsDelivr puts fastly first");
    check(jdUrls[1].find("cdn.jsdelivr.net") != std::string::npos,
          "large GitHub explicit JsDelivr puts cdn second");
    check(jdUrls[2] == pcUrl, "large GitHub explicit JsDelivr falls back to direct");
    check(jdUrls[3] == "https://gh-proxy.com/" + pcUrl,
          "large GitHub explicit JsDelivr falls back to gh-proxy");
    check(jdUrls[4] == "https://ghfast.top/" + pcUrl,
          "large GitHub explicit JsDelivr falls back to ghfast");

    // Verify existing getGithubMirrorFallbackUrls contract unchanged
    catalog::setMirrorPreference(catalog::MirrorPreference::Auto);
    catalog::setPreferChinaMirrors(false);
    auto ghUrls = catalog::getGithubMirrorFallbackUrls(pcUrl);
    check(ghUrls.size() == 3 && ghUrls[0] == pcUrl &&
              ghUrls[1].find("fastly.jsdelivr.net") != std::string::npos &&
              ghUrls[2].find("cdn.jsdelivr.net") != std::string::npos,
          "getGithubMirrorFallbackUrls remains unchanged");
}

void testExtractionJournalExitBudget(const fs::path& root) {
    const fs::path base = root / "journal";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);

    // Pre-existing foreign file must survive rollback
    const fs::path foreign = base / "keep.txt";
    writeFile(foreign, 16, 'k');

    util::ExtractionJournal journal;
    const fs::path nested = base / "new_port" / "data";
    journal.createDirectories(nested.string());

    const fs::path f1 = base / "new_port" / "game.nro";
    const fs::path f2 = nested / "assets.pak";
    journal.noteFile(f1.string());
    writeFile(f1, 64, '1');
    journal.noteFile(f2.string());
    writeFile(f2, 128, '2');

    // Simulate app exit already in progress
    g_appExiting.store(true);
    journal.rollback();
    g_appExiting.store(false);

    check(!fs::exists(f1), "rollback removes created file f1 during exit budget");
    check(!fs::exists(f2), "rollback removes created file f2 during exit budget");
    check(!fs::exists(nested), "rollback removes empty nested dir during exit budget");
    check(!fs::exists(base / "new_port"), "rollback removes empty parent dir during exit budget");
    check(fs::exists(foreign), "rollback preserves pre-existing foreign file");
}

} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "tsnx_test_report_fixes";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);

    testStorageHelpers(root);
    testImagePolicy();
    testLargeGithubFallback();
    testExtractionJournalExitBudget(root);

    fs::remove_all(root, ec);
    if (g_fail != 0) {
        std::printf("FAILED: %d check(s)\n", g_fail);
        return 1;
    }
    std::printf("ALL PASSED\n");
    return 0;
}
