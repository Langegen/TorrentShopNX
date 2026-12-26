#pragma once

#include <borealis.hpp>
#include <atomic>
#include <memory>
#include "../GameData.hpp"
#include "../download/download_manager.h"
#include "downloads_layout_helper.hpp"

namespace ui {

class DownloadCell : public brls::RecyclerCell {
public:
    DownloadCell();
    ~DownloadCell();
    std::shared_ptr<bool> imageToken;
    std::string loadedCoverUrl;
    bool focusSubscribed = false;
    static DownloadCell* create();

    void clearRegisteredActions() {
        while (!this->getActions().empty()) {
            this->unregisterAction(this->getActions().front()->getIdentifier());
        }
    }

    brls::View* getDefaultFocus() override;
    brls::View* getNextFocus(brls::FocusDirection direction, brls::View* currentView) override;

    BRLS_BIND(brls::Box, headerBox, "headerBox");
    BRLS_BIND(brls::Image, cover, "cover");
    BRLS_BIND(brls::Label, title, "title");
    BRLS_BIND(brls::Label, countBadge, "countBadge");
    BRLS_BIND(brls::Label, modeText, "modeText");
    BRLS_BIND(brls::Box, progressBar, "progressBar");
    BRLS_BIND(brls::Box, progressBarBg, "progressBarBg");
    BRLS_BIND(brls::Label, progressText, "progressText");
    BRLS_BIND(brls::Box, installBar, "installBar");
    BRLS_BIND(brls::Box, installBarBg, "installBarBg");
    BRLS_BIND(brls::Label, installText, "installText");
    BRLS_BIND(brls::Label, statsText, "statsText");
    BRLS_BIND(brls::Label, elapsedText, "elapsedText");
    BRLS_BIND(brls::Label, peersText, "peersText");
    BRLS_BIND(brls::Label, expandHint, "expandHint");
    BRLS_BIND(brls::Label, statusText, "statusText");
    BRLS_BIND(brls::Box, installProgressRow, "installProgressRow");
    BRLS_BIND(brls::Box, sdkWarningBox, "sdkWarningBox");
    BRLS_BIND(brls::Label, sdkConsoleLabel, "sdkConsoleLabel");
    BRLS_BIND(brls::Label, sdkGameLabel, "sdkGameLabel");
};

class DownloadComponentCell : public brls::RecyclerCell {
public:
    DownloadComponentCell();
    ~DownloadComponentCell() override = default;
    static DownloadComponentCell* create();

    bool focusSubscribed = false;

    void clearRowActions();

    brls::View* getDefaultFocus() override;
    brls::View* getNextFocus(brls::FocusDirection direction, brls::View* currentView) override;

    brls::Box* rowBox = nullptr;
    brls::Box* badgeBox = nullptr;
    brls::Label* badgeLabel = nullptr;
    brls::Label* nameLabel = nullptr;
    brls::Box* sdkPill = nullptr;
    brls::Label* sdkPillLabel = nullptr;
    brls::Box* summaryRow = nullptr;
    brls::Label* summaryTxt = nullptr;
    brls::Box* dlRow = nullptr;
    brls::Label* dlLbl = nullptr;
    brls::Box* dlBarBg = nullptr;
    brls::Box* dlBar = nullptr;
    brls::Label* dlTxt = nullptr;
    brls::Box* instRow = nullptr;
    brls::Label* instLbl = nullptr;
    brls::Box* instBarBg = nullptr;
    brls::Box* instBar = nullptr;
    brls::Label* instTxt = nullptr;
    brls::Label* compStatusLabel = nullptr;
    brls::Label* compTimeLabel = nullptr;
    brls::Label* compModeLabel = nullptr;
};

struct DownloadGroup {
    std::string group_id;
    std::string title;
    std::string cover_url;
    std::vector<size_t> item_indices;
    bool is_expanded = false;
    bool has_manual_toggle = false;

    unsigned long long dl_written = 0;
    unsigned long long dl_total = 0;
    unsigned long long inst_written = 0;
    unsigned long long inst_total = 0;
    float dl_speed_kbps = 0.0f;
    float inst_speed_kbps = 0.0f;
    std::chrono::steady_clock::time_point start_time{};
    std::chrono::steady_clock::time_point finish_time{};
    int64_t elapsed_seconds = 0;
    int seeds = 0;
    int peers = 0;
    int known_peers = 0;
    int dht = 0;

    int completed_count = 0;
    int total_count = 0;
    int failed_item_idx = -1;
    int active_item_idx = -1;
    download::DownloadState state = download::DownloadState::Queued;
    std::string failed_name;
    std::string failed_error;
    bool has_port_install = false;
    std::string retro_console_id;
    std::string retro_result_key;
    int64_t queue_seq = 0;        // smallest queue position of its waiting items
    bool slow_skipped = false;    // moved to the end of the queue as too slow
    bool paused_by_battery = false;
    int install_mode = -1;        // 0: staged/resumable, 1: streaming install
    bool mixed_install_modes = false;
};

class DownloadsView : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("downloads_view.xml");

    DownloadsView();
    ~DownloadsView() override;
    void onContentAvailable() override;
    void willAppear(bool resetState) override;
    void willDisappear(bool resetState) override;
    void onPause() override;

    BRLS_BIND(brls::RecyclerFrame, recycler, "recycler");
    BRLS_BIND(brls::Box, emptyHolder, "emptyHolder");
    BRLS_BIND(brls::Label, backlightHint, "backlightHint");

    void buildGroups(const std::vector<download::DownloadItem>& queue);
    void rebuildDisplayRows();
    void toggleGroupExpand(size_t groupIndex);
    void updateHeaderCell(DownloadCell* cell, const DownloadGroup& group, const std::vector<download::DownloadItem>& queue, size_t groupIdx);
    void updateComponentCell(DownloadComponentCell* cell, const DownloadGroup& group, const download::DownloadItem& itm, const std::vector<download::DownloadItem>& queue);
    std::vector<DownloadGroup> groups_;
    std::vector<DownloadsDisplayRow> displayRows_;
    std::vector<std::string> lastRowKeys_;
    std::string focusedRowKey_;
    int focusedRow_ = 0;

    static std::string friendlyInstallError(const std::string& raw);

private:
    void toggleBacklight();
    void setEmpty(bool empty);
    void refreshStaticStrings();
    void restoreFocusAfterReload();
    class EmptyState* emptyState_ = nullptr;
    void registerProgressCallback();
    void openCompletedItem(const download::DownloadItem& item);
    std::shared_ptr<const std::string> openingHandoff_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::vector<download::DownloadItem> queueSnapshot_;
    bool isVisible_ = false;

    std::string strDownloadLabel_;
    std::string strInstallLabel_;
    std::string strExpand_;
    std::string strCollapse_;
    std::string strModeResume_;
    std::string strModeStream_;

    class DownloadsDataSource : public brls::RecyclerDataSource {
    public:
        DownloadsDataSource(DownloadsView* parent) : parent_(parent) {}
        
        int numberOfSections(brls::RecyclerFrame* recycler) override { return 1; }
        int numberOfRows(brls::RecyclerFrame* recycler, int section) override;
        brls::RecyclerCell* cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override;
        void didSelectRowAt(brls::RecyclerFrame* recycler, brls::IndexPath index) override;
        float heightForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override;

    private:
        DownloadsView* parent_;
    };
};

} // namespace ui
