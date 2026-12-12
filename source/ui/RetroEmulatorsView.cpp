#include "RetroEmulatorsView.hpp"

#include "EmulatorInstallDialog.hpp"
#include "HubComponents.hpp"
#include "ThemeManager.hpp"
#include "style/HeaderHints.hpp"
#include "style/UiTokens.hpp"
#include "../catalog/retro_catalog_manager.h"
#include "../catalog/retro_emulator_manager.h"
#include "../catalog/retro_readiness.h"
#include "../config/config.h"
#include "../utils/i18n_plural.h"
#include "../utils/log.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

using namespace brls::literals;

namespace ui {

namespace {

std::string getConsoleDisplayName(const std::string& cid) {
    if (cid == "3ds") return "3DS";
    if (cid == "ps2") return "PS2";
    if (cid == "gamecube") return "GameCube";
    if (cid == "wii") return "Wii";
    if (cid == "psvita") return "PS Vita";
    if (cid == "wiiu") return "Wii U";
    if (cid == "nds") return "NDS";
    if (cid == "ps1") return "PS1";
    if (cid == "psp") return "PSP";
    if (cid == "dreamcast") return "Dreamcast";
    if (cid == "snes") return "SNES";
    if (cid == "nes") return "NES";
    if (cid == "sega_md") return "Mega Drive";
    if (cid == "sega_ms") return "Master System";
    if (cid == "sega_gg") return "Game Gear";
    if (cid == "sega_cd") return "Sega CD";
    if (cid == "gba") return "GBA";
    if (cid == "gbc") return "GBC";
    if (cid == "n64") return "N64";
    if (cid == "sega_32x") return "Sega 32X";
    const auto* c = catalog::RetroCatalogManager::instance().findConsole(cid);
    return c ? c->name : cid;
}

std::string formatSizeMb(int64_t bytes) {
    double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(1) << mb << " MB";
    return ss.str();
}

bool isStandaloneRunner(const catalog::EmulatorPackage& p) {
    return p.id == "vita3k" || p.id == "cemu";
}

} // namespace

RetroEmulatorsView::RetroEmulatorsView(EmulatorGroup initialGroup)
    : activeGroup_(initialGroup), alive_flag_(std::make_shared<std::atomic<bool>>(true)) {}

RetroEmulatorsView::~RetroEmulatorsView() {
    *alive_flag_ = false;
}

void RetroEmulatorsView::onContentAvailable() {
    if (scroll) {
        scroll->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
    }
    if (titleLabel) {
        titleLabel->setText("app/retro/emulators_title"_i18n);
    }

    if (leftSlot) {
        leftSlot->clearViews();
        sidebarPanel_ = new HubSidebarPanel(308.0f);
        leftSlot->addView(sidebarPanel_);
    }

    this->registerAction("app/retro/action_refresh_list"_i18n, brls::ControllerButton::BUTTON_BACK, [this](brls::View*) {
        refreshManifestOnline();
        return true;
    }, true);

    rebuildAll();

    if (config::ConfigManager::instance().shouldCheckEmulatorManifestToday()) {
        auto flag = alive_flag_;
        brls::async([this, flag]() {
            bool ok = catalog::RetroEmulatorManager::instance().refreshManifest();
            if (!flag->load()) return;
            if (ok) {
                config::ConfigManager::instance().setLastEmulatorManifestCheckDate(
                    config::ConfigManager::currentDateString()
                );
                brls::sync([this, flag]() {
                    if (!flag->load()) return;
                    rebuildAll();
                });
            }
        });
    }
}

void RetroEmulatorsView::refreshManifestOnline() {
    auto flag = alive_flag_;
    brls::Application::notify("app/retro/checking_emu_updates"_i18n);

    brls::async([this, flag]() {
        bool ok = catalog::RetroEmulatorManager::instance().refreshManifest();
        if (!flag->load()) return;

        brls::sync([this, flag, ok]() {
            if (!flag->load()) return;
            if (ok) {
                config::ConfigManager::instance().setLastEmulatorManifestCheckDate(
                    config::ConfigManager::currentDateString()
                );
                brls::Application::notify("app/retro/emu_list_updated"_i18n);
                rebuildAll();
            } else {
                brls::Application::notify("app/retro/emu_list_offline"_i18n);
            }
        });
    });
}

void RetroEmulatorsView::returnFocusToSidebar() {
    auto it = groupRows_.find(static_cast<int>(activeGroup_));
    if (it != groupRows_.end() && it->second) {
        brls::Application::giveFocus(it->second);
    } else if (!sidebarOrder_.empty()) {
        brls::Application::giveFocus(sidebarOrder_[0]);
    }
}

void RetroEmulatorsView::selectGroup(EmulatorGroup g) {
    if (activeGroup_ == g) return;
    if (auto itOld = groupRows_.find(static_cast<int>(activeGroup_)); itOld != groupRows_.end() && itOld->second) {
        itOld->second->setSelected(false);
    }
    activeGroup_ = g;
    if (auto itNew = groupRows_.find(static_cast<int>(activeGroup_)); itNew != groupRows_.end() && itNew->second) {
        itNew->second->setSelected(true);
    }
    lastFocusedPkgId_.clear();
    rebuildRightList();
}

void RetroEmulatorsView::buildSidebar() {
    if (!sidebarPanel_ || !sidebarPanel_->list()) return;
    brls::Box* list = sidebarPanel_->list();

    const bool hadFocus = hubIsDescendantOf(brls::Application::getCurrentFocus(), sidebarPanel_);
    if (hadFocus) brls::Application::giveFocus(nullptr);

    list->clearViews();
    groupRows_.clear();
    sidebarOrder_.clear();

    auto& emuMgr = catalog::RetroEmulatorManager::instance();
    const auto& packages = emuMgr.getPackages();

    int ticoInst = 0, ticoTotal = 0;
    int standaloneInst = 0, standaloneTotal = 0;
    int otherInst = 0, otherTotal = 0;
    for (const auto& p : packages) {
        if (p.category == "pc") continue;
        const bool inst = emuMgr.isInstalled(p.id);
        if (p.id == "tico" || p.category == "tico_module") {
            ++ticoTotal;
            if (inst) ++ticoInst;
        } else if (isStandaloneRunner(p)) {
            ++standaloneTotal;
            if (inst) ++standaloneInst;
        } else {
            ++otherTotal;
            if (inst) ++otherInst;
        }
    }

    const auto allSys = catalog::checkAllSystemFiles();
    int sysPresent = 0, sysMissingReq = 0;
    for (const auto& f : allSys) {
        if (f.present) ++sysPresent;
        else if (!f.optional) ++sysMissingReq;
    }

    list->addView(makeSidebarSectionHeader("app/retro/emu_groups_heading"_i18n));

    auto addGroupRow = [&](EmulatorGroup g, const std::string& iconId, const std::string& title,
                           const std::string& count, NVGcolor color, bool warnDot, bool okDot) {
        auto* row = new HubSidebarRow(
            iconId,
            title,
            count,
            color,
            g == EmulatorGroup::Tico,
            [this, g]() { selectGroup(g); },
            [this]() {
                if (!rightRows_.empty()) brls::Application::giveFocus(rightRows_[0]);
            },
            [this, g]() {
                selectGroup(g);
                if (auto it = groupRows_.find(static_cast<int>(g)); it != groupRows_.end() && it->second) {
                    brls::Application::giveFocus(it->second);
                }
            }
        );
        row->setSelected(activeGroup_ == g);
        if (warnDot) row->setStatusDot(true, style::stateWarn());
        else if (okDot) row->setStatusDot(true, style::stateOk());
        groupRows_[static_cast<int>(g)] = row;
        sidebarOrder_.push_back(row);
        list->addView(row);
    };

    addGroupRow(EmulatorGroup::Tico, "retro_tico", "app/retro/emu_group_tico"_i18n,
                std::to_string(ticoInst) + "/" + std::to_string(ticoTotal),
                nvgRGB(124, 58, 237), ticoInst < ticoTotal, ticoTotal > 0 && ticoInst == ticoTotal);

    addGroupRow(EmulatorGroup::Standalone, "retro_standalone", "app/retro/emu_group_standalone"_i18n,
                std::to_string(standaloneInst) + "/" + std::to_string(standaloneTotal),
                nvgRGB(2, 132, 199), false, standaloneTotal > 0 && standaloneInst == standaloneTotal);

    addGroupRow(EmulatorGroup::SystemFiles, "retro_bios", "app/retro/emu_group_bios"_i18n,
                std::to_string(sysPresent) + "/" + std::to_string(allSys.size()),
                nvgRGB(217, 70, 120), sysMissingReq > 0, sysMissingReq == 0 && !allSys.empty());

    if (otherTotal > 0) {
        addGroupRow(EmulatorGroup::Other, "retro_other", "app/retro/emu_group_other"_i18n,
                    std::to_string(otherInst) + "/" + std::to_string(otherTotal),
                    nvgRGB(100, 116, 139), false, false);
    }

    if (statsHint) {
        const int mainInstalled = ticoInst + standaloneInst;
        const int mainTotal = ticoTotal + standaloneTotal;
        const std::string base = "app/retro/emulators_subtitle"_i18n + " (" +
                                 std::to_string(mainInstalled) + "/" + std::to_string(mainTotal) + ")";
        statsHint->setText(style::headerMeta(base, {
            style::buttonHint(brls::ControllerButton::BUTTON_BACK, "app/header_hint/refresh"_i18n)
        }));
    }

    if (hadFocus) returnFocusToSidebar();
}

brls::Box* RetroEmulatorsView::buildPackageRow(const catalog::EmulatorPackage& pkg) {
    auto& emuMgr = catalog::RetroEmulatorManager::instance();

    std::vector<std::pair<std::string, ChipTone>> inlineChips;
    if (pkg.supported_console_ids.size() > 4) {
        inlineChips.emplace_back(
            util::pluralize("app/plural/systems", static_cast<long long>(pkg.supported_console_ids.size())),
            ChipTone::Accent);
    } else {
        for (const auto& cid : pkg.supported_console_ids) {
            inlineChips.emplace_back(getConsoleDisplayName(cid), ChipTone::Neutral);
        }
    }

    const catalog::EmulatorInstallStatus status = emuMgr.getInstallStatus(pkg.id);
    std::string installedVer = emuMgr.getInstalledVersion(pkg.id);
    std::string shownVer = installedVer.empty() ? pkg.version : installedVer;
    if (status == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE &&
        !installedVer.empty() && !pkg.version.empty() && pkg.version != "latest" &&
        installedVer != pkg.version) {
        inlineChips.emplace_back("v" + installedVer + " -> v" + pkg.version, ChipTone::Warn);
    } else if (!shownVer.empty() && shownVer != "latest") {
        inlineChips.emplace_back("v" + shownVer, ChipTone::Neutral);
    }

    std::string desc;
    if (pkg.id == "tico") {
        desc = "app/retro/tico_emu_desc_modules"_i18n;
    } else if (pkg.category == "tico_module") {
        desc = "app/retro/tico_module_desc"_i18n;
    } else if (pkg.id == "tico_bios") {
        desc = "app/retro/tico_bios_desc"_i18n;
    } else {
        desc = pkg.description;
    }
    if (pkg.category != "tico_module" && !pkg.author.empty()) {
        desc = "app/retro/author_prefix"_i18n + pkg.author + (desc.empty() ? "" : " · " + desc);
    }

    std::vector<std::pair<std::string, ChipTone>> rightChips;
    if (status == catalog::EmulatorInstallStatus::INSTALLED) {
        rightChips.emplace_back("app/retro/emulator_installed"_i18n, ChipTone::Ok);
    } else if (status == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE) {
        rightChips.emplace_back("app/retro/emulator_update_available"_i18n, ChipTone::Warn);
    } else {
        rightChips.emplace_back("app/retro/emulator_download"_i18n, ChipTone::Accent);
    }

    std::string iconId = (pkg.id == "tico" || pkg.category == "tico_module") ? "retro_tico"
                       : isStandaloneRunner(pkg) ? "retro_standalone"
                       : (pkg.category == "bios" ? "retro_bios" : "retro_other");

    auto* row = new HubManagedRow(
        iconId,
        pkg.color,
        false,
        pkg.id == "tico_bios" ? "app/retro/tico_bios_title"_i18n : pkg.name,
        desc,
        inlineChips,
        pkg.file_size > 0 ? formatSizeMb(pkg.file_size) : "",
        rightChips,
        false
    );

    const std::string emuId = pkg.id;
    row->getFocusEvent()->subscribe([this, emuId](brls::View* v) {
        if (v && v->isFocused()) lastFocusedPkgId_ = emuId;
    });

    const catalog::EmulatorPackage curPkg = pkg;
    auto alive = alive_flag_;
    row->registerClickAction([this, alive, curPkg, status](brls::View*) {
        if (!alive->load()) return true;
        catalog::EmulatorPackage activePkg = curPkg;
        catalog::RetroEmulatorManager::instance().getPackageCopy(curPkg.id, activePkg);

        auto afterInstall = [this, alive, activePkg](bool ok) {
            if (!ok || !alive->load()) return;
            rebuildAll();
            if (activePkg.category != "bios" && activePkg.category != "tico_module") {
                handlePostEmulatorInstallFlow(activePkg, [this, alive]() {
                    if (alive->load()) rebuildAll();
                });
            }
        };

        if (status == catalog::EmulatorInstallStatus::NOT_INSTALLED) {
            showEmulatorInstallDialog(activePkg, afterInstall);
            return true;
        }

        auto* chooseDialog = new brls::Dialog("app/retro/emu_prefix"_i18n + activePkg.name + "app/retro/emu_already_installed"_i18n);
        chooseDialog->addButton(status == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE
                                    ? "app/retro/btn_update"_i18n : "app/retro/btn_reinstall"_i18n,
                                [activePkg, afterInstall]() {
            brls::sync([activePkg, afterInstall]() { showEmulatorInstallDialog(activePkg, afterInstall); });
        });

        if (!activePkg.bios_id.empty()) {
            catalog::EmulatorPackage biosPkg;
            if (catalog::RetroEmulatorManager::instance().getPackageCopy(activePkg.bios_id, biosPkg)) {
                chooseDialog->addButton("app/retro/btn_bios"_i18n, [this, alive, biosPkg]() {
                    brls::sync([this, alive, biosPkg]() {
                        if (!alive->load()) return;
                        showEmulatorInstallDialog(biosPkg, [this, alive](bool ok) {
                            if (ok && alive->load()) rebuildAll();
                        });
                    });
                });
            }
        }

        chooseDialog->addButton("app/retro/btn_delete"_i18n, [this, alive, activePkg]() {
            std::string err;
            if (catalog::RetroEmulatorManager::instance().uninstallEmulator(activePkg.id, err)) {
                brls::Application::notify("app/retro/emu_deleted"_i18n);
                if (alive->load()) rebuildAll();
            } else {
                brls::Application::notify("app/retro/emu_delete_error"_i18n + err);
            }
        });
        chooseDialog->addButton("app/common/cancel"_i18n, []() {});
        chooseDialog->open();
        return true;
    });

    if (status != catalog::EmulatorInstallStatus::NOT_INSTALLED) {
        row->registerAction("app/retro/btn_delete"_i18n, brls::ControllerButton::BUTTON_X, [this, alive, curPkg](brls::View*) {
            if (!alive->load()) return true;
            auto* confirmDialog = new brls::Dialog("app/retro/confirm_delete_emu_title"_i18n + curPkg.name + "app/retro/confirm_delete_emu_suffix"_i18n);
            confirmDialog->addButton("app/retro/btn_delete"_i18n, [this, alive, curPkg]() {
                std::string err;
                if (catalog::RetroEmulatorManager::instance().uninstallEmulator(curPkg.id, err)) {
                    brls::Application::notify("app/retro/emu_deleted"_i18n);
                    if (alive->load()) rebuildAll();
                } else {
                    brls::Application::notify("app/retro/emu_delete_error"_i18n + err);
                }
            });
            confirmDialog->addButton("app/common/cancel"_i18n, []() {});
            confirmDialog->open();
            return true;
        });
    }

    row->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        returnFocusToSidebar();
        return true;
    });

    return row;
}

brls::Box* RetroEmulatorsView::buildSystemFileRow(const catalog::SystemFileCheck& f) {
    const auto* cInfo = catalog::RetroCatalogManager::instance().findConsole(f.console_id);
    const std::string title = cInfo ? cInfo->name : f.console_id;
    const NVGcolor iconCol = cInfo ? cInfo->color : ThemeManager::instance().getAccentColor();
    const std::string subtitle = brls::getStr(f.hint_key) + "  →  " + f.dir;

    auto& emuMgr = catalog::RetroEmulatorManager::instance();
    const auto* biosPkg = emuMgr.getBiosPackageForConsole(f.console_id);

    std::vector<std::pair<std::string, ChipTone>> rightChips;
    if (f.present) {
        rightChips.emplace_back("app/retro/sysfile_found"_i18n, ChipTone::Ok);
    } else if (biosPkg != nullptr) {
        rightChips.emplace_back("app/retro/emulator_download"_i18n, ChipTone::Accent);
    } else if (f.optional) {
        rightChips.emplace_back("app/retro/sysfile_optional"_i18n, ChipTone::Neutral);
    } else {
        rightChips.emplace_back("app/retro/sysfile_missing"_i18n, ChipTone::Warn);
    }

    auto* row = new HubManagedRow(
        f.console_id,
        iconCol,
        true,
        title,
        subtitle,
        {},
        "",
        rightChips,
        false
    );

    const std::string focusKey = "sys:" + f.console_id;
    row->getFocusEvent()->subscribe([this, focusKey](brls::View* v) {
        if (v && v->isFocused()) lastFocusedPkgId_ = focusKey;
    });

    const std::string text = brls::getStr(f.hint_key) + "\n\n" + f.dir;
    if (!biosPkg) {
        row->registerClickAction([title, text](brls::View*) {
            auto* dialog = new brls::Dialog(title + "\n\n" + text);
            dialog->addButton("app/common/ok"_i18n, []() {});
            dialog->open();
            return true;
        });
    } else {
        catalog::EmulatorPackage activePkg = *biosPkg;
        auto alive = alive_flag_;
        if (!f.present) {
            row->registerClickAction([this, alive, activePkg](brls::View*) {
                if (!alive->load()) return true;
                showEmulatorInstallDialog(activePkg, [this, alive](bool ok) {
                    if (ok && alive->load()) rebuildAll();
                });
                return true;
            });
        } else {
            row->registerClickAction([this, alive, activePkg, title](brls::View*) {
                if (!alive->load()) return true;
                auto* chooseDialog = new brls::Dialog(title + "\n\n" + "app/retro/bios_already_installed"_i18n);
                chooseDialog->addButton("app/retro/btn_reinstall"_i18n, [this, alive, activePkg]() {
                    brls::sync([this, alive, activePkg]() {
                        if (!alive->load()) return;
                        showEmulatorInstallDialog(activePkg, [this, alive](bool ok) {
                            if (ok && alive->load()) rebuildAll();
                        });
                    });
                });
                chooseDialog->addButton("app/retro/btn_delete"_i18n, [this, alive, activePkg]() {
                    std::string err;
                    if (catalog::RetroEmulatorManager::instance().uninstallEmulator(activePkg.id, err)) {
                        brls::Application::notify("app/retro/bios_deleted"_i18n);
                        if (alive->load()) rebuildAll();
                    } else {
                        brls::Application::notify("app/retro/emu_delete_error"_i18n + err);
                    }
                });
                chooseDialog->addButton("app/common/cancel"_i18n, []() {});
                chooseDialog->open();
                return true;
            });

            row->registerAction("app/retro/btn_delete"_i18n, brls::ControllerButton::BUTTON_X, [this, alive, activePkg, title](brls::View*) {
                if (!alive->load()) return true;
                auto* confirmDialog = new brls::Dialog(brls::getStr("app/retro/confirm_delete_bios_title") + title + "?");
                confirmDialog->addButton("app/retro/btn_delete"_i18n, [this, alive, activePkg]() {
                    std::string err;
                    if (catalog::RetroEmulatorManager::instance().uninstallEmulator(activePkg.id, err)) {
                        brls::Application::notify("app/retro/bios_deleted"_i18n);
                        if (alive->load()) rebuildAll();
                    } else {
                        brls::Application::notify("app/retro/emu_delete_error"_i18n + err);
                    }
                });
                confirmDialog->addButton("app/common/cancel"_i18n, []() {});
                confirmDialog->open();
                return true;
            });
        }
    }

    row->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        returnFocusToSidebar();
        return true;
    });

    return row;
}

brls::Box* RetroEmulatorsView::buildActionRow(const std::string& text, const std::string& detail) {
    auto* row = new HubManagedRow(
        activeGroup_ == EmulatorGroup::SystemFiles ? "retro_bios" : "retro_tico",
        ThemeManager::instance().getAccentColor(),
        false,
        text,
        "",
        {},
        detail,
        {{ "app/retro/emulator_download"_i18n, ChipTone::Accent }},
        true
    );
    row->registerAction("hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        returnFocusToSidebar();
        return true;
    });
    return row;
}

void RetroEmulatorsView::installSequence(std::vector<std::string> package_ids, size_t index) {
    if (index >= package_ids.size()) {
        rebuildAll();
        return;
    }
    catalog::EmulatorPackage pkg;
    if (!catalog::RetroEmulatorManager::instance().getPackageCopy(package_ids[index], pkg)) {
        installSequence(std::move(package_ids), index + 1);
        return;
    }
    auto flag = alive_flag_;
    showEmulatorInstallDialog(pkg, [this, flag, package_ids, index](bool ok) {
        if (!flag->load()) return;
        if (!ok) {
            rebuildAll();
            return;
        }
        brls::sync([this, flag, package_ids, index]() {
            if (flag->load()) installSequence(package_ids, index + 1);
        });
    });
}

void RetroEmulatorsView::rebuildAll() {
    buildSidebar();
    rebuildRightList();
}

void RetroEmulatorsView::rebuildRightList() {
    if (!listBox) return;

    const bool hadFocusRight = hubIsDescendantOf(brls::Application::getCurrentFocus(), scroll);
    if (hadFocusRight) returnFocusToSidebar();

    listBox->clearViews();
    rightRows_.clear();

    auto& emuMgr = catalog::RetroEmulatorManager::instance();
    const auto& packages = emuMgr.getPackages();

    brls::View* targetFocus = nullptr;
    auto addRow = [&](brls::Box* row, const std::string& key) {
        if (!lastFocusedPkgId_.empty() && key == lastFocusedPkgId_) targetFocus = row;
        rightRows_.push_back(row);
        listBox->addView(row);
    };

    if (activeGroup_ == EmulatorGroup::Tico) {
        listBox->addView(makeHubSectionHeading("app/retro/sec_tico_modules"_i18n, nvgRGB(124, 58, 237)));
        if (const auto* tico = emuMgr.findPackage("tico")) {
            addRow(buildPackageRow(*tico), tico->id);
        }

        std::vector<std::string> missingModules;
        int64_t missingBytes = 0;
        for (const auto& p : packages) {
            if (p.category != "tico_module") continue;
            if (!emuMgr.isInstalled(p.id)) {
                missingModules.push_back(p.id);
                missingBytes += p.file_size;
            }
        }
        if (!missingModules.empty()) {
            auto* row = buildActionRow(
                brls::getStr("app/retro/install_missing_modules", std::to_string(missingModules.size())),
                formatSizeMb(missingBytes));
            std::vector<std::string> toInstall;
            if (!emuMgr.isInstalled("tico") || emuMgr.getInstallStatus("tico") == catalog::EmulatorInstallStatus::UPDATE_AVAILABLE) {
                toInstall.push_back("tico");
            }
            toInstall.insert(toInstall.end(), missingModules.begin(), missingModules.end());
            row->registerClickAction([this, toInstall](brls::View*) {
                installSequence(toInstall, 0);
                return true;
            });
            addRow(row, "action:modules");
        }
        for (const auto& p : packages) {
            if (p.category == "tico_module") addRow(buildPackageRow(p), p.id);
        }
    } else if (activeGroup_ == EmulatorGroup::Standalone) {
        listBox->addView(makeHubSectionHeading("app/retro/sec_standalone_emus"_i18n, nvgRGB(2, 132, 199)));
        for (const char* id : {"vita3k", "cemu"}) {
            if (const auto* p = emuMgr.findPackage(id)) addRow(buildPackageRow(*p), p->id);
        }
    } else if (activeGroup_ == EmulatorGroup::SystemFiles) {
        listBox->addView(makeHubSectionHeading("app/retro/sec_system_files"_i18n, nvgRGB(217, 70, 120)));

        std::vector<std::string> missingBiosPackages;
        int64_t missingBiosBytes = 0;
        std::vector<std::string> seenBiosIds;
        auto allSysFiles = catalog::checkAllSystemFiles();
        for (const auto& f : allSysFiles) {
            if (!f.present && !f.optional) {
                if (const auto* biosPkg = emuMgr.getBiosPackageForConsole(f.console_id)) {
                    if (std::find(seenBiosIds.begin(), seenBiosIds.end(), biosPkg->id) == seenBiosIds.end()) {
                        seenBiosIds.push_back(biosPkg->id);
                        missingBiosPackages.push_back(biosPkg->id);
                        missingBiosBytes += biosPkg->file_size;
                    }
                }
            }
        }
        if (!missingBiosPackages.empty()) {
            auto* row = buildActionRow(
                brls::getStr("app/retro/install_missing_bios", std::to_string(missingBiosPackages.size())),
                formatSizeMb(missingBiosBytes));
            row->registerClickAction([this, missingBiosPackages](brls::View*) {
                installSequence(missingBiosPackages, 0);
                return true;
            });
            addRow(row, "action:bios");
        }
        for (const auto& f : allSysFiles) {
            addRow(buildSystemFileRow(f), "sys:" + f.console_id);
        }
    } else {
        listBox->addView(makeHubSectionHeading("app/retro/sec_other_emus"_i18n, nvgRGB(100, 116, 139)));
        for (const auto& p : packages) {
            if (p.category == "pc" || p.id == "tico" || p.category == "tico_module" || isStandaloneRunner(p)) continue;
            addRow(buildPackageRow(p), p.id);
        }
    }

    updateNavigationRoutes();

    if (hadFocusRight && !rightRows_.empty()) {
        brls::View* v = targetFocus ? targetFocus : rightRows_[0];
        brls::Application::giveFocus(v);
    } else if (brls::Application::getCurrentFocus() == nullptr) {
        returnFocusToSidebar();
    }
}

void RetroEmulatorsView::updateNavigationRoutes() {
    auto itActive = groupRows_.find(static_cast<int>(activeGroup_));
    brls::View* activeSidebar = (itActive != groupRows_.end()) ? static_cast<brls::View*>(itActive->second) : nullptr;
    brls::View* rightFirst = rightRows_.empty() ? nullptr : static_cast<brls::View*>(rightRows_[0]);

    for (size_t i = 0; i < sidebarOrder_.size(); ++i) {
        HubSidebarRow* row = sidebarOrder_[i];
        if (!row) continue;
        row->setCustomNavigationRoute(brls::FocusDirection::UP,
            (i > 0) ? static_cast<brls::View*>(sidebarOrder_[i - 1]) : nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::DOWN,
            (i + 1 < sidebarOrder_.size()) ? static_cast<brls::View*>(sidebarOrder_[i + 1]) : nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::LEFT, nullptr);
        row->setCustomNavigationRoute(brls::FocusDirection::RIGHT, rightFirst);
    }

    for (size_t i = 0; i < rightRows_.size(); ++i) {
        brls::Box* r = rightRows_[i];
        if (!r) continue;
        r->setCustomNavigationRoute(brls::FocusDirection::UP,
            (i > 0) ? static_cast<brls::View*>(rightRows_[i - 1]) : nullptr);
        r->setCustomNavigationRoute(brls::FocusDirection::DOWN,
            (i + 1 < rightRows_.size()) ? static_cast<brls::View*>(rightRows_[i + 1]) : nullptr);
        r->setCustomNavigationRoute(brls::FocusDirection::LEFT, activeSidebar);
        r->setCustomNavigationRoute(brls::FocusDirection::RIGHT, nullptr);
    }
}

} // namespace ui
