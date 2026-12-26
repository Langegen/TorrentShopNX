#include "PortInstallFlow.hpp"

#include <borealis.hpp>

#include <map>
#include <memory>
#include <set>

#include "DownloadUiManager.hpp"
#include "DownloadsView.hpp"
#include "FileSelectView.hpp"
#include "ThemeManager.hpp"
#include "../config/config.h"
#include "../installer/PortInstallPlanner.hpp"
#include "../installer/installed_ports.h"
#include "../utils/log.h"
#include "../utils/switch_utils.h"
#include "../utils/thread_utils.h"
#include "../datasource/custom_engine_client.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <chrono>
#include <mutex>
#include <thread>
#include <sys/stat.h>

using namespace brls::literals;

namespace ui {

namespace {

std::string formatSize(unsigned long long bytes) {
    char buf[32];
    if (bytes >= 1024ULL * 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024 * 1024));
    } else if (bytes >= 1024ULL * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024));
    } else {
        std::snprintf(buf, sizeof(buf), "%llu KB", bytes / 1024);
    }
    return buf;
}

// "sdmc:/switch/codmw/game/a.pak" -> "sdmc:/switch/codmw/"
std::string topFolder(const std::string& dest) {
    if (dest.rfind("sdmc:/", 0) != 0) return "";
    std::string rest = dest.substr(6);
    size_t a = rest.find('/');
    if (a == std::string::npos) return "sdmc:/";
    if (rest.compare(0, a, "switch") == 0 || rest.compare(0, a, "atmosphere") == 0) {
        size_t b = rest.find('/', a + 1);
        if (b == std::string::npos) return "sdmc:/" + rest.substr(0, a + 1);
        return "sdmc:/" + rest.substr(0, b + 1);
    }
    return "sdmc:/" + rest.substr(0, a + 1);
}

std::string variantTitle(const installer::PortVariant& v) {
    if (v.title_key.empty()) return v.title;
    return v.title_arg.empty() ? brls::getStr(v.title_key) : brls::getStr(v.title_key, v.title_arg);
}

// Width of brls::Dialog (fixed in borealis dialog.cpp). Content boxes use the
// full width; a narrower box sits at the left edge and looks off-center.
constexpr float kDialogWidth = 720.0f;

// Dialog body: one wrapping label per line. brls::Dialog(text) draws a
// multi-line text as one line that runs past the dialog edges.
struct TextLine {
    std::string text;
    float size = 20.0f;
    bool accent = false;
};

brls::Box* makeTextBox(const std::vector<TextLine>& lines) {
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setWidth(kDialogWidth);
    box->setPadding(30, 36, 24, 36);
    for (const auto& l : lines) {
        auto* label = new brls::Label();
        label->setAutoAnimate(false);
        label->setSingleLine(false);
        label->setIsWrapping(true);
        label->setFontSize(l.size);
        label->setText(l.text);
        label->setMarginBottom(l.size > 20.0f ? 14.0f : 6.0f);
        if (l.accent) label->setTextColor(brls::Application::getTheme()["brls/accent"]);
        box->addView(label);
    }
    return box;
}

void showPreview(const Game& game, std::shared_ptr<installer::PortInstallPlan> plan, int variant,
                 const std::string& installedVariant = "", bool previousVariantMissing = false) {
    const auto& v = plan->variants[static_cast<size_t>(variant)];

    std::set<std::string> folders;
    for (int idx : plan->getFilesForVariant(variant)) {
        auto it = plan->file_destinations.find(idx);
        if (it == plan->file_destinations.end()) continue;
        if (it->second.rfind("sdmc:/", 0) != 0) continue;   // temporary NSP
        bool isArchive = false;
        for (const auto& a : plan->archives_to_extract) {
            if (a.file_index == idx) isArchive = true;
        }
        folders.insert(isArchive ? it->second : topFolder(it->second));
    }
    std::vector<TextLine> lines;
    lines.push_back({cleanTitle(game.title), 24.0f});
    lines.push_back({brls::getStr("app/ports/release_version", game.version.empty() ? "—" : game.version)});
    lines.push_back({brls::getStr("app/ports/preview_variant", variantTitle(v))});
    if (previousVariantMissing) {
        lines.push_back({brls::getStr("app/ports/variant_missing_hint", installedVariant), 17.0f, true});
    }
    lines.push_back({brls::getStr("app/ports/preview_download", formatSize(static_cast<unsigned long long>(v.total_size)))});
    int64_t sdFree = -1;
    util::getStorageFreeSpace(1, sdFree);
    if (sdFree >= 0) {
        lines.push_back({brls::getStr("app/ports/preview_free", formatSize(static_cast<unsigned long long>(sdFree)))});
    }
    // Archives: their unpacked size is known only from the listing read at install time.
    if (!plan->getArchivesForVariant(variant).empty()) lines.push_back({"app/ports/preview_space_note"_i18n, 17.0f});
    lines.push_back({"app/ports/preview_data_note"_i18n, 16.0f, true});
    if (!folders.empty()) {
        lines.push_back({"app/ports/preview_folders"_i18n});
        size_t shown = 0;
        for (const auto& f : folders) {
            if (f.empty()) continue;
            if (shown++ == 5) {
                lines.push_back({"   …", 17.0f});
                break;
            }
            lines.push_back({"   " + f, 17.0f});
        }
    }
    const size_t forwarders = plan->forwardersForVariant(variant).size();
    lines.push_back({plan->launcher_candidate.index >= 0 ? "app/ports/data_preview"_i18n
                     : forwarders == 0 ? "app/ports/preview_no_forwarder"_i18n
                     : forwarders == 1 ? "app/ports/preview_forwarder"_i18n
                                       : brls::getStr("app/ports/preview_forwarders", std::to_string(forwarders))});
    const bool hasExtras = !plan->optional_file_indices.empty();
    if (hasExtras) {
        lines.push_back({brls::getStr("app/ports/preview_extras",
                                      formatSize(static_cast<unsigned long long>(plan->optional_size))), 18.0f});
    }
    if (!plan->recipe_id.empty()) lines.push_back({"app/ports/preview_recipe"_i18n, 17.0f, true});

    auto* dialog = new brls::Dialog(makeTextBox(lines));
    dialog->setCancelable(true);
    Game gameCopy = game;
    dialog->addButton("app/ports/install_btn"_i18n, [gameCopy, plan, variant]() {
        ui::DownloadManager::instance().addPortInstall(gameCopy, plan, variant, false);
        brls::sync([]() { brls::Application::pushActivity(new ui::DownloadsView()); });
    });
    if (hasExtras) {
        dialog->addButton(brls::getStr("app/ports/install_with_extras_btn",
                                       formatSize(static_cast<unsigned long long>(plan->optional_size))),
                          [gameCopy, plan, variant]() {
            ui::DownloadManager::instance().addPortInstall(gameCopy, plan, variant, true);
            brls::sync([]() { brls::Application::pushActivity(new ui::DownloadsView()); });
        });
    }
    // The whole release as files in downloads/, nothing installed.
    dialog->addButton("app/ports/download_files_btn"_i18n, [gameCopy]() {
        ui::DownloadManager::instance().addDownload(gameCopy, {}, -1, "");
        brls::sync([]() { brls::Application::pushActivity(new ui::DownloadsView()); });
    });
    dialog->addButton("app/common/cancel"_i18n, []() {});
    dialog->open();
}

void chooseVariant(const Game& game, std::shared_ptr<installer::PortInstallPlan> plan) {
    // Reordering a recipe or changing the UI language must not change the
    // installed language/mod/engine variant on an update.
    installer::InstalledPort installed;
    installer::InstalledPorts::instance().load(
        installer::InstalledPorts::keyFor(game.topic_id, game.title), installed);
    int preferred = plan->default_variant_index;
    if (preferred < 0 || preferred >= static_cast<int>(plan->variants.size())) preferred = 0;
    const int installedIndex = plan->variantIndexForId(installed.variant_id);
    const bool previousVariantMissing = !installed.variant_id.empty() && installedIndex < 0;
    if (installedIndex >= 0) preferred = installedIndex;
    const std::string installedLabel = installed.variant_title.empty() ? installed.variant_id : installed.variant_title;
    if (plan->variants.size() <= 1) {
        // The preview explicitly explains a missing variant, even when there
        // is only one replacement. Nothing is installed without confirmation.
        showPreview(game, plan, 0, installedLabel, previousVariantMissing);
        return;
    }
    std::vector<std::string> labels;
    for (size_t i = 0; i < plan->variants.size(); ++i) {
        const auto& v = plan->variants[i];
        std::string label = variantTitle(v) + "  •  " + formatSize(static_cast<unsigned long long>(v.total_size));
        if (static_cast<int>(i) == preferred) label = "★ " + label;
        labels.push_back(label);
    }
    auto chosen = std::make_shared<int>(-1);
    Game gameCopy = game;
    // Dropdown calls dismissCb on B as well, so the pick comes from the selection callback.
    auto* dropdown = new brls::Dropdown(
        "app/detail/choose_version_title"_i18n, labels,
        [chosen](int sel) { *chosen = sel; },
        preferred,
        [gameCopy, plan, chosen, installedVariant = installedLabel, previousVariantMissing](int) {
            if (*chosen < 0 || *chosen >= static_cast<int>(plan->variants.size())) return;
            const int v = *chosen;
            brls::sync([gameCopy, plan, v, installedVariant, previousVariantMissing]() {
                showPreview(gameCopy, plan, v, installedVariant, previousVariantMissing);
            });
        });
    brls::Application::pushActivity(new brls::Activity(dropdown));
}

} // namespace

namespace {

// One analysis at a time: a second press while the list is being fetched does nothing.
std::atomic<bool> g_probeRunning{false};

struct ProbeUi {
    std::atomic<bool> running{true};
    std::atomic<bool> cancelled{false};
    brls::Dialog* dialog = nullptr;   // valid while running && !cancelled
    brls::Label* status = nullptr;
};

void showMessage(const std::string& text, const std::string& actionLabel = "",
                 std::function<void()> action = nullptr) {
    std::vector<TextLine> lines;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string part = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        if (!part.empty()) lines.push_back({part});
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    auto* d = new brls::Dialog(makeTextBox(lines));
    d->setCancelable(true);
    if (action) {
        d->addButton(actionLabel, action);
        d->addButton("app/common/cancel"_i18n, []() {});
    } else {
        d->addButton("app/common/ok"_i18n, []() {});
    }
    d->open();
}

// Re-read the manifest after probing. Do not use saveReplacing() for this:
// the data still belongs to the port, not to the separate application.
bool launcherReady(const Game& game, installer::PortInstallPlan& plan,
                   const std::vector<torrent::TorrentFileInfo>& files) {
    installer::InstalledPort port;
    auto key = installer::InstalledPorts::keyFor(game.topic_id, game.title);
    if (!installer::InstalledPorts::instance().load(key, port) || plan.launcher_title_id.empty()) return false;
    const auto app = std::stoull(plan.launcher_title_id, nullptr, 16);
    if (torrentFileTitleId(plan.launcher_candidate.name, "") != app ||
        queryLauncherState(app) != LauncherState::Absent) return false;
    const auto hash = catalog::portReleaseHash(game.magnet);
    if (!plan.matchesLauncherData(port, game.topic_id, hash)) {
        return plan.prepareLayoutRepair(port, game.topic_id, hash, files) &&
               installer::InstalledPorts::instance().repairLayout(key, *plan.layout_repair, false);
    }
    std::map<int, uint64_t> sizes;
    for (const auto& f : files) if (!sizes.emplace(f.index, f.size).second) return false;
    for (int idx : plan.getLooseFilesForVariant(0)) {
        const auto& path = plan.file_destinations.at(idx);
        struct stat st{};
        if (stat(path.c_str(), &st) || !S_ISREG(st.st_mode) ||
            static_cast<uint64_t>(st.st_size) != sizes.at(idx)) {
            util::logLine("port launcher: missing or changed data #" + std::to_string(idx));
            return false;
        }
    }
    return true;
}

// A slow first piece can outlast the streaming installer's header timeout.
// Stage this explicitly reviewed package before starting the normal installer.
// Reuse one exact failed row, including rows created before staging was used.
bool queueReviewedLauncher(const Game& game, const torrent::TorrentFileInfo& file) {
    auto& manager = ui::DownloadManager::instance();
    auto& impl = manager.getImpl();
    const auto topic = game.topic_id + "_" + std::to_string(file.index);
    const auto release = catalog::portReleaseHash(game.magnet);
    if (release.empty() || file.index < 0 || !file.size) return false;
    bool retried = false;
    {
        std::lock_guard<std::recursive_mutex> lock(impl.queueMutex());
        if (manager.hasActiveDownload(topic, game.magnet, file.index, file.name)) return false;
        auto& queue = impl.queueMutable();
        size_t match = queue.size();
        for (size_t i = 0; i < queue.size(); ++i) {
            const auto& row = queue[i];
            if (row.topic_id != topic || row.state != download::DownloadState::Failed) continue;
            if (match != queue.size() || row.group_id != game.topic_id || row.title_id != game.title_id ||
                row.forced_file_index != file.index || row.forced_stream_name != file.name ||
                row.download_total_bytes != file.size || row.selected_files.size() != 1 ||
                row.selected_files.front() != file.index || row.no_install || row.is_pc ||
                row.is_homebrew || row.is_port_auto_install || !row.retro_console_id.empty() ||
                catalog::portReleaseHash(row.magnet) != release) return false;
            match = i;
        }
        if (match != queue.size()) {
            auto& row = queue[match];
            const bool previous = row.resume_enabled;
            row.resume_enabled = true;
            if (!impl.retryDownload(match)) {
                row.resume_enabled = previous;
                return false;
            }
            retried = true;
        }
    }
    if (retried) {
        manager.saveDownloads();
        manager.triggerCallback();
    } else {
        queueSwitchPackage(game, file, false, true);
    }
    return true;
}

void reviewLauncher(Game game, const installer::PortInstallPlan& plan) {
    const auto file = plan.launcher_candidate;
    const auto loc = config::ConfigManager::instance().getInstallLocation();
    const auto target = loc == "sd" ? "app/fileselect/storage_sd"_i18n :
                        loc == "nand" ? "app/fileselect/storage_nand"_i18n :
                        loc == "usb" ? "app/fileselect/storage_usb"_i18n : "app/fileselect/storage_auto"_i18n;
    // The catalog entry describes the entire port, not this one package.
    game.title = cleanTitle(game.title);
    game.image_format = "NSP";
    game.title_id = plan.launcher_title_id;
    if (isHomebrewGame(game) || isPcGame(game)) {
        showMessage("app/ports/launcher_unverified"_i18n);
        return;
    }
    auto once = std::make_shared<std::atomic<bool>>(false);
    showMessage("app/ports/launcher_prompt"_i18n + "\n" + file.name + "\n" +
                brls::getStr("app/ports/preview_download", formatSize(file.size)) + " • " + target +
                "\n" + "app/fileselect/resume_install_desc"_i18n,
                "app/ports/install_btn"_i18n, [game, file, once]() {
        if (once->exchange(true) || g_appExiting.load()) return;
        if (!queueReviewedLauncher(game, file)) {
            showMessage("app/ports/launcher_unverified"_i18n);
            return;
        }
        brls::sync([]() { brls::Application::pushActivity(new ui::DownloadsView()); });
    });
}

} // namespace

void startPortInstallFlow(const Game& game, bool launcherOnly) {
    if (ui::DownloadManager::instance().hasActiveDownload(game.topic_id, game.magnet, -1)) {
        brls::Application::notify("app/downloads/already_in_queue"_i18n);
        return;
    }
    if (g_probeRunning.exchange(true)) return;

    // Modal "analyzing" window: spinner, live swarm status, Cancel.
    auto ui = std::make_shared<ProbeUi>();
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setAlignItems(brls::AlignItems::CENTER);
    box->setWidth(kDialogWidth);
    box->setPadding(40, 40, 30, 40);
    const float textWidth = kDialogWidth - 80.0f;
    auto* spinner = new brls::ProgressSpinner(brls::ProgressSpinnerSize::LARGE);
    spinner->setWidth(64);
    spinner->setHeight(64);
    spinner->setMarginBottom(24);
    box->addView(spinner);
    auto* title = new brls::Label();
    title->setText("app/ports/probe_title"_i18n);
    title->setFontSize(24);
    title->setMarginBottom(12);
    box->addView(title);
    auto* hint = new brls::Label();
    hint->setAutoAnimate(false);
    hint->setSingleLine(false);
    hint->setIsWrapping(true);
    hint->setText("app/ports/probe_wait"_i18n);
    hint->setFontSize(18);
    hint->setWidth(textWidth);
    hint->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    hint->setMarginBottom(12);
    box->addView(hint);
    ui->status = new brls::Label();
    ui->status->setText("app/fileselect/probing"_i18n);
    ui->status->setFontSize(16);
    ui->status->setWidth(textWidth);
    ui->status->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    box->addView(ui->status);

    ui->dialog = new brls::Dialog(box);
    ui->dialog->setCancelable(false);
    ui->dialog->addButton("app/common/cancel"_i18n, [ui]() {
        ui->cancelled.store(true);
        auto& dm = ui::DownloadManager::instance().getImpl();
        dm.cancelProbe();
        if (dm.dataSourceManager().mode() != datasource::DataSourceMode::Remote) {
            datasource::CustomEngineClient::instance().releaseProbeTorrent();
        }
        util::logLine("PortInstallFlow: analysis cancelled by the user");
    });
    ui->dialog->open();

    // Live status of the metadata search (same text as the file-select screen).
    const bool is_remote =
        (ui::DownloadManager::instance().getImpl().dataSourceManager().mode() == datasource::DataSourceMode::Remote);
    if (!is_remote) {
        brls::async([ui]() {
            while (ui->running.load() && !ui->cancelled.load() && !g_appExiting.load()) {
                for (int i = 0; i < 10 && ui->running.load() && !ui->cancelled.load(); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                if (!ui->running.load() || ui->cancelled.load()) break;
                auto s = datasource::CustomEngineClient::instance().probeStatus();
                brls::sync([ui, s]() {
                    if (!ui->running.load() || ui->cancelled.load() || !ui->status) return;
                    std::string text;
                    if (s.active && s.meta_peers_total > 0) {
                        text = brls::getStr("app/fileselect/meta_peers", std::to_string(s.meta_peers_tried),
                                            std::to_string(s.meta_peers_total));
                    } else if (s.active) {
                        text = brls::getStr("app/fileselect/peer_search", s.phase);
                    } else {
                        text = brls::getStr("app/fileselect/swarm_stats", std::to_string(s.seeds),
                                            std::to_string(s.peers), std::to_string(s.dht_nodes));
                    }
                    ui->status->setText(text);
                });
            }
        });
    }

    Game gameCopy = game;
    brls::async([gameCopy, ui, launcherOnly]() {
        std::vector<torrent::TorrentFileInfo> files;
        std::string err;
        bool ok = false;
        if (!ui->cancelled.load()) {
            ok = ui::DownloadManager::instance().getImpl().probeTorrentFiles(gameCopy.magnet, files, &err);
        } else {
            err = "metadata fetch cancelled";
        }
        std::shared_ptr<installer::PortInstallPlan> plan;
        if (ok && !files.empty() && !ui->cancelled.load()) {
            // "auto" in settings means the system language the UI runs in.
            std::string lang = config::ConfigManager::instance().getLanguage();
            if (lang.empty() || lang == "auto") lang = brls::Application::getLocale();
            plan = std::make_shared<installer::PortInstallPlan>(
                installer::PortInstallPlanner::instance().plan(gameCopy.topic_id, gameCopy.title, files, lang));
            util::logLine("PortInstallFlow: " + plan->describe(files, 40));
        } else if (!ui->cancelled.load()) {
            util::logLine("PortInstallFlow: probe failed for " + gameCopy.title + ": " + err);
        }
        const bool ready = launcherOnly && plan && !ui->cancelled.load() && launcherReady(gameCopy, *plan, files);
        brls::sync([gameCopy, ok, plan, ui, launcherOnly, ready]() {
            ui->running.store(false);
            g_probeRunning.store(false);
            if (ui->cancelled.load() || g_appExiting.load()) return;
            ui->status = nullptr;
            // Next step only after the waiting window is gone.
            ui->dialog->close([gameCopy, ok, plan, launcherOnly, ready]() {
                if (!ok || !plan) {
                    showMessage("app/detail/auto_install_probe_failed"_i18n + "\n\n" + "app/ports/probe_failed_hint"_i18n,
                                "app/ports/retry_btn"_i18n, [gameCopy, launcherOnly]() {
                        brls::sync([gameCopy, launcherOnly]() { startPortInstallFlow(gameCopy, launcherOnly); });
                    });
                    return;
                }
                if (launcherOnly) {
                    if (!ready) showMessage("app/ports/launcher_unverified"_i18n);
                    else if (plan->layout_repair) {
                        auto once = std::make_shared<std::atomic<bool>>(false);
                        showMessage(brls::getStr("app/ports/layout_prompt",
                                                std::to_string(plan->layout_repair->moves.size())) +
                                    "\n" + brls::getStr("app/ports/preview_download",
                                                        formatSize(plan->variants.front().total_size)),
                                    "app/ports/install_btn"_i18n, [gameCopy, plan, once]() {
                            if (once->exchange(true) || g_appExiting.load()) return;
                            ui::DownloadManager::instance().addPortInstall(gameCopy, plan, 0, false);
                            brls::sync([]() { brls::Application::pushActivity(new ui::DownloadsView()); });
                        });
                    } else reviewLauncher(gameCopy, *plan);
                    return;
                }
                if (!plan->is_port || plan->variants.empty()) {
                    // Not something the installer understands: offer the plain download.
                    showMessage("app/detail/auto_install_not_port"_i18n, "app/ports/download_files_btn"_i18n, [gameCopy]() {
                        ui::DownloadManager::instance().addDownload(gameCopy, {}, -1, "");
                        brls::sync([]() { brls::Application::pushActivity(new ui::DownloadsView()); });
                    });
                    return;
                }
                chooseVariant(gameCopy, plan);
            });
        });
    });
}

bool isPortInstalled(const Game& game) {
    return installer::InstalledPorts::instance().isInstalled(game.topic_id, game.title);
}

std::string portUpdateStatusText(catalog::PortUpdateStatus status) {
    switch (status) {
        case catalog::PortUpdateStatus::CatalogUnavailable: return "app/library/badge_catalog_unavailable"_i18n;
        case catalog::PortUpdateStatus::NotInCatalog: return "app/library/badge_not_in_catalog"_i18n;
        case catalog::PortUpdateStatus::VersionUnavailable: return "app/library/badge_version_unavailable"_i18n;
        case catalog::PortUpdateStatus::UpToDate: return "app/library/badge_uptodate"_i18n;
        case catalog::PortUpdateStatus::UpdateAvailable: return "app/library/badge_update"_i18n;
        case catalog::PortUpdateStatus::ReleaseChanged: return "app/ports/release_changed_badge"_i18n;
        case catalog::PortUpdateStatus::Older: return "app/ports/catalog_older_badge"_i18n;
        case catalog::PortUpdateStatus::NoDownload: return "app/library/badge_no_update_download"_i18n;
    }
    return "app/library/badge_version_unavailable"_i18n;
}

std::string portUpdateStatusHint(catalog::PortUpdateStatus status) {
    switch (status) {
        case catalog::PortUpdateStatus::ReleaseChanged: return "app/ports/release_changed_hint"_i18n;
        case catalog::PortUpdateStatus::VersionUnavailable: return "app/ports/version_unavailable_hint"_i18n;
        case catalog::PortUpdateStatus::Older: return "app/ports/catalog_older_hint"_i18n;
        default: return "";
    }
}

bool portUpdateNeedsReview(catalog::PortUpdateStatus status) {
    return status == catalog::PortUpdateStatus::UpdateAvailable ||
           status == catalog::PortUpdateStatus::ReleaseChanged;
}

namespace {

std::atomic<bool> g_uninstallRunning{false};

std::string formatUninstallStage(const installer::UninstallProgress& p) {
    switch (p.stage) {
        case installer::UninstallStage::Preparing:
            return "app/ports/uninstall_stage_preparing"_i18n;
        case installer::UninstallStage::DeletingFiles:
            return brls::getStr("app/ports/uninstall_stage_files",
                                std::to_string(p.done), std::to_string(p.total));
        case installer::UninstallStage::CleaningDirs:
            return brls::getStr("app/ports/uninstall_stage_dirs",
                                std::to_string(p.done), std::to_string(p.total));
        case installer::UninstallStage::DeletingForwarders:
            return "app/ports/uninstall_stage_forwarders"_i18n;
    }
    return "app/ports/uninstall_stage_preparing"_i18n;
}

struct UninstallUiState {
    std::atomic<bool> closed{false};
    std::mutex mtx;
    installer::UninstallProgress latest;
    bool updateQueued = false;
    brls::Dialog* dialog = nullptr;
    brls::Label* stageLabel = nullptr;
    brls::Label* itemLabel = nullptr;
    brls::Box* progressFill = nullptr;
    brls::Label* percentLabel = nullptr;
};

} // namespace

void uninstallPortWithProgress(
    const std::string& key,
    const std::string& displayName,
    std::function<void(bool ok, size_t removedFiles, const std::string& error)> onComplete) {
    if (g_uninstallRunning.exchange(true)) {
        brls::Application::notify("app/ports/uninstall_busy"_i18n);
        if (onComplete) onComplete(false, 0, "app/ports/uninstall_busy"_i18n);
        return;
    }

    constexpr float kDialogBoxWidth = 520.0f;
    constexpr float kBarWidth = 472.0f;
    const bool isLight = ui::ThemeManager::instance().isCurrentThemeLight();

    auto* content = new brls::Box(brls::Axis::COLUMN);
    content->setWidth(kDialogBoxWidth);
    content->setPadding(24.0f, 24.0f, 24.0f, 24.0f);
    content->setAlignItems(brls::AlignItems::STRETCH);

    auto* titleLabel = new brls::Label();
    titleLabel->setAutoAnimate(false);
    titleLabel->setSingleLine(true);
    titleLabel->setText(brls::getStr("app/ports/uninstall_progress_title", displayName));
    titleLabel->setFontSize(20.0f);
    titleLabel->setTextColor(ui::ThemeManager::instance().getTextPrimaryColor());
    titleLabel->setMarginBottom(10.0f);
    content->addView(titleLabel);

    auto ui = std::make_shared<UninstallUiState>();

    ui->stageLabel = new brls::Label();
    ui->stageLabel->setAutoAnimate(false);
    ui->stageLabel->setSingleLine(true);
    ui->stageLabel->setText("app/ports/uninstall_stage_preparing"_i18n);
    ui->stageLabel->setFontSize(16.0f);
    ui->stageLabel->setTextColor(ui::ThemeManager::instance().getTextPrimaryColor());
    ui->stageLabel->setMarginBottom(4.0f);
    content->addView(ui->stageLabel);

    ui->itemLabel = new brls::Label();
    ui->itemLabel->setAutoAnimate(false);
    ui->itemLabel->setSingleLine(true);
    ui->itemLabel->setText("");
    ui->itemLabel->setFontSize(13.5f);
    ui->itemLabel->setTextColor(ui::ThemeManager::instance().getTextSecondaryColor());
    ui->itemLabel->setMarginBottom(14.0f);
    content->addView(ui->itemLabel);

    auto* progressBg = new brls::Box(brls::Axis::ROW);
    progressBg->setWidth(kBarWidth);
    progressBg->setHeight(10.0f);
    progressBg->setCornerRadius(5.0f);
    progressBg->setBackgroundColor(isLight ? nvgRGBA(0, 0, 0, 25) : nvgRGBA(42, 45, 52, 255));
    progressBg->setMarginBottom(8.0f);

    ui->progressFill = new brls::Box();
    ui->progressFill->setWidth(0.0f);
    ui->progressFill->setHeight(10.0f);
    ui->progressFill->setCornerRadius(5.0f);
    ui->progressFill->setBackgroundColor(ui::ThemeManager::instance().getAccentColor());
    progressBg->addView(ui->progressFill);
    content->addView(progressBg);

    ui->percentLabel = new brls::Label();
    ui->percentLabel->setAutoAnimate(false);
    ui->percentLabel->setText("0%");
    ui->percentLabel->setFontSize(13.0f);
    ui->percentLabel->setTextColor(ui::ThemeManager::instance().getTextSecondaryColor());
    ui->percentLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    content->addView(ui->percentLabel);

    ui->dialog = new brls::Dialog(content);
    ui->dialog->setCancelable(false);
    if (auto* applet = ui->dialog->getAppletFrame()) {
        applet->setWidth(540.0f);
        applet->setCornerRadius(14.0f);
        applet->setBackgroundColor(isLight ? nvgRGBA(255, 255, 255, 252) : nvgRGBA(24, 26, 32, 252));
    }
    ui->dialog->open();

    const bool started = util::runInBackground([key, ui, onComplete]() {
        struct RunningGuard {
            ~RunningGuard() { g_uninstallRunning.store(false); }
        } guard;

        size_t removed = 0;
        std::string err;
        bool ok = false;
        try {
            ok = installer::InstalledPorts::instance().uninstall(
                key, removed, err,
                [ui](const installer::UninstallProgress& p) {
                    if (ui->closed.load() || g_appExiting.load()) return;
                    bool shouldSchedule = false;
                    {
                        std::lock_guard<std::mutex> lock(ui->mtx);
                        ui->latest = p;
                        if (!ui->updateQueued) {
                            ui->updateQueued = true;
                            shouldSchedule = true;
                        }
                    }
                    if (!shouldSchedule) return;
                    brls::sync([ui]() {
                        if (ui->closed.load() || g_appExiting.load()) return;
                        installer::UninstallProgress snap;
                        {
                            std::lock_guard<std::mutex> lock(ui->mtx);
                            snap = ui->latest;
                            ui->updateQueued = false;
                        }
                        if (ui->stageLabel) ui->stageLabel->setText(formatUninstallStage(snap));
                        if (ui->itemLabel) ui->itemLabel->setText(snap.current_item);
                        const float pct = std::max(0.0f, std::min(100.0f, snap.percent));
                        if (ui->progressFill) ui->progressFill->setWidth(kBarWidth * (pct / 100.0f));
                        if (ui->percentLabel) {
                            ui->percentLabel->setText(std::to_string(static_cast<int>(std::lround(pct))) + "%");
                        }
                    });
                },
                []() { return g_appExiting.load(); });
        } catch (const std::exception& e) {
            err = e.what();
            util::logLine(std::string("PortInstallFlow: uninstall exception: ") + e.what());
        } catch (...) {
            err = "Uninstall failed";
            util::logLine("PortInstallFlow: uninstall unknown exception");
        }

        if (g_appExiting.load()) {
            ui->closed.store(true);
            return;
        }
        brls::sync([ui, ok, removed, err, onComplete]() {
            if (ui->closed.exchange(true)) return;
            ui->stageLabel = nullptr;
            ui->itemLabel = nullptr;
            ui->progressFill = nullptr;
            ui->percentLabel = nullptr;
            ui->dialog->close([ok, removed, err, onComplete]() {
                if (onComplete) onComplete(ok, removed, err);
            });
        });
    }, "port-uninstall");

    if (!started) {
        g_uninstallRunning.store(false);
        ui->closed.store(true);
        ui->stageLabel = nullptr;
        ui->itemLabel = nullptr;
        ui->progressFill = nullptr;
        ui->percentLabel = nullptr;
        ui->dialog->close([onComplete]() {
            if (onComplete) onComplete(false, 0, "Failed to start uninstall task");
        });
    }
}

void confirmPortUninstall(const Game& game, std::function<void(bool ok)> onFinished) {
    const std::string key = installer::InstalledPorts::keyFor(game.topic_id, game.title);
    installer::InstalledPort port;
    if (!installer::InstalledPorts::instance().load(key, port)) {
        brls::Application::notify("app/ports/not_installed"_i18n);
        if (onFinished) onFinished(false);
        return;
    }
    const std::string displayName = cleanTitle(game.title);
    auto* dialog = new brls::Dialog(makeTextBox({{brls::getStr("app/ports/uninstall_confirm", displayName,
                                                               std::to_string(port.files.size()))}}));
    dialog->setCancelable(true);
    dialog->addButton("app/ports/uninstall_btn"_i18n, [key, displayName, onFinished]() {
        uninstallPortWithProgress(key, displayName,
                                  [onFinished](bool ok, size_t removed, const std::string& err) {
                                      brls::Application::notify(
                                          ok ? brls::getStr("app/ports/uninstall_done", std::to_string(removed))
                                             : err);
                                      if (onFinished) onFinished(ok);
                                  });
    });
    dialog->addButton("app/common/cancel"_i18n, []() {});
    dialog->open();
}

} // namespace ui
