#pragma once

#include <optional>
#include <string>
#include <vector>
#include "../GameData.hpp"
#include "game_stats_manager.h"

namespace catalog {
namespace retro {

// Returns true for non-game uploads mistakenly placed in retro sections
// (PC emulators, BIOS packs, flashcart firmware, game encyclopedias/magazines).
bool isRetroNoiseRelease(const Game& g);

// Returns true for multi-game packs, romsets, anthologies, No-Intro/GoodSet dumps,
// and multi-game torrent bundles (while avoiding false positives on "+ DLC/Patch").
bool isRetroCompilation(const Game& g);

// Computes a canonical grouping key so duplicate releases of the same game
// (different regions, translators, voiceovers, or hacks) merge into one entry.
std::string canonicalRetroGroupKey(const std::string& rawTitle);

// Classifies a standalone v1 release into a RetroVariant (kind, region, lang, voice, author, format).
RetroVariant classifyReleaseAsVariant(const Game& g);

// Normalizes a console's game list (drops noise, separates compilations vs standalone,
// merges v1 duplicates into variants, and ensures consistent content_type/languages/sort_key).
void normalizeLegacyRetroGames(const std::string& console_id, std::vector<Game>& games);

// Returns a deterministic, collision-free install manifest key for a specific variant.
std::string variantInstallKey(const Game& g, const RetroVariant& v);

// Chooses the best default variant for the user's UI locale
// (locale-matched translation > best live original > any live non-hack > hack).
size_t pickDefaultVariantIndex(const Game& g, const std::string& uiLocale);

// Aggregates torrent stats across all variants of a game:
// max seeds, corresponding/max leeches, sum of downloads by unique topic_id, latest timestamp.
std::optional<GameStats> aggregateRetroGameStats(const Game& g);

bool hasHackVariant(const Game& g);
bool hasRussianVariant(const Game& g);

// Constructs a single-release Game object for queuing a specific RetroVariant download.
Game buildGameForVariant(const Game& base, const RetroVariant& v, const std::string& console_id);

} // namespace retro
} // namespace catalog
