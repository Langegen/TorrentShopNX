#pragma once

#include <functional>
#include <string>

namespace download::hbp {

// UI thread only. Unknown and unavailable both hide the action. A cached
// answer can call the callback inline; otherwise Borealis delivers it on UI.
bool receiverAvailable();
void whenReceiverChecked(std::function<void(bool)> callback);

enum class OpenResult { MissingRequest, Manual, Ready };

// An explicit Open must also handle a consumed request or a replaced NRO.
void checkHandoffForOpen(std::string token, std::function<void(OpenResult)> callback);

} // namespace download::hbp
