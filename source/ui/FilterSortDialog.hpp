#pragma once

#include <borealis.hpp>
#include <functional>
#include <vector>
#include "../catalog/filter_manager.hpp"
#include "../GameData.hpp"

namespace ui {

struct FilterSortDialogOptions {
    int minGenreCount = 5;
    bool showRetroFilters = false;
};

class FilterSortDialog {
public:
    static void show(const catalog::FilterSortState& currentState,
                     const std::vector<Game>& games,
                     std::function<void(const catalog::FilterSortState&)> onApply,
                     std::function<void()> onReset,
                     FilterSortDialogOptions options = {});
};

} // namespace ui
