#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace ui {

inline constexpr int kDownloadsAutoExpandMaxItems = 12;

struct DownloadsDisplayRow {
    enum class Kind { GroupHeader, Component } kind = Kind::GroupHeader;
    size_t groupIndex = 0;
    size_t itemIndex = 0;
    std::string stableKey;
};

struct DownloadsGroupLayoutInput {
    std::string group_id;
    bool is_expanded = false;
    std::vector<size_t> item_indices;
};

inline bool shouldAutoExpandDownloadGroup(bool has_active, bool has_failed, int total_count) {
    return (has_active || has_failed) && total_count <= kDownloadsAutoExpandMaxItems;
}

template <typename ItemTopicFn>
inline std::vector<DownloadsDisplayRow> buildDownloadsDisplayRows(
    const std::vector<DownloadsGroupLayoutInput>& groups,
    ItemTopicFn&& topicIdForQueueIdx) {
    std::vector<DownloadsDisplayRow> rows;
    rows.reserve(groups.size());
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        rows.push_back(DownloadsDisplayRow{
            DownloadsDisplayRow::Kind::GroupHeader,
            gi,
            0,
            "G:" + g.group_id,
        });
        if (g.is_expanded && g.item_indices.size() > 1) {
            for (size_t qidx : g.item_indices) {
                std::string topicId = topicIdForQueueIdx(qidx);
                if (topicId.empty()) continue;
                rows.push_back(DownloadsDisplayRow{
                    DownloadsDisplayRow::Kind::Component,
                    gi,
                    qidx,
                    "C:" + topicId,
                });
            }
        }
    }
    return rows;
}

} // namespace ui
