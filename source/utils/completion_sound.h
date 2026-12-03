#pragma once

namespace util {

// Plays a short soft chime on a background worker thread when a download/install completes.
// Respects ConfigManager::getDownloadCompleteSound() unless ignoreConfig is true (settings test).
void playDownloadCompleteSound(bool ignoreConfig = false);

// Stops the background audio worker cleanly on application exit.
void shutdownCompletionSound();

} // namespace util
