#pragma once

#include <borealis.hpp>
#include <atomic>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "../catalog/retro_emulator_manager.h"
#include "../catalog/retro_readiness.h"

namespace ui {

class HubSidebarPanel;
class HubSidebarRow;

enum class EmulatorGroup {
    Tico = 0,
    Standalone = 1,
    SystemFiles = 2,
    Other = 3
};

class RetroEmulatorsView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("retro_emulators_view.xml");

    explicit RetroEmulatorsView(EmulatorGroup initialGroup = EmulatorGroup::Tico);
    ~RetroEmulatorsView() override;
    void onContentAvailable() override;

    void rebuildAll();
    void refreshManifestOnline();

private:
    void buildSidebar();
    void rebuildRightList();
    void selectGroup(EmulatorGroup g);
    void updateNavigationRoutes();
    void returnFocusToSidebar();

    brls::Box* buildPackageRow(const catalog::EmulatorPackage& pkg);
    brls::Box* buildSystemFileRow(const catalog::SystemFileCheck& f);
    brls::Box* buildActionRow(const std::string& text, const std::string& detail);
    void installSequence(std::vector<std::string> package_ids, size_t index);

    EmulatorGroup activeGroup_ = EmulatorGroup::Tico;
    std::shared_ptr<std::atomic<bool>> alive_flag_;
    std::string lastFocusedPkgId_;

    HubSidebarPanel* sidebarPanel_ = nullptr;
    std::unordered_map<int, HubSidebarRow*> groupRows_;
    std::vector<HubSidebarRow*> sidebarOrder_;
    std::vector<brls::Box*> rightRows_;

    BRLS_BIND(brls::Label, titleLabel, "titleLabel");
    BRLS_BIND(brls::Label, statsHint, "statsHint");
    BRLS_BIND(brls::Box, bodyRow, "bodyRow");
    BRLS_BIND(brls::Box, leftSlot, "leftSlot");
    BRLS_BIND(brls::ScrollingFrame, scroll, "scroll");
    BRLS_BIND(brls::Box, listBox, "listBox");
};

} // namespace ui
