#include "../../utils/log.h"
#include "../../catalog/homebrew_library_status.hpp"
#include "HomebrewDetailView.hpp"

#include "HomebrewGlue.hpp"
#include "../HubComponents.hpp"
#include "../ThemeManager.hpp"
#include "../style/UiTokens.hpp"
#include "../../catalog/homebrew_view_model.hpp"
#include "../../catalog/sysmodules.hpp"

#include <algorithm>
#include <cmath>

using namespace brls::literals;

namespace ui {

namespace {

std::array<std::string, 4> sizeUnits() {
    return {"app/homebrew/unit_b"_i18n, "app/homebrew/unit_kb"_i18n, "app/homebrew/unit_mb"_i18n,
            "app/homebrew/unit_gb"_i18n};
}

std::string stageText(const homebrew::InstallProgress& p) {
    const int pct = static_cast<int>(std::lround(p.fraction * 100.0f));
    switch (p.stage) {
        case homebrew::InstallProgress::Stage::Prepare: return "app/homebrew/stage_prepare"_i18n;
        case homebrew::InstallProgress::Stage::Download:
            return brls::getStr("app/homebrew/stage_download", std::to_string(pct) + "%");
        case homebrew::InstallProgress::Stage::Verify: return "app/homebrew/stage_verify"_i18n;
        case homebrew::InstallProgress::Stage::Extract:
            return brls::getStr("app/homebrew/stage_extract", std::to_string(pct) + "%");
        case homebrew::InstallProgress::Stage::Finish: return "app/homebrew/stage_finish"_i18n;
        case homebrew::InstallProgress::Stage::Remove: return "app/homebrew/stage_remove"_i18n;
    }
    return "";
}

bool hasSettings(const homebrew::Installed& in) {
    for (const auto& e : in.manifest)
        if (e.op == homebrew::ManifestOp::Get || e.path.rfind("config/", 0) == 0) return true;
    return false;
}

}  // namespace

std::string homebrewErrorText(homebrew::InstallError e) {
    switch (e) {
        case homebrew::InstallError::None: return "";
        case homebrew::InstallError::Cancelled: return "app/homebrew/err_cancelled"_i18n;
        case homebrew::InstallError::Network: return "app/homebrew/err_network"_i18n;
        case homebrew::InstallError::Checksum: return "app/homebrew/err_checksum"_i18n;
        case homebrew::InstallError::NoSpace: return "app/homebrew/err_no_space"_i18n;
        case homebrew::InstallError::Forbidden: return "app/homebrew/err_forbidden"_i18n;
        case homebrew::InstallError::BadArchive: return "app/homebrew/err_bad_archive"_i18n;
        case homebrew::InstallError::Write: return "app/homebrew/err_write"_i18n;
        case homebrew::InstallError::NotInstalled: return "app/homebrew/err_not_installed"_i18n;
    }
    return "";
}

HomebrewDetailView::HomebrewDetailView(homebrew::Package pkg, bool libraryReplace, std::function<void()> onInstalled)
    : pkg_(std::move(pkg)), alive_(std::make_shared<std::atomic<bool>>(true)),
      imageToken_(std::make_shared<bool>(true)), libraryReplace_(libraryReplace), onInstalled_(std::move(onInstalled)) {}

HomebrewDetailView::~HomebrewDetailView() {
    alive_->store(false);
    *imageToken_ = false;
}

void HomebrewDetailView::onContentAvailable() {
    progressTrack->setBackgroundColor(style::barTrack());
    progressFill->setBackgroundColor(ThemeManager::instance().getAccentColor());

    if (iconFrame) {
        iconFrame->setBackgroundColor(style::cardBg());
        iconFrame->setBorderThickness(1.0f);
        iconFrame->setBorderColor(style::cardBorder());
        iconFrame->setShadowType(brls::ShadowType::GENERIC);
        iconFrame->setShadowVisibility(true);
    }

    hb::loadImage(icon, pkg_.icon_url, imageToken_, true);
    if (!pkg_.screen_url.empty() && screenshotFrame) {
        screenshotFrame->setVisibility(brls::Visibility::VISIBLE);
        screenshotFrame->setBorderThickness(1.0f);
        screenshotFrame->setBorderColor(style::cardBorder());
        hb::loadImage(screenshot, pkg_.screen_url, imageToken_, true);
        const std::string scrUrl = pkg_.screen_url;
        screenshotFrame->registerClickAction([scrUrl](brls::View*) {
            hb::openScreenshot(scrUrl);
            return true;
        });
        screenshotFrame->setCustomNavigationRoute(brls::FocusDirection::LEFT, primaryButton);
        screenshotFrame->setCustomNavigationRoute(brls::FocusDirection::UP, scroll);
    }
    fillTexts();
    refreshState();

    primaryButton->registerClickAction([this](brls::View*) {
        onPrimary();
        return true;
    });
    secondaryButton->registerClickAction([this](brls::View*) {
        onRemove();
        return true;
    });
    sysmoduleButton->registerClickAction([this](brls::View*) {
        toggleModules();
        return true;
    });
    sysmoduleButton->setCustomNavigationRoute(brls::FocusDirection::RIGHT, scroll);

    // The text column scrolls with up / down once it has focus.
    scroll->setFocusable(true);
    scroll->setHideHighlight(true);
    auto scrollBy = [this](float dy) {
        float maxOffset = 0.f;
        if (!scroll->getChildren().empty()) maxOffset = scroll->getChildren().front()->getHeight() - scroll->getHeight();
        const float next = std::clamp(scroll->getContentOffsetY() + dy, 0.f, std::max(0.f, maxOffset));
        scroll->setContentOffsetY(next, true);
    };
    scroll->registerAction("", brls::ControllerButton::BUTTON_DOWN, [scrollBy](brls::View*) {
        scrollBy(120.f);
        return true;
    }, true, true);
    scroll->registerAction("", brls::ControllerButton::BUTTON_UP, [scrollBy](brls::View*) {
        scrollBy(-120.f);
        return true;
    }, true, true);
    scroll->setCustomNavigationRoute(brls::FocusDirection::LEFT, primaryButton);
    if (screenshotFrame && screenshotFrame->getVisibility() == brls::Visibility::VISIBLE) {
        scroll->setCustomNavigationRoute(brls::FocusDirection::DOWN, screenshotFrame);
    }
    primaryButton->setCustomNavigationRoute(brls::FocusDirection::RIGHT, scroll);
    secondaryButton->setCustomNavigationRoute(brls::FocusDirection::RIGHT, scroll);

    // B while installing cancels; otherwise it goes back.
    registerAction("brls/hints/back"_i18n, brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        if (busy_ && cancel_ && !cancel_->load()) {
            cancel_->store(true);
            progressLabel->setText("app/homebrew/cancelling"_i18n);
            return true;
        }
        brls::Application::popActivity();
        return true;
    });
}

void HomebrewDetailView::fillTexts() {
    titleLabel->setText(pkg_.title);
    authorLabel->setText(pkg_.author);

    chipsBox->clearViews();
    auto addChip = [this](const std::string& text, ChipTone tone) {
        chipsBox->addView(makeStatusChip(text, tone, chipsBox->getChildren().empty() ? 0.0f : 8.0f));
    };
    if (pkg_.kinds & homebrew::KindApp) addChip("app/homebrew/kind_app"_i18n, ChipTone::Neutral);
    if (pkg_.kinds & homebrew::KindOverlay) addChip("app/homebrew/kind_overlay"_i18n, ChipTone::Neutral);
    if (pkg_.kinds & homebrew::KindSysmodule) addChip("app/homebrew/kind_sysmodule"_i18n, ChipTone::Neutral);
    if (homebrew::isNew(pkg_, hb::today())) addChip("app/homebrew/badge_new"_i18n, ChipTone::Accent);

    // 2-column caption-over-value grid, matching GameDetailView
    struct FactItem { std::string caption, value; bool wide; };
    std::vector<FactItem> facts;
    auto pushFact = [&facts](const std::string& caption, const std::string& value, bool wide = false) {
        if (!value.empty()) facts.push_back({caption, value, wide});
    };

    const auto units = sizeUnits();
    pushFact("app/homebrew/fact_version"_i18n, pkg_.version);
    pushFact("app/homebrew/fact_updated"_i18n, homebrew::displayDate(pkg_.updated, brls::Application::getLocale()));
    pushFact("app/homebrew/fact_size"_i18n, homebrew::formatSize(pkg_.download_bytes, units));
    pushFact("app/homebrew/fact_unpacked"_i18n, homebrew::formatSize(pkg_.extracted_bytes, units));
    pushFact("app/homebrew/fact_source"_i18n,
             pkg_.source == homebrew::Source::Gitlab ? "GitLab"
             : (pkg_.source == homebrew::Source::Github ? "GitHub" : "Homebrew App Store"));
    if (pkg_.downloads > 0) pushFact("app/homebrew/fact_downloads"_i18n, std::to_string(pkg_.downloads));
    if (homebrew::isKnownLicense(pkg_.license)) pushFact("app/homebrew/fact_license"_i18n, pkg_.license);
    if (!pkg_.depends.empty()) {
        std::string deps;
        for (const auto& d : pkg_.depends) deps += (deps.empty() ? "" : ", ") + d;
        pushFact("app/homebrew/fact_requires"_i18n, deps, deps.size() > 36);
    }

    factsBox->clearViews();
    if (facts.empty()) {
        factsBox->setVisibility(brls::Visibility::GONE);
    } else {
        factsBox->setVisibility(brls::Visibility::VISIBLE);
        factsBox->setBackgroundColor(style::cardBg());
        factsBox->setBorderThickness(1.0f);
        factsBox->setBorderColor(style::cardBorder());

        brls::Box* row = nullptr;
        int inRow = 2;
        for (const auto& f : facts) {
            if (inRow >= 2 || f.wide) {
                inRow = 0;
                row = new brls::Box(brls::Axis::ROW);
                row->setWidthPercentage(100.0f);
                row->setMarginBottom(12.0f);
                factsBox->addView(row);
            }
            auto* cell = new brls::Box(brls::Axis::COLUMN);
            cell->setWidthPercentage(f.wide ? 100.0f : 50.0f);
            inRow += f.wide ? 2 : 1;
            cell->setPaddingRight(16.0f);

            auto* cap = new brls::Label();
            cap->setText(f.caption);
            cap->setFontSize(style::kFontCaption);
            cap->setTextColor(style::textSecondary());
            cap->setSingleLine(true);
            cell->addView(cap);

            auto* val = new brls::Label();
            val->setText(f.value);
            val->setFontSize(style::kFontBody + 1.0f);
            val->setTextColor(style::textPrimary());
            val->setMarginTop(3.0f);
            val->setMaxLines(f.wide ? 0 : 2);
            val->setAutoAnimate(false);
            cell->addView(val);
            row->addView(cell);
        }
    }

    const std::string desc = homebrew::displayDescription(pkg_, brls::Application::getLocale());
    descLabel->setText(desc);
    descLabel->setVisibility(desc.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    detailsLabel->setText(pkg_.details);
    detailsLabel->setVisibility(pkg_.details.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    changelogTitle->setText("app/homebrew/changelog"_i18n);
    std::string log = homebrew::plainText(pkg_.changelog);
    if (log.size() > 3000) log = log.substr(0, 3000) + "…";
    changelogLabel->setText(log);
    const auto vis = log.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE;
    changelogTitle->setVisibility(vis);
    changelogLabel->setVisibility(vis);
}

void HomebrewDetailView::refreshState() {
    auto& cat = homebrew::Catalog::instance();
    const homebrew::Installed in = cat.installed(pkg_.name);
    const homebrew::Status st = homebrew::statusFor(pkg_, in);

    std::string status;
    ChipTone tone = ChipTone::Neutral;
    std::string primary;
    bool canRemove = false;
    if (st == homebrew::Status::NotInstalled) {
        status = "app/homebrew/status_not_installed"_i18n;
        tone = ChipTone::Neutral;
        primary = "app/homebrew/btn_install"_i18n;
    } else if (in.untracked && st != homebrew::Status::UpdateAvailable) {
        status = "app/homebrew/status_untracked"_i18n;
        tone = ChipTone::Ok;
        primary = "app/homebrew/btn_reinstall"_i18n;
    } else if (st == homebrew::Status::UpdateAvailable) {
        status = in.version.empty() ? brls::getStr("app/homebrew/status_update_unknown", pkg_.version)
                                    : brls::getStr("app/homebrew/status_update", in.version, pkg_.version);
        tone = ChipTone::Warn;
        primary = "app/homebrew/btn_update"_i18n;
        canRemove = !in.untracked;
    } else {
        status = brls::getStr("app/homebrew/status_installed", in.version);
        tone = ChipTone::Ok;
        primary = "app/homebrew/btn_reinstall"_i18n;
        canRemove = !in.untracked;
    }

    if (statusHolder) {
        statusHolder->clearViews();
        statusHolder->addView(makeStatusChip(status, tone));
    }
    if (libraryReplace_) {
        canRemove = false;
        const bool available = homebrew::libraryCanApplyStorePackage(pkg_, in);
        const bool update = homebrew::libraryStatus(&pkg_, in) == homebrew::LibraryStatus::Update;
        primary = update ? "app/homebrew/btn_update"_i18n : "app/homebrew/btn_apply_store_release"_i18n;
        primaryButton->setState(available ? brls::ButtonState::ENABLED : brls::ButtonState::DISABLED);
    }
    const auto libraryState = homebrew::libraryStatus(&pkg_, in);
    if (in.catalog_target_conflict || (libraryReplace_ && (libraryState == homebrew::LibraryStatus::Current ||
            libraryState == homebrew::LibraryStatus::CatalogOlder))) {
        primaryButton->setVisibility(brls::Visibility::GONE);
    } else {
        primaryButton->setVisibility(brls::Visibility::VISIBLE);
    }
    primaryButton->setText(primary);
    secondaryButton->setText("app/homebrew/btn_remove"_i18n);
    secondaryButton->setVisibility(canRemove ? brls::Visibility::VISIBLE : brls::Visibility::GONE);

    const std::vector<std::string> mods = in.present ? controllableModules() : std::vector<std::string>{};
    if (!mods.empty() && !busy_) {
        bool running = false;
        for (const auto& t : mods) running = running || hb::sysmoduleRunning(t);
        sysmoduleButton->setText(running ? "app/homebrew/sysmodule_stop"_i18n : "app/homebrew/sysmodule_start"_i18n);
        sysmoduleButton->setVisibility(brls::Visibility::VISIBLE);
    } else {
        sysmoduleButton->setVisibility(brls::Visibility::GONE);
    }
}

std::vector<std::string> HomebrewDetailView::controllableModules(const std::vector<std::string>& names) const {
    std::vector<std::string> out;
    if (!hb::canControlSysmodules()) return out;
    std::vector<std::string> tids;
    auto& cat = homebrew::Catalog::instance();
    for (const auto& name : names.empty() ? std::vector<std::string>{pkg_.name} : names) {
        const homebrew::Installed in = cat.installed(name);
        std::vector<homebrew::ManifestEntry> files = in.manifest;
        homebrew::Package p;
        if (files.empty() && cat.find(name, p)) files = p.files;
        for (const auto& t : homebrew::sysmoduleTids(files)) tids.push_back(t);
    }
    if (tids.empty()) return out;
    for (const auto& m : homebrew::scanSysmodules(hb::sdRoot(), nullptr))
        if (!m.requires_reboot && std::find(tids.begin(), tids.end(), m.tid) != tids.end()) out.push_back(m.tid);
    return out;
}

void HomebrewDetailView::toggleModules() {
    const auto mods = controllableModules();
    if (mods.empty()) return;
    bool running = false;
    for (const auto& t : mods) running = running || hb::sysmoduleRunning(t);
    bool ok = true;
    for (const auto& t : mods) {
        std::string err;
        ok = (running ? hb::stopSysmodule(t, err) : hb::startSysmodule(t, err)) && ok;
    }
    brls::Application::notify(ok ? brls::getStr(running ? "app/homebrew/sysmodule_stopped_fmt"
                                                        : "app/homebrew/sysmodule_started_fmt", pkg_.title)
                                 : brls::getStr("app/homebrew/sysmodule_failed_fmt", pkg_.title));
    auto alive = alive_;
    brls::sync([this, alive]() {
        if (alive->load()) refreshState();
    });
}

void HomebrewDetailView::offerStartModules(const std::vector<std::string>& names, const std::string& titles) {
    std::vector<std::string> mods;
    for (const auto& t : controllableModules(names))
        if (!hb::sysmoduleRunning(t)) mods.push_back(t);
    if (mods.empty()) {
        if (controllableModules(names).empty())
            brls::Application::notify(brls::getStr("app/homebrew/sysmodule_reboot", titles));
        return;
    }
    auto* dialog = new brls::Dialog(brls::getStr("app/homebrew/sysmodule_start_now", titles));
    auto alive = alive_;
    dialog->addButton("app/homebrew/sysmodule_start"_i18n, [this, alive, mods, titles]() {
        if (!alive->load()) return;
        bool ok = true;
        for (const auto& t : mods) {
            std::string err;
            ok = hb::startSysmodule(t, err) && ok;
        }
        brls::Application::notify(brls::getStr(ok ? "app/homebrew/sysmodule_started_fmt" : "app/homebrew/sysmodule_failed_fmt",
                                               titles));
        refreshState();
    });
    dialog->addButton("app/homebrew/later"_i18n, []() {});
    dialog->setCancelable(true);
    dialog->open();
}

void HomebrewDetailView::onPrimary() {
    if (busy_) return;
    hb::haptic(2);
    if (libraryReplace_) {
        auto& cat = homebrew::Catalog::instance();
        cat.rescanInstalled();
        const auto local = cat.installed(pkg_.name);
        if (homebrew::libraryStatus(&pkg_, local) == homebrew::LibraryStatus::Current ||
            !homebrew::libraryCanApplyStorePackage(pkg_, local)) {
            refreshState();
            return;
        }
        auto* dialog = new brls::Dialog(brls::getStr("app/homebrew/confirm_store_release",
                                                   pkg_.title, pkg_.version));
        auto alive = alive_;
        dialog->addButton("app/homebrew/btn_apply_store_release"_i18n, [this, alive]() {
            if (alive->load() && !busy_) runInstall({pkg_});
        });
        dialog->setCancelable(true);
        dialog->open();
        return;
    }
    std::vector<homebrew::Package> deps = homebrew::missingDependencies(pkg_, homebrew::Catalog::instance());
    if (deps.empty()) {
        runInstall({pkg_});
        return;
    }
    std::string names;
    for (const auto& d : deps) names += (names.empty() ? "" : ", ") + d.title;
    auto* dialog = new brls::Dialog(brls::getStr("app/homebrew/deps_title", pkg_.title, names));
    auto alive = alive_;
    dialog->addButton("app/homebrew/deps_install_all"_i18n, [this, alive, deps]() {
        if (!alive->load()) return;
        std::vector<homebrew::Package> chain = deps;
        chain.push_back(pkg_);
        runInstall(chain);
    });
    dialog->addButton("app/homebrew/deps_only_this"_i18n, [this, alive]() {
        if (alive->load()) runInstall({pkg_});
    });
    dialog->setCancelable(true);
    dialog->open();
}

void HomebrewDetailView::runInstall(std::vector<homebrew::Package> chain) {
    busy_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    progressBox->setVisibility(brls::Visibility::VISIBLE);
    primaryButton->setState(brls::ButtonState::DISABLED);
    secondaryButton->setVisibility(brls::Visibility::GONE);
    progressLabel->setText("app/homebrew/stage_prepare"_i18n);
    progressFill->setWidthPercentage(0.f);

    auto alive = alive_;
    auto cancel = cancel_;
    const std::string mainTitle = pkg_.title;
    const bool wasInstalled = homebrew::Catalog::instance().installed(pkg_.name).present;
    brls::async([this, alive, cancel, chain, mainTitle, wasInstalled, onInstalled = onInstalled_, replace = libraryReplace_]() {
        homebrew::InstallResult last;
        std::vector<std::string> modNames;
        std::string modTitles;
        for (size_t i = 0; i < chain.size(); ++i) {
            const homebrew::Package& p = chain[i];
            const std::string prefix = chain.size() > 1 ? brls::getStr("app/homebrew/installing_n", p.title,
                                                                       std::to_string(i + 1), std::to_string(chain.size())) + "  "
                                                        : "";
            auto lastSent = std::make_shared<std::pair<int, int>>(-1, -1);
            last = homebrew::Installer::instance().install(
                p, homebrew::Catalog::instance().installed(p.name),
                [this, alive, prefix, lastSent](const homebrew::InstallProgress& pr) {
                    const std::pair<int, int> now{static_cast<int>(pr.stage), static_cast<int>(pr.fraction * 100.f)};
                    if (now == *lastSent) return;
                    *lastSent = now;
                    brls::sync([this, alive, prefix, pr]() {
                        if (alive->load()) showProgress(pr, prefix);
                    });
                },
                cancel, replace);
            if (!last.ok) {
                util::logLine("homebrew: install failed " + p.name + " " + p.version + ": " + last.message);
                break;
            }
            util::logLine("homebrew: install complete " + p.name + " " + p.version);
            if (p.kinds & homebrew::KindSysmodule) {
                modNames.push_back(p.name);
                modTitles += (modTitles.empty() ? "" : ", ") + p.title;
            }
        }
        homebrew::Catalog::instance().rescanInstalled();
        const bool sysmodule = !modNames.empty();
        brls::sync([this, alive, last, mainTitle, wasInstalled, sysmodule, modNames, modTitles, onInstalled]() {
            hb::packagesChanged();
            if (last.ok) {
                if (onInstalled) onInstalled();
                brls::Application::notify(brls::getStr(wasInstalled ? "app/homebrew/done_update" : "app/homebrew/done_install", mainTitle));
            } else {
                brls::Application::notify(homebrewErrorText(last.error));
            }
            if (alive->load()) {
                finish();
                if (last.ok && sysmodule) offerStartModules(modNames, modTitles);
            } else if (last.ok && sysmodule) {
                brls::Application::notify(brls::getStr("app/homebrew/sysmodule_reboot", modTitles));
            }
        });
    });
}

void HomebrewDetailView::showProgress(const homebrew::InstallProgress& p, const std::string& prefix) {
    if (cancel_ && cancel_->load()) return;
    progressLabel->setText(prefix + stageText(p));
    progressFill->setWidthPercentage(std::clamp(p.fraction, 0.f, 1.f) * 100.f);
}

void HomebrewDetailView::finish() {
    busy_ = false;
    progressBox->setVisibility(brls::Visibility::GONE);
    primaryButton->setState(brls::ButtonState::ENABLED);
    refreshState();
    if (primaryButton->getVisibility() == brls::Visibility::VISIBLE)
        brls::Application::giveFocus(primaryButton);
}

void HomebrewDetailView::onRemove() {
    if (busy_) return;
    const homebrew::Installed in = homebrew::Catalog::instance().installed(pkg_.name);
    auto* dialog = new brls::Dialog(brls::getStr("app/homebrew/remove_title", pkg_.title));
    auto alive = alive_;
    auto run = [this, alive](bool keepSettings) {
        if (!alive->load()) return;
        busy_ = true;
        progressBox->setVisibility(brls::Visibility::VISIBLE);
        progressLabel->setText("app/homebrew/stage_remove"_i18n);
        progressFill->setWidthPercentage(0.f);
        const std::string name = pkg_.name, title = pkg_.title;
        brls::async([this, alive, name, title, keepSettings]() {
            const homebrew::InstallResult r = homebrew::Installer::instance().uninstall(name, keepSettings, nullptr);
            homebrew::Catalog::instance().rescanInstalled();
            brls::sync([this, alive, r, title]() {
                hb::packagesChanged();
                brls::Application::notify(r.ok ? brls::getStr("app/homebrew/done_remove", title) : homebrewErrorText(r.error));
                if (alive->load()) finish();
            });
        });
    };
    if (hasSettings(in)) {
        dialog->addButton("app/homebrew/remove_keep"_i18n, [run]() { run(true); });
        dialog->addButton("app/homebrew/remove_all"_i18n, [run]() { run(false); });
    } else {
        dialog->addButton("app/homebrew/btn_remove"_i18n, [run]() { run(false); });
    }
    dialog->setCancelable(true);
    dialog->open();
}

}  // namespace ui
