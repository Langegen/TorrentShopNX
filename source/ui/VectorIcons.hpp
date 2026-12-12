#pragma once

#include <nanovg.h>
#include <string>

namespace ui {

// Draws a crisp vector icon centered at (cx, cy) inside a ~36x36 logical box,
// scaled by `scale`. `color` is the primary stroke/fill color, and `cutoutColor`
// is used for negative-space cutouts inside solid shapes.
void drawVectorIcon(NVGcontext* vg,
                    const std::string& id,
                    float cx,
                    float cy,
                    float scale,
                    NVGcolor color,
                    NVGcolor cutoutColor = nvgRGBA(16, 22, 30, 220));

} // namespace ui
