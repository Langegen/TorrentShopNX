#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include "../GameData.hpp"

namespace ui {

class RetroVariantPickerDialog {
public:
    static void open(const Game& game,
                     const std::string& consoleId,
                     size_t selectedIndex,
                     std::function<void(size_t)> onSelected);
};

} // namespace ui
