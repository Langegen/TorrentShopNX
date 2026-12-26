#include "hbp_receiver.hpp"
#include "hbp_update_handoff.hpp"
#include "../utils/update_journal.h"
#include <borealis/core/thread.hpp>
#include <utility>

namespace download::hbp {
namespace {

// Only the UI thread owns this cache and the pending callbacks. Share a
// single probe across detail and picker, including a negative result.
std::optional<bool> compatible;
std::vector<std::function<void(bool)>> waiting;

bool probeReceiver() {
#ifdef __SWITCH__
    return util::isValidNroFile(receiver) && receiverSupportsHandoff(receiver);
#else
    return false;
#endif
}

} // namespace

bool receiverAvailable() {
    return compatible.value_or(false);
}

void whenReceiverChecked(std::function<void(bool)> callback) {
    if (compatible.has_value()) {
        callback(*compatible);
        return;
    }
    waiting.push_back(std::move(callback));
    if (waiting.size() != 1) return;
    brls::async([] {
        const bool ok = probeReceiver();
        brls::sync([ok] {
            compatible = ok;
            auto callbacks = std::exchange(waiting, {});
            for (auto& done : callbacks) done(ok);
        });
    }, false);
}

void checkHandoffForOpen(std::string token, std::function<void(OpenResult)> callback) {
    brls::async([token = std::move(token), callback = std::move(callback)] {
        const auto result = !requestWaiting(token) ? OpenResult::MissingRequest
                           : probeReceiver() ? OpenResult::Ready : OpenResult::Manual;
        brls::sync([result, callback] {
            if (result != OpenResult::MissingRequest)
                compatible = result == OpenResult::Ready;
            callback(result);
        });
    }, false);
}

} // namespace download::hbp
