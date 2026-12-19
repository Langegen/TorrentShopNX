#include "FavoritesManager.hpp"
#include "MultiSelectDialog.hpp"
#include "VirtualKeyboard.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <borealis/extern/nlohmann/json.hpp>
#include "../utils/atomic_file.h"
#include "../utils/keyboard_layouts.h"
#include "../utils/log.h"
#include "../utils/string_utils.h"

extern std::vector<Game> g_games;

namespace catalog {

namespace {

struct PresetTagDef {
    const char* id;
    const char* i18nKey;
};

constexpr PresetTagDef kPresetTags[] = {
    {"preset:play_first", "app/favorites/tag_play_first"},
    {"preset:backlog",    "app/favorites/tag_backlog"},
    {"preset:coop",       "app/favorites/tag_coop"},
    {"preset:completed",  "app/favorites/tag_completed"},
};

std::string trimWhitespace(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

} // namespace

std::string FavoritesManager::getGameKey(const Game& g) const {
    if (!g.topic_id.empty()) return g.topic_id;
    if (!g.magnet.empty()) return g.magnet;
    return g.title;
}

bool FavoritesManager::isPresetTagId(const std::string& id) {
    for (const auto& p : kPresetTags) {
        if (id == p.id) return true;
    }
    return false;
}

std::string FavoritesManager::getTagDisplayName(const std::string& id) {
    for (const auto& p : kPresetTags) {
        if (id == p.id) {
            return brls::getStr(p.i18nKey);
        }
    }
    return id;
}

bool FavoritesManager::isValidTagIdLocked(const std::string& id) const {
    if (isPresetTagId(id)) return true;
    return std::find(custom_tags_.begin(), custom_tags_.end(), id) != custom_tags_.end();
}

void FavoritesManager::init(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    filepath_ = path;
    load();
}

bool FavoritesManager::load() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    favorite_games_.clear();
    legacy_topic_ids_.clear();
    custom_tags_.clear();
    game_tags_.clear();

    std::ifstream in(util::existingOrBackup(filepath_));
    if (!in.is_open()) {
        util::logLine("favorites: could not open file for reading: " + filepath_);
        return false;
    }
    try {
        nlohmann::json j;
        in >> j;

        auto loadFavoritesArray = [&](const nlohmann::json& arr) {
            for (const auto& item : arr) {
                if (item.is_object()) {
                    Game g = item.get<Game>();
                    if (!getGameKey(g).empty()) {
                        favorite_games_.push_back(g);
                    }
                } else if (item.is_string()) {
                    std::string id = item.get<std::string>();
                    if (!id.empty()) {
                        legacy_topic_ids_.insert(id);
                    }
                }
            }
        };

        if (j.is_array()) {
            loadFavoritesArray(j);
        } else if (j.is_object()) {
            if (j.contains("favorites") && j["favorites"].is_array()) {
                loadFavoritesArray(j["favorites"]);
            }
            if (j.contains("custom_tags") && j["custom_tags"].is_array()) {
                for (const auto& t : j["custom_tags"]) {
                    if (!t.is_string()) continue;
                    std::string name = util::kbd::clampUtf8Codepoints(trimWhitespace(t.get<std::string>()), kMaxTagCodepoints);
                    if (name.empty() || name.rfind("preset:", 0) == 0 || name == "__new_tag__") continue;
                    if (custom_tags_.size() >= kMaxCustomTags) break;
                    std::string low = util::toLowerUtf8(name);
                    bool dup = false;
                    for (const auto& existing : custom_tags_) {
                        if (util::toLowerUtf8(existing) == low) { dup = true; break; }
                    }
                    if (!dup) custom_tags_.push_back(std::move(name));
                }
            }
            if (j.contains("game_tags") && j["game_tags"].is_object()) {
                for (auto it = j["game_tags"].begin(); it != j["game_tags"].end(); ++it) {
                    if (!it.value().is_array()) continue;
                    std::vector<std::string> tags;
                    for (const auto& tagVal : it.value()) {
                        if (!tagVal.is_string()) continue;
                        std::string tid = tagVal.get<std::string>();
                        if (isValidTagIdLocked(tid) &&
                            std::find(tags.begin(), tags.end(), tid) == tags.end()) {
                            tags.push_back(std::move(tid));
                        }
                    }
                    if (!tags.empty()) {
                        game_tags_[it.key()] = std::move(tags);
                    }
                }
            }
        }
        util::logLine("favorites: loaded games_count=" + std::to_string(favorite_games_.size()) +
                      " legacy_count=" + std::to_string(legacy_topic_ids_.size()) +
                      " custom_tags=" + std::to_string(custom_tags_.size()));
    } catch (...) {
        util::logLine("favorites: failed to parse JSON from " + filepath_);
        return false;
    }
    return true;
}

bool FavoritesManager::save() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        nlohmann::json favArr = nlohmann::json::array();
        for (const auto& game : favorite_games_) {
            nlohmann::json jg;
            to_json(jg, game);
            favArr.push_back(jg);
        }
        for (const auto& id : legacy_topic_ids_) {
            favArr.push_back(id);
        }

        nlohmann::json root = nlohmann::json::object();
        root["version"] = 2;
        root["custom_tags"] = custom_tags_;
        nlohmann::json tagsObj = nlohmann::json::object();
        for (const auto& [k, v] : game_tags_) {
            if (!v.empty()) tagsObj[k] = v;
        }
        root["game_tags"] = std::move(tagsObj);
        root["favorites"] = std::move(favArr);

        std::string err;
        if (!util::atomicWriteFile(filepath_, root.dump(4), &err)) {
            util::logLine("favorites: failed to save JSON to " + filepath_ + ": " + err);
            return false;
        }
        util::logLine("favorites: saved successfully");
    } catch (...) {
        util::logLine("favorites: failed to save JSON to " + filepath_);
        return false;
    }
    return true;
}

bool FavoritesManager::isFavorite(const std::string& key_or_topic_id) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (key_or_topic_id.empty()) return false;
    for (const auto& g : favorite_games_) {
        if (getGameKey(g) == key_or_topic_id || g.topic_id == key_or_topic_id || g.magnet == key_or_topic_id) {
            return true;
        }
        for (const auto& v : g.variants) {
            if (!v.topic_id.empty() && v.topic_id == key_or_topic_id) {
                return true;
            }
        }
    }
    return legacy_topic_ids_.count(key_or_topic_id) > 0;
}

bool FavoritesManager::isFavorite(const Game& game) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (isFavorite(getGameKey(game))) return true;
    if (!game.topic_id.empty() && isFavorite(game.topic_id)) return true;
    for (const auto& v : game.variants) {
        if (!v.topic_id.empty() && isFavorite(v.topic_id)) return true;
    }
    return false;
}

void FavoritesManager::addFavorite(const Game& game) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string key = getGameKey(game);
    if (key.empty()) return;
    if (isFavorite(key)) return;

    favorite_games_.push_back(game);
    if (!game.topic_id.empty()) legacy_topic_ids_.erase(game.topic_id);
    save();
}

void FavoritesManager::addFavorite(const std::string& topic_id) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (topic_id.empty()) return;
    auto catalog = getCatalogSnapshot();
    if (catalog) {
        for (const auto& g : *catalog) {
            if (g.topic_id == topic_id || g.magnet == topic_id) {
                addFavorite(g);
                return;
            }
        }
    }
    if (legacy_topic_ids_.insert(topic_id).second) {
        save();
    }
}

void FavoritesManager::removeFavorite(const std::string& key_or_topic_id) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (key_or_topic_id.empty()) return;
    bool erased = false;
    for (auto it = favorite_games_.begin(); it != favorite_games_.end(); ) {
        bool match = (getGameKey(*it) == key_or_topic_id || it->topic_id == key_or_topic_id || it->magnet == key_or_topic_id);
        if (!match) {
            for (const auto& v : it->variants) {
                if (!v.topic_id.empty() && v.topic_id == key_or_topic_id) {
                    match = true;
                    break;
                }
            }
        }
        if (match) {
            game_tags_.erase(getGameKey(*it));
            it = favorite_games_.erase(it);
            erased = true;
        } else {
            ++it;
        }
    }
    game_tags_.erase(key_or_topic_id);
    if (legacy_topic_ids_.erase(key_or_topic_id) > 0) {
        erased = true;
    }
    if (erased) {
        save();
    }
}

void FavoritesManager::removeFavorite(const Game& game) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    removeFavorite(getGameKey(game));
    if (!game.topic_id.empty()) {
        removeFavorite(game.topic_id);
    }
    for (const auto& v : game.variants) {
        if (!v.topic_id.empty()) {
            removeFavorite(v.topic_id);
        }
    }
}

bool FavoritesManager::toggleFavorite(const Game& game) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (isFavorite(game)) {
        removeFavorite(game);
        return false;
    } else {
        addFavorite(game);
        return true;
    }
}

bool FavoritesManager::toggleFavorite(const std::string& topic_id) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (isFavorite(topic_id)) {
        removeFavorite(topic_id);
        return false;
    } else {
        addFavorite(topic_id);
        return true;
    }
}

void FavoritesManager::syncLegacyFavorites(const std::vector<Game>& catalog_games) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (legacy_topic_ids_.empty() || catalog_games.empty()) return;

    bool updated = false;
    for (const auto& g : catalog_games) {
        std::string key = getGameKey(g);
        bool matched = legacy_topic_ids_.count(key) > 0 || (!g.topic_id.empty() && legacy_topic_ids_.count(g.topic_id) > 0);
        if (!matched) {
            for (const auto& v : g.variants) {
                if (!v.topic_id.empty() && legacy_topic_ids_.count(v.topic_id) > 0) {
                    matched = true;
                    break;
                }
            }
        }
        if (matched) {
            if (!isFavorite(g)) {
                favorite_games_.push_back(g);
                updated = true;
            }
            legacy_topic_ids_.erase(key);
            if (!g.topic_id.empty()) legacy_topic_ids_.erase(g.topic_id);
            for (const auto& v : g.variants) {
                if (!v.topic_id.empty()) legacy_topic_ids_.erase(v.topic_id);
            }
        }
    }
    if (updated) {
        save();
    }
}

std::vector<Game> FavoritesManager::getFavorites() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return favorite_games_;
}

size_t FavoritesManager::getFavoritesCount() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return favorite_games_.size();
}

std::vector<FavoriteTag> FavoritesManager::getAllTags() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<FavoriteTag> out;
    out.reserve((sizeof(kPresetTags) / sizeof(kPresetTags[0])) + custom_tags_.size());
    for (const auto& p : kPresetTags) {
        out.push_back({p.id, brls::getStr(p.i18nKey), true});
    }
    for (const auto& c : custom_tags_) {
        out.push_back({c, c, false});
    }
    return out;
}

std::vector<std::string> FavoritesManager::getCustomTags() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return custom_tags_;
}

std::vector<std::string> FavoritesManager::getTagsForGame(const Game& game) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = game_tags_.find(getGameKey(game));
    if (it == game_tags_.end()) return {};
    return it->second;
}

bool FavoritesManager::gameHasTag(const Game& game, const std::string& tagId) const {
    if (tagId.empty()) return true;
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = game_tags_.find(getGameKey(game));
    if (it == game_tags_.end()) return false;
    return std::find(it->second.begin(), it->second.end(), tagId) != it->second.end();
}

void FavoritesManager::setTagsForGame(const Game& game, const std::vector<std::string>& tagIds) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string key = getGameKey(game);
    if (key.empty()) return;

    std::vector<std::string> valid;
    for (const auto& tid : tagIds) {
        if (isValidTagIdLocked(tid) && std::find(valid.begin(), valid.end(), tid) == valid.end()) {
            valid.push_back(tid);
        }
    }

    if (valid.empty()) {
        game_tags_.erase(key);
    } else {
        game_tags_[key] = std::move(valid);
    }
    save();
}

bool FavoritesManager::createCustomTag(const std::string& rawName, std::string* outId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string name = util::kbd::clampUtf8Codepoints(trimWhitespace(rawName), kMaxTagCodepoints);
    if (name.empty() || name.rfind("preset:", 0) == 0 || name == "__new_tag__") {
        return false;
    }

    std::string low = util::toLowerUtf8(name);
    for (const auto& p : kPresetTags) {
        if (util::toLowerUtf8(brls::getStr(p.i18nKey)) == low) {
            if (outId) *outId = p.id;
            return true;
        }
    }
    for (const auto& existing : custom_tags_) {
        if (util::toLowerUtf8(existing) == low) {
            if (outId) *outId = existing;
            return true;
        }
    }

    if (custom_tags_.size() >= kMaxCustomTags) {
        return false;
    }

    custom_tags_.push_back(name);
    if (outId) *outId = name;
    save();
    return true;
}

bool FavoritesManager::deleteCustomTag(const std::string& tagId) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = std::find(custom_tags_.begin(), custom_tags_.end(), tagId);
    if (it == custom_tags_.end()) return false;
    custom_tags_.erase(it);

    for (auto git = game_tags_.begin(); git != game_tags_.end(); ) {
        auto& vec = git->second;
        vec.erase(std::remove(vec.begin(), vec.end(), tagId), vec.end());
        if (vec.empty()) git = game_tags_.erase(git);
        else ++git;
    }
    save();
    return true;
}

std::unordered_map<std::string, int> FavoritesManager::getTagUsageCounts() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::unordered_map<std::string, int> counts;
    for (const auto& g : favorite_games_) {
        auto it = game_tags_.find(getGameKey(g));
        if (it == game_tags_.end()) continue;
        for (const auto& tid : it->second) {
            counts[tid]++;
        }
    }
    return counts;
}

} // namespace catalog

namespace ui {

void openFavoriteTagsDialog(const Game& game, std::function<void()> onUpdated) {
    auto& fm = catalog::FavoritesManager::instance();
    const auto allTags = fm.getAllTags();
    const auto selected = fm.getTagsForGame(game);

    std::vector<MultiSelectItem> items;
    items.reserve(allTags.size() + 1);
    for (const auto& t : allTags) {
        items.push_back({t.id, t.displayName});
    }
    if (fm.getCustomTags().size() < catalog::FavoritesManager::kMaxCustomTags) {
        items.push_back({"__new_tag__", "+ " + "app/favorites/create_tag"_i18n});
    }

    std::string title = cleanTitle(game.title);
    if (title.empty()) title = "app/favorites/action_tags"_i18n;

    MultiSelectDialog::open(
        "app/favorites/tags_dialog_title"_i18n + " — " + title,
        items,
        selected,
        [game, onUpdated](const std::vector<std::string>& chosen) {
            catalog::FavoritesManager::instance().setTagsForGame(game, chosen);
            if (onUpdated) onUpdated();
        },
        /*hasAllOption=*/false,
        /*actionRowId=*/"__new_tag__",
        [game, onUpdated](const std::vector<std::string>& currentSelected) {
            ui::openTextInput(
                [game, currentSelected, onUpdated](std::string rawTag) {
                    std::string createdId;
                    auto& mgr = catalog::FavoritesManager::instance();
                    if (!mgr.createCustomTag(rawTag, &createdId)) {
                        brls::Application::notify("app/favorites/tag_create_failed"_i18n);
                        openFavoriteTagsDialog(game, onUpdated);
                        return;
                    }
                    std::vector<std::string> nextSelected = currentSelected;
                    if (std::find(nextSelected.begin(), nextSelected.end(), createdId) == nextSelected.end()) {
                        nextSelected.push_back(createdId);
                    }
                    mgr.setTagsForGame(game, nextSelected);
                    if (onUpdated) onUpdated();
                    openFavoriteTagsDialog(game, onUpdated);
                },
                "app/favorites/create_tag"_i18n,
                "app/favorites/create_tag_hint"_i18n,
                catalog::FavoritesManager::kMaxTagCodepoints,
                "");
        });
}

} // namespace ui
