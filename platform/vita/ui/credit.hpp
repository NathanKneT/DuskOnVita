#pragma once
// Who made the port, what it is built on and where bugs go: under the settings page's last section
// ("This page", ui/settings_draw.hpp) and on the start-up message screens (ui/startup_layouts.hpp).
// The UI fonts are ASCII only, so the dot between the line's two parts is drawn. SDK-free.
// The version comes from the .cpp that shows a screen (twv_build_version.h is generated for the
// runtime library only): TWV_CREDIT_WHO(TWV_DISPLAY_VERSION).
#include "ui/ui_paint.hpp"

#define TWV_CREDIT_WHO(version) "DuskOnVita " version " by NathanKneT"

namespace twv::ui::credit {
constexpr const char* Who = "DuskOnVita by NathanKneT"; // without a version
constexpr const char* What = "built on Dusklight";
constexpr const char* Url = "github.com/NathanKneT/DuskOnVita";
constexpr const char* Bugs = "Bugs: open an issue there and attach ux0:data/twilight-vita/runtime.jsonl";

// The dot between who and What: its size and the space on each side, in pixels.
constexpr int dot_size(const font::Font& f) { return f.size >= 20 ? 4 : 3; }
constexpr int dot_gap(const font::Font& f) { return f.size / 2; }

inline int line_width(const font::Font& f, const char* who) {
    return text_width(f, who) + 2 * dot_gap(f) + dot_size(f) + text_width(f, What);
}

// "who . What" with its top at `y`; returns the width.
inline int draw_line(const Canvas& c, const font::Font& f, int x, int y, uint32_t color, const char* who) {
    int w = draw_text(c, f, x, y, color, who) + dot_gap(f);
    const int d = dot_size(f), centre = y + f.ascent - f.size * 3 / 10; // the middle of a lower-case letter
    round_rect(c, x + w, centre - d / 2, d, d, d / 2, color);
    w += d + dot_gap(f);
    return w + draw_text(c, f, x + w, y, color, What);
}
} // namespace twv::ui::credit
