#pragma once

#include <string>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <functional>
#include <mutex>
#include "../GameData.hpp"

namespace catalog {

struct FavoriteTag {
    std::string id;
    std::string displayName;
    bool isPreset = false;
};

class FavoritesManager {
public:
    static constexpr size_t kMaxCustomTags = 20;
    static constexpr int kMaxTagCodepoints = 24;

    static FavoritesManager& instance() {
        static FavoritesManager* inst = new FavoritesManager();
        return *inst;
    }

    void init(const std::string& path);
    bool load();
    bool save();

    bool isFavorite(const std::string& key_or_topic_id) const;
    bool isFavorite(const Game& game) const;

    void addFavorite(const Game& game);
    void addFavorite(const std::string& topic_id);

    void removeFavorite(const std::string& key_or_topic_id);
    void removeFavorite(const Game& game);

    bool toggleFavorite(const Game& game);
    bool toggleFavorite(const std::string& topic_id);

    void syncLegacyFavorites(const std::vector<Game>& catalog_games);

    std::vector<Game> getFavorites() const;
    size_t getFavoritesCount() const;

    // Favorite tags (presets + user-defined custom tags)
    static bool isPresetTagId(const std::string& id);
    static std::string getTagDisplayName(const std::string& id);
    std::vector<FavoriteTag> getAllTags() const;
    std::vector<std::string> getCustomTags() const;
    std::vector<std::string> getTagsForGame(const Game& game) const;
    bool gameHasTag(const Game& game, const std::string& tagId) const;
    void setTagsForGame(const Game& game, const std::vector<std::string>& tagIds);
    bool createCustomTag(const std::string& rawName, std::string* outId = nullptr);
    bool deleteCustomTag(const std::string& tagId);
    std::unordered_map<std::string, int> getTagUsageCounts() const;

private:
    FavoritesManager() = default;

    std::string getGameKey(const Game& g) const;
    bool isValidTagIdLocked(const std::string& id) const;

    mutable std::recursive_mutex mutex_;
    std::string filepath_;
    std::vector<Game> favorite_games_;
    std::unordered_set<std::string> legacy_topic_ids_;
    std::vector<std::string> custom_tags_;
    std::unordered_map<std::string, std::vector<std::string>> game_tags_;
};

} // namespace catalog

namespace ui {
void openFavoriteTagsDialog(const Game& game, std::function<void()> onUpdated = nullptr);
} // namespace ui
