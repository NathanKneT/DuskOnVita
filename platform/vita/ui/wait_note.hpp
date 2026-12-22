#pragma once
// The line at the bottom of the picture while the shaders of a place met for the first time compile
// (gfx_gxm/gxm_backend.cpp note_long_wait): the game stands still for up to 25 seconds then, once per
// place. SDK-free.
#include "ui/startup_canvas.hpp"

#include <cstdio>

namespace twv::ui {
inline void draw_wait_note(const Canvas& c, unsigned shaders) {
    char text[64];
    std::snprintf(text, sizeof text, "Preparing graphics (first visit only)... %u", shaders);
    // Half the size at 480x272, which the display doubles: the line is about 530 pixels wide at 2.
    const int scale = c.width < 640 ? 1 : 2, margin = 4 * scale;
    const int height = FontRows * scale + 2 * margin;
    fill_rect(c, 0, c.height - height, c.width, height, palette::Background);
    draw_centered(c, c.height - height + margin, scale, palette::Text, text);
}
} // namespace twv::ui
