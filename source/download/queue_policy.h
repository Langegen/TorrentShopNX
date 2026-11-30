#pragma once

namespace download {

inline bool shouldStartNextDownload(bool has_active,
                                    bool has_queued,
                                    bool has_paused,
                                    bool has_resume_requested) {
    return !has_active && (has_resume_requested || (has_queued && !has_paused));
}

} // namespace download
