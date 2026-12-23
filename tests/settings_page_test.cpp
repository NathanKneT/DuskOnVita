// Settings page model, drawing, gesture recogniser, vita_settings.json storage and the input
// script's page steps (ui/settings_page.hpp, ui/settings_draw.hpp, ui/settings_gesture.hpp,
// runtime/vita_settings.hpp, runtime/input_script.hpp). With an argument, also writes the drawn page
// as a binary PPM there (for a look at the layout without a Vita).
#include "runtime/input_script.hpp"
#include "runtime/vita_settings.hpp"
#include "ui/settings_draw.hpp"
#include "ui/settings_gesture.hpp"
#include "ui/settings_page.hpp"

#include <algorithm>
#include <cerrno>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace st = twv::ui::settings;
using twv::ui::OpenGestureRecogniser;
using twv::ui::TouchPanel;
using twv::ui::TouchPhase;

// The script's page keys are the page's keys (input_script.hpp cannot include the UI headers).
static_assert(twv::vita::ScriptPageUp == st::KeyUp && twv::vita::ScriptPageDown == st::KeyDown &&
              twv::vita::ScriptPageLeft == st::KeyLeft && twv::vita::ScriptPageRight == st::KeyRight &&
              twv::vita::ScriptPageConfirm == st::KeyConfirm && twv::vita::ScriptPageBack == st::KeyBack &&
              twv::vita::ScriptPageDefault == st::KeyDefault && twv::vita::ScriptPageStart == st::KeyStart &&
              twv::vita::ScriptPageSectionPrev == st::KeySectionPrev &&
              twv::vita::ScriptPageSectionNext == st::KeySectionNext);
static_assert(twv::vita::ScriptPageShot == (1u << 16) && twv::vita::ScriptPageWait == (1u << 17)); // TwvPageShot/Wait

// Every rename and fopen of this program. Bit n of a mask makes the n-th call since `refuse` fail; with
// `renameRemovesFirst` a rename removes the old file before anything else, and an fopen for writing that
// fails has emptied the file, both as in the console's C library.
static unsigned renameMask = 0, openMask = 0;
static bool renameRemovesFirst = false;
static void refuse(unsigned renames, unsigned opens, bool console) {
    renameMask = renames;
    openMask = opens;
    renameRemovesFirst = console;
}
static bool refused(unsigned& mask) {
    const bool now = mask & 1;
    mask >>= 1;
    return now;
}
extern "C" int rename(const char* from, const char* to) noexcept {
    const bool fails = refused(renameMask);
    if (renameRemovesFirst) ::unlink(to);
    return fails ? -1 : ::renameat(AT_FDCWD, from, AT_FDCWD, to);
}
extern "C" FILE* fopen(const char* name, const char* mode) {
    const bool write = mode[0] == 'w', fails = refused(openMask);
    if (fails && !(write && renameRemovesFirst)) {
        errno = EMFILE;
        return nullptr;
    }
    const int file = ::open(name, write ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY, 0644);
    if (file < 0) return nullptr;
    if (fails) {
        ::close(file);
        errno = EMFILE;
        return nullptr;
    }
    return ::fdopen(file, mode);
}

namespace {
int idx(st::Id id) { return int(id); }

void entries() {
    std::set<std::string> labels;
    namespace font = twv::ui::font;
    using twv::ui::text_width;
    const int arrow = text_width(font::Body, ">");
    for (int i = 0; i < st::EntryCount; ++i) {
        const st::Entry& e = st::Entries[i];
        assert(int(e.id) == i);
        assert(labels.insert(e.label).second);
        // The label as the chosen row draws it, with its "next start" note, ends before the value's column.
        const int note = e.applies == st::Applies::Now ? 0 : 10 + text_width(font::Small, "next start");
        assert(st::LabelX + text_width(font::Strong, e.label) + note <= st::ValueX - 8);
        if (e.kind == st::Kind::Choice) {
            assert(e.choices && e.count >= 2 && e.defaultIndex < e.count);
            // A slider's value sits left of its track; a choice keeps room for both arrows.
            const int room = st::control_of(e) == st::Control::Slider ? 64 : st::ValueRight - st::ValueX - 2 * (arrow + 10);
            for (int c = 0; c < e.count; ++c) assert(text_width(font::Body, e.choices[c]) <= room);
        } else {
            assert(!e.choices && e.count == 0);
        }
        // The help fits its lines.
        twv::ui::TextLine lines[4];
        bool cut = false;
        twv::ui::wrap_text(font::Small, e.help, st::ContentRight - st::ContentX - 8, lines, st::HelpLines, &cut);
        assert(!cut);
    }
    // So do the page's own messages.
    for (const char* message : {st::NotSaved, st::NotSavedNoRestart, st::RestartRefused}) {
        twv::ui::TextLine lines[4];
        bool cut = false;
        twv::ui::wrap_text(font::Small, message, st::ContentRight - st::ContentX - 8, lines, st::HelpLines, &cut);
        assert(!cut);
    }
    // A switch for every Off/On entry, a slider for the sizes, a button for the actions.
    assert(st::control_of(st::entry(st::Id::AutoSave)) == st::Control::Switch &&
           st::control_of(st::entry(st::Id::RenderScale)) == st::Control::Slider &&
           st::control_of(st::entry(st::Id::Language)) == st::Control::Choice &&
           st::control_of(st::entry(st::Id::RestartGame)) == st::Control::Button);
    // The required entries, with their documented defaults.
    assert(st::entry(st::Id::RenderScale).count == 4 && st::RenderScaleValues[st::entry(st::Id::RenderScale).defaultIndex] == 75);
    assert(st::entry(st::Id::Performance).defaultIndex == 0); // Normal 444 MHz
    assert(st::entry(st::Id::ButtonPrompts).defaultIndex == 0); // PlayStation (the Vita's default)
    assert(st::entry(st::Id::GyroAim).defaultIndex == 1);       // on (patches/dusklight/0017)
    assert(st::GyroSensitivityHundredths[st::entry(st::Id::GyroSensitivity).defaultIndex] == 100);
    assert(st::entry(st::Id::RenderScale).applies == st::Applies::Restart);
    assert(st::entry(st::Id::Performance).applies == st::Applies::Restart);
    assert(st::entry(st::Id::Language).applies == st::Applies::Restart);
    assert(st::entry(st::Id::ConfirmButton).applies == st::Applies::Restart);
    assert(st::entry(st::Id::GyroInvertYaw).applies == st::Applies::Now);
    // Dusklight's comfort, challenge and cheat options: every default is the original game.
    for (int i = idx(st::Id::AutoSave); i <= idx(st::Id::InfiniteAir); ++i) {
        const st::Entry& e = st::Entries[i];
        assert(e.kind == st::Kind::Choice && e.applies == st::Applies::Now);
        if (e.id == st::Id::HudSize) assert(st::HudSizeHundredths[e.defaultIndex] == 100);
        else if (e.id == st::Id::DamageTaken) assert(st::DamageTakenValues[e.defaultIndex] == 1);
        else assert(e.count == 2 && e.defaultIndex == 0);
    }
    assert(st::entry(st::Id::GyroRollgoal).defaultIndex == 0 && st::entry(st::Id::AimInvertX).defaultIndex == 0 &&
           st::entry(st::Id::AimInvertY).defaultIndex == 0);
    // Sections: in entry order, each with a name that fits the title, every entry in exactly one.
    for (int k = 0; k < st::SectionCount; ++k) {
        if (k) assert(int(st::SectionFirst[k]) > int(st::SectionFirst[k - 1]));
        assert(st::section_of(st::SectionFirst[k]) == k);
        // The name fits its place on the left, and with its note the heading on the right.
        assert(20 + text_width(font::Strong, st::SectionNames[k]) <= st::SectionW - 8);
        assert(st::ContentX + 4 + text_width(font::Strong, st::SectionNames[k]) + 14 +
               text_width(font::Small, st::SectionNotes[k]) + 20 + text_width(font::Small, "Game paused") <= st::ContentRight);
    }
    assert(st::SectionTop + st::SectionCount * st::SectionHeight <= st::SidebarInfoY);
    assert(st::section_of(st::Id::Close) == st::SectionCount - 1 && st::section_of(st::Id::HudSize) == 4 &&
           st::section_of(st::Id::InfiniteAir) == 6);
    // Honest wording: 444 MHz is the standard maximum, not an overclock.
    assert(std::strstr(st::entry(st::Id::Performance).help, "no overclock"));
    std::puts("settings_page_test: entries, defaults, label/value/help sizes");
}

void navigation() {
    st::Page p;
    assert(p.selected == 0 && p.top == 0);
    // Up from the first entry wraps to the last; down wraps back.
    st::Effects e = p.handle(st::KeyUp);
    assert(p.selected == st::EntryCount - 1 && e.count == 0);
    assert(p.top + st::VisibleRows > p.selected && p.top <= p.selected);
    p.handle(st::KeyDown);
    assert(p.selected == 0 && p.top == 0);
    // Left/right wrap within the choices: render size 75 -> 100 -> 50, and back.
    p.handle(st::KeyDown);
    assert(p.selected == idx(st::Id::RenderScale));
    const int scale = idx(st::Id::RenderScale);
    e = p.handle(st::KeyRight);
    assert(e.count == 1 && e.list[0].type == st::Effect::Changed && e.list[0].id == st::Id::RenderScale &&
           e.list[0].index == 3);
    e = p.handle(st::KeyRight);
    assert(e.list[0].index == 0 && p.index[scale] == 0);
    e = p.handle(st::KeyLeft);
    assert(e.list[0].index == 3);
    // Confirm on a choice moves it on; triangle puts the default back.
    e = p.handle(st::KeyConfirm);
    assert(p.index[scale] == 0);
    e = p.handle(st::KeyDefault);
    assert(e.count == 1 && p.index[scale] == 2);
    e = p.handle(st::KeyDefault);
    assert(e.count == 0); // already the default: no change emitted
    // Back and START close.
    assert(p.handle(st::KeyBack).has(st::Effect::Close));
    assert(p.handle(st::KeyStart).has(st::Effect::Close));
    // Unavailable entries are skipped and not shown.
    st::Page q;
    q.available[idx(st::Id::Performance)] = false;
    q.selected = idx(st::Id::RenderScale);
    q.handle(st::KeyDown);
    assert(q.selected == idx(st::Id::SpeedUps));
    // Speed-ups: Performance turns its four entries on (crowd at half), one change makes it Custom,
    // Original turns them off again; reset leaves the derived preset alone.
    {
        st::Page v;
        assert(v.index[idx(st::Id::SpeedUps)] == 0 && v.index[idx(st::Id::Crowd)] == 0);
        v.selected = idx(st::Id::SpeedUps);
        st::Effects f = v.handle(st::KeyRight);
        assert(f.count == 5 && v.index[idx(st::Id::SkipUnseen)] == 1 && v.index[idx(st::Id::StillAnimals)] == 1 &&
               v.index[idx(st::Id::RestingAnimals)] == 1 && v.index[idx(st::Id::Crowd)] == 1);
        assert(v.index[idx(st::Id::SpeedUps)] == 1);
        v.selected = idx(st::Id::Crowd);
        v.handle(st::KeyRight);
        assert(v.index[idx(st::Id::Crowd)] == 2 && v.index[idx(st::Id::SpeedUps)] == st::SpeedCustom);
        v.selected = idx(st::Id::SpeedUps);
        f = v.handle(st::KeyRight); // Custom is never chosen: wraps to Original
        assert(v.index[idx(st::Id::SpeedUps)] == 0 && v.index[idx(st::Id::SkipUnseen)] == 0 &&
               v.index[idx(st::Id::Crowd)] == 0);
        v.index[idx(st::Id::StillAnimals)] = 1;
        v.sync_speed();
        assert(v.index[idx(st::Id::SpeedUps)] == st::SpeedCustom);
        st::Effects r;
        v.reset_all(r);
        for (int k = 0; k < r.count; ++k) assert(r.list[k].id != st::Id::SpeedUps);
        assert(v.index[idx(st::Id::SpeedUps)] == 0);
    }
    int rows[st::VisibleRows];
    const int n = q.visible(rows);
    for (int r = 0; r < n; ++r) assert(rows[r] != idx(st::Id::Performance));
    // Scrolling: walking down keeps the selection drawn, and row_at finds it.
    st::Page s;
    for (int k = 0; k < st::EntryCount - 1; ++k) {
        s.handle(st::KeyDown);
        const int shown = s.visible(rows);
        int at = -1;
        for (int r = 0; r < shown; ++r)
            if (rows[r] == s.selected) at = r;
        assert(at >= 0);
        assert(s.row_at(st::ListTop + at * st::RowHeight + 5) == s.selected);
    }
    // The last section is short: nothing above or below its rows.
    assert(s.selected == st::EntryCount - 1 && !s.more_above() && !s.more_below());
    s.handle(st::KeyDown); // wraps to the top
    assert(s.selected == 0 && s.top == 0 && !s.more_above());
    // The list moves only inside a section: a long one scrolls by one row at its last row and
    // shows its first row again when the selection comes back up; other sections are never shown.
    {
        st::Page c;
        c.open_section(4);
        const int first = idx(st::Id::AutoSave), last = idx(st::Id::HudSize);
        assert(c.section_rows() == last - first + 1 && c.more_below() && !c.more_above());
        for (int k = 0; k < st::VisibleRows - 1; ++k) c.handle(st::KeyDown);
        assert(c.top == first && c.selected == first + st::VisibleRows - 1);
        c.handle(st::KeyDown);
        assert(c.top == first + 1 && c.more_above());
        while (c.selected < last) c.handle(st::KeyDown);
        int shown[st::VisibleRows];
        const int count = c.visible(shown);
        assert(count == st::VisibleRows && shown[count - 1] == last && !c.more_below());
        c.handle(st::KeyDown); // on into the next section, from its first row
        assert(c.selected == idx(st::Id::DamageTaken) && c.top == c.selected && c.visible(shown) == 2);
        c.handle(st::KeyUp); // and back: the long section's last rows
        assert(c.selected == last && c.visible(shown) == st::VisibleRows && shown[st::VisibleRows - 1] == last);
    }
    std::puts("settings_page_test: navigation wraps, values wrap, default, close, hidden entries, scrolling");
}

// L and R jump between sections; the section's first shown entry goes to the top row when the
// list is long enough below it.
void sections() {
    st::Page p;
    int rows[st::VisibleRows];
    assert(p.section() == 0);
    p.handle(st::KeySectionNext);
    assert(p.selected == idx(st::Id::ButtonPrompts) && p.top == p.selected && p.section() == 1);
    p.handle(st::KeySectionNext);
    p.handle(st::KeySectionNext);
    p.handle(st::KeySectionNext);
    assert(p.selected == idx(st::Id::AutoSave) && p.top == p.selected && p.visible(rows) == st::VisibleRows);
    p.handle(st::KeySectionPrev);
    assert(p.selected == idx(st::Id::FreeCamera));
    // From the first section, the previous one is the last: the page stays full and shows the entry.
    st::Page q;
    q.handle(st::KeySectionPrev);
    assert(q.selected == idx(st::Id::OpenGesture) && q.section() == st::SectionCount - 1);
    const int n = q.visible(rows);
    assert(n == 4 && rows[0] == q.selected && rows[n - 1] == st::EntryCount - 1 && !q.more_below() && !q.more_above());
    q.handle(st::KeySectionNext);
    assert(q.selected == 0 && q.top == 0);
    // A section whose first entry is not shown starts at its next one; an empty section is passed.
    st::Page r;
    r.available[idx(st::Id::GyroAim)] = false;
    r.selected = idx(st::Id::Language);
    r.handle(st::KeySectionNext);
    assert(r.selected == idx(st::Id::GyroSensitivity));
    for (int i = idx(st::Id::DamageTaken); i < idx(st::Id::OpenGesture); ++i) r.available[i] = false;
    r.selected = idx(st::Id::HudSize);
    r.handle(st::KeySectionNext);
    assert(r.selected == idx(st::Id::OpenGesture));
    // A tap on a section's name on the left opens it; the chosen one, the title and the space under
    // the list do nothing; a section with nothing to show stays closed.
    st::Page t;
    assert(t.tap(st::SectionX + 10, st::SectionTop + 4 * st::SectionHeight + 5).count == 0);
    assert(t.section() == 4 && t.selected == idx(st::Id::AutoSave) && t.top == t.selected);
    t.handle(st::KeyDown);
    assert(t.tap(st::SectionX + 10, st::SectionTop + 4 * st::SectionHeight + 5).count == 0 && t.selected == idx(st::Id::InstantText));
    assert(t.tap(st::SectionX + 10, st::TitleY + 4).count == 0 && t.tap(st::SectionX + 10, st::SidebarInfoY + 40).count == 0 &&
           t.section() == 4);
    for (int i = idx(st::Id::InfiniteHearts); i < idx(st::Id::OpenGesture); ++i) t.available[i] = false;
    assert(t.tap(st::SectionX + 10, st::SectionTop + 6 * st::SectionHeight + 5).count == 0 && t.section() == 4);
    // The page reopens where it was left, the list as it was when that still shows the entry.
    st::Page again;
    again.reopen(idx(st::Id::BiggerWallets), idx(st::Id::QuickTransform));
    assert(again.selected == idx(st::Id::BiggerWallets) && again.top == idx(st::Id::QuickTransform));
    again.reopen(idx(st::Id::HudSize), 0);
    int reopened[st::VisibleRows];
    assert(again.visible(reopened) == st::VisibleRows && reopened[st::VisibleRows - 1] == idx(st::Id::HudSize));
    // Restart: the first confirm asks, the second restarts, any other key in between disarms.
    st::Page s;
    s.selected = idx(st::Id::RestartGame);
    st::Effects e = s.handle(st::KeyConfirm);
    assert(e.count == 0 && s.restartArmed && s.status);
    s.handle(st::KeyLeft);
    assert(!s.restartArmed);
    s.handle(st::KeyConfirm);
    e = s.handle(st::KeyConfirm);
    assert(e.has(st::Effect::Restart) && !s.restartArmed);
    // Reset puts a comfort option back, and leaves no change for one already at its default.
    st::Page c;
    c.selected = idx(st::Id::AutoSave);
    e = c.handle(st::KeyRight);
    assert(e.count == 1 && e.list[0].id == st::Id::AutoSave && e.list[0].index == 1);
    st::Effects back;
    c.reset_all(back);
    assert(back.count == 1 && back.list[0].id == st::Id::AutoSave && back.list[0].index == 0);
    std::puts("settings_page_test: sections by L/R and by touch, restart asks once, comfort options reset");
}

void actions_and_language() {
    st::Page p;
    // Reset: the first confirm asks, the second resets, any other key in between disarms.
    p.selected = idx(st::Id::RenderScale);
    p.handle(st::KeyRight);               // render size changed
    p.selected = idx(st::Id::GyroAim);
    p.handle(st::KeyLeft);                // gyro aim off
    p.selected = idx(st::Id::ResetDefaults);
    st::Effects e = p.handle(st::KeyConfirm);
    assert(e.count == 0 && p.resetArmed && p.status);
    p.handle(st::KeyLeft);
    assert(!p.resetArmed);
    p.handle(st::KeyConfirm);
    e = p.handle(st::KeyConfirm);
    assert(!p.resetArmed && e.count == 2 && p.index[idx(st::Id::RenderScale)] == 2 && p.index[idx(st::Id::GyroAim)] == 1);
    assert(p.index[idx(st::Id::Preset)] == 1); // Balanced again
    // Recentre and Close are one press.
    p.selected = idx(st::Id::GyroRecentre);
    assert(p.handle(st::KeyConfirm).has(st::Effect::Recentre));
    p.selected = idx(st::Id::Close);
    assert(p.handle(st::KeyConfirm).has(st::Effect::Close));
    // Language: only the disc's languages; a PAL disc offers five, a USA disc one.
    st::Page pal;
    pal.set_allowed(st::Id::Language, 0x1F, 0);
    pal.selected = idx(st::Id::Language);
    pal.index[idx(st::Id::Language)] = 4; // Italian
    e = pal.handle(st::KeyRight);
    assert(e.list[0].index == 0); // wraps past Japanese (not on the disc)
    e = pal.handle(st::KeyLeft);
    assert(e.list[0].index == 4);
    st::Page usa;
    usa.index[idx(st::Id::Language)] = 3;
    usa.set_allowed(st::Id::Language, 0x1, 0);
    assert(usa.index[idx(st::Id::Language)] == 0 && usa.choice_count(st::Id::Language) == 1);
    usa.selected = idx(st::Id::Language);
    assert(usa.handle(st::KeyRight).count == 0);
    std::puts("settings_page_test: reset asks once, recentre, close, disc languages");
}

void taps() {
    st::Page p;
    // A tap on another entry's label chooses it without changing it.
    const int y2 = st::ListTop + 2 * st::RowHeight + 10;
    st::Effects e = p.tap(st::LabelX + 10, y2);
    assert(p.selected == 2 && e.count == 0);
    // On its value: the left half goes back, the right half forward.
    e = p.tap(st::ValueRight - 10, y2);
    assert(e.count == 1 && p.index[2] == 1);
    e = p.tap(st::ValueX + 5, y2);
    assert(e.count == 1 && p.index[2] == 0);
    // The footer's Close button, and taps outside everything.
    assert(p.tap(st::CloseButtonX + 5, st::CloseButtonY + 5).has(st::Effect::Close));
    assert(p.tap(5, 5).count == 0 && p.tap(st::LabelX, st::HelpY + 4).count == 0);
    // Reset by touch: two taps.
    p.open_section(st::SectionCount - 1);
    int rows[st::VisibleRows];
    const int n = p.visible(rows);
    int resetRow = -1;
    for (int r = 0; r < n; ++r)
        if (rows[r] == idx(st::Id::ResetDefaults)) resetRow = r;
    assert(resetRow >= 0);
    p.index[idx(st::Id::RenderScale)] = 0;
    const int yr = st::ListTop + resetRow * st::RowHeight + 10;
    assert(p.tap(st::LabelX, yr).count == 0 && p.resetArmed);
    assert(p.tap(st::LabelX, yr).count == 1 && p.index[idx(st::Id::RenderScale)] == 2);
    std::puts("settings_page_test: taps choose, change, close and reset");
}

// Presets set Render size and Performance together; any other pair shows Custom.
void presets() {
    const int preset = idx(st::Id::Preset), scale = idx(st::Id::RenderScale), perf = idx(st::Id::Performance);
    st::Page p;
    assert(p.index[preset] == 1 && p.defaults[preset] == 1); // Balanced: 75 %, 444 MHz
    p.selected = preset;
    st::Effects e = p.handle(st::KeyRight); // Battery
    assert(e.count == 3 && e.list[0].id == st::Id::Preset && e.list[0].index == 2 && e.list[1].id == st::Id::RenderScale &&
           e.list[1].index == 0 && e.list[2].id == st::Id::Performance && e.list[2].index == 1);
    e = p.handle(st::KeyRight); // past Custom (never chosen) to Quality
    assert(e.count == 3 && p.index[preset] == 0 && p.index[scale] == 3 && p.index[perf] == 0);
    // A size of its own: Custom, and the preset key steps on from there.
    p.selected = scale;
    e = p.handle(st::KeyLeft); // 75 %, 444 MHz: that is Balanced
    assert(e.count == 1 && p.index[preset] == 1);
    e = p.handle(st::KeyLeft); // 67 %
    assert(e.count == 1 && p.index[scale] == 1 && p.index[preset] == st::PresetCustom);
    p.selected = preset;
    e = p.handle(st::KeyRight);
    assert(p.index[preset] == 0 && p.index[scale] == 3 && p.index[perf] == 0);
    // Triangle: Balanced again (only the size moves back).
    e = p.handle(st::KeyDefault);
    assert(e.count == 2 && p.index[preset] == 1 && p.index[scale] == 2 && p.index[perf] == 0);
    // The battery saver on its own is Custom too; the shell derives the preset from stored values.
    p.selected = perf;
    p.handle(st::KeyRight);
    assert(p.index[preset] == st::PresetCustom);
    st::Page q;
    q.index[scale] = 0;
    q.index[perf] = 1;
    q.sync_preset();
    assert(q.index[preset] == 2);
    std::puts("settings_page_test: presets set size and clock, Custom when they match none");
}

void repeat() {
    st::KeyRepeat r;
    assert(r.update(st::KeyDown, 0) == st::KeyDown);
    assert(r.update(st::KeyDown, 100000) == 0);
    assert(r.update(st::KeyDown, 399999) == 0);
    assert(r.update(st::KeyDown, 400000) == st::KeyDown);
    assert(r.update(st::KeyDown, 450000) == 0);
    assert(r.update(st::KeyDown, 520000) == st::KeyDown);
    // Confirm never repeats; a held key that stays held at open is not a press.
    assert(r.update(st::KeyDown | st::KeyConfirm, 530000) == st::KeyConfirm);
    assert(r.update(st::KeyDown | st::KeyConfirm, 2000000) == st::KeyDown);
    st::KeyRepeat open;
    open.last = st::KeyBack;
    assert(open.update(st::KeyBack, 0) == 0 && open.update(0, 1) == 0 && open.update(st::KeyBack, 2) == st::KeyBack);
    std::puts("settings_page_test: D-pad repeat after 400 ms every 120 ms; held keys at open ignored");
}

constexpr uint64_t Ms = 1000;

void gesture() {
    OpenGestureRecogniser g;
    // Two fingers together on the rear pad, held 1 s: opens once.
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.40f, 0.50f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.55f, 0.52f, 200 * Ms);
    assert(!g.poll(900 * Ms) && !g.poll(1199 * Ms));
    assert(g.poll(1200 * Ms));
    assert(!g.poll(5000 * Ms)); // once, until every finger lifts
    g.touch(TouchPanel::Rear, TouchPhase::Up, 1, 0.40f, 0.50f, 5100 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Up, 2, 0.55f, 0.52f, 5100 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 3, 0.40f, 0.50f, 6000 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 4, 0.45f, 0.50f, 6100 * Ms);
    assert(g.poll(7100 * Ms));
    g.reset();
    // A finger of each hand (holding the Vita): far apart, never.
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.10f, 0.60f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.90f, 0.60f, 100 * Ms);
    assert(!g.poll(3000 * Ms));
    g.reset();
    // A finger resting there, then another one later: never.
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.40f, 0.50f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.45f, 0.50f, 600 * Ms);
    assert(!g.poll(3000 * Ms));
    g.reset();
    // Sliding spoils the pair.
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.40f, 0.50f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.45f, 0.50f, 50 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Motion, 2, 0.45f, 0.65f, 300 * Ms);
    assert(!g.poll(2000 * Ms));
    g.reset();
    // Other fingers on the pad do not get in the way (console b3: nothing opened while they did): a
    // finger resting there while holding the Vita, a third that comes and goes.
    g = OpenGestureRecogniser{}; // fresh counters
    g.touch(TouchPanel::Rear, TouchPhase::Down, 9, 0.92f, 0.85f, 0);          // resting since long before
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.40f, 0.50f, 10000 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.47f, 0.48f, 10200 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 3, 0.55f, 0.50f, 10230 * Ms); // a third, briefly
    g.touch(TouchPanel::Rear, TouchPhase::Up, 3, 0.55f, 0.50f, 10300 * Ms);
    assert(!g.poll(11100 * Ms) && g.poll(11200 * Ms) && !g.poll(12000 * Ms));
    assert(g.rearStats.opened == 1 && g.rearStats.maxFingers == 4 && g.down(TouchPanel::Rear) == 3);
    // Lifting one of the pair and landing another next to the one still held: a new pair.
    g.touch(TouchPanel::Rear, TouchPhase::Up, 2, 0.47f, 0.48f, 12100 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Up, 1, 0.40f, 0.50f, 12100 * Ms);
    assert(!g.take_rear_attempt_end()); // the resting finger is still down
    g.touch(TouchPanel::Rear, TouchPhase::Up, 9, 0.92f, 0.85f, 12200 * Ms);
    assert(g.take_rear_attempt_end() && !g.take_rear_attempt_end());
    g.reset();
    // The player's natural pair on the console (b3g receipts): about half the pad apart. Opens.
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.23f, 0.50f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.73f, 0.51f, 150 * Ms);
    assert(g.poll(1150 * Ms));
    g.reset();
    // Why pairs did not open the page: too far apart, slid, lifted early (the receipts' counters).
    {
        OpenGestureRecogniser c;
        c.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.10f, 0.60f, 0);
        c.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.90f, 0.60f, 100 * Ms);
        assert(!c.poll(2000 * Ms));
        c.touch(TouchPanel::Rear, TouchPhase::Up, 1, 0.10f, 0.60f, 2100 * Ms);
        c.touch(TouchPanel::Rear, TouchPhase::Up, 2, 0.90f, 0.60f, 2100 * Ms);
        c.touch(TouchPanel::Rear, TouchPhase::Down, 3, 0.40f, 0.50f, 3000 * Ms);
        c.touch(TouchPanel::Rear, TouchPhase::Down, 4, 0.45f, 0.50f, 3050 * Ms);
        c.touch(TouchPanel::Rear, TouchPhase::Motion, 4, 0.60f, 0.50f, 3300 * Ms);
        assert(!c.poll(5000 * Ms));
        c.touch(TouchPanel::Rear, TouchPhase::Up, 4, 0.60f, 0.50f, 5100 * Ms);
        c.touch(TouchPanel::Rear, TouchPhase::Up, 3, 0.40f, 0.50f, 5100 * Ms);
        c.touch(TouchPanel::Rear, TouchPhase::Down, 5, 0.40f, 0.50f, 6000 * Ms);
        c.touch(TouchPanel::Rear, TouchPhase::Down, 6, 0.45f, 0.50f, 6050 * Ms);
        assert(!c.poll(6500 * Ms));
        c.touch(TouchPanel::Rear, TouchPhase::Up, 6, 0.45f, 0.50f, 6600 * Ms);
        const auto& r = c.rearStats;
        assert(r.downs == 6 && r.pairs == 3 && r.apart == 1 && r.slid == 1 && r.shortHold == 1 && r.opened == 0);
        assert(r.lastApartX > 0.04f && r.lastApartX < 0.06f);
    }
    // A small wobble is fine.
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.40f, 0.50f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.45f, 0.50f, 50 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Motion, 1, 0.43f, 0.52f, 500 * Ms);
    assert(g.poll(1050 * Ms));
    g.reset();
    // Lifting before the second is up ends the attempt.
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.40f, 0.50f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.45f, 0.50f, 50 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Up, 2, 0.45f, 0.50f, 500 * Ms);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 5, 0.45f, 0.50f, 520 * Ms);
    assert(!g.poll(3000 * Ms));
    g.reset();
    // Front three-finger tap: off by default (the rear gesture is the default).
    for (uint64_t f = 1; f <= 3; ++f) g.touch(TouchPanel::Front, TouchPhase::Down, f, 0.2f * f, 0.5f, f * 50 * Ms);
    assert(!g.poll(200 * Ms));
    g.reset();
    g.front = true;
    for (uint64_t f = 1; f <= 3; ++f) g.touch(TouchPanel::Front, TouchPhase::Down, f, 0.2f * f, 0.5f, f * 50 * Ms);
    assert(g.poll(200 * Ms) && !g.poll(300 * Ms));
    g.reset();
    // One or two front fingers (a menu tap): never; three spread over a second: never.
    g.touch(TouchPanel::Front, TouchPhase::Down, 1, 0.5f, 0.5f, 0);
    g.touch(TouchPanel::Front, TouchPhase::Down, 2, 0.6f, 0.5f, 10 * Ms);
    assert(!g.poll(1000 * Ms));
    g.reset();
    g.touch(TouchPanel::Front, TouchPhase::Down, 1, 0.5f, 0.5f, 0);
    g.touch(TouchPanel::Front, TouchPhase::Down, 2, 0.6f, 0.5f, 400 * Ms);
    g.touch(TouchPanel::Front, TouchPhase::Down, 3, 0.7f, 0.5f, 900 * Ms);
    assert(!g.poll(1000 * Ms));
    g.reset();
    // Rear off ("front" setting): the rear hold does nothing.
    g.rear = false;
    g.touch(TouchPanel::Rear, TouchPhase::Down, 1, 0.40f, 0.50f, 0);
    g.touch(TouchPanel::Rear, TouchPhase::Down, 2, 0.45f, 0.50f, 50 * Ms);
    assert(!g.poll(3000 * Ms));
    std::puts("settings_page_test: rear two-finger hold (together, still, 1 s; other fingers ignored), front three-finger "
              "tap, rejections and their counters");
}

std::string read_file(const char* path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

void storage() {
    using namespace twv::vita;
    // Nothing chosen: "{}"; every value chosen: all four keys; round trip.
    char text[512];
    VitaSettings none;
    assert(format_vita_settings(none, text, sizeof text) && std::string(text) == "{}\n");
    VitaSettings s;
    s.renderScale = 50;
    s.renderScaleSet = true;
    s.batterySaver = true;
    s.performanceSet = true;
    s.showFps = true;
    s.showFpsSet = true;
    s.gesture = OpenGesture::Both;
    s.gestureSet = true;
    assert(format_vita_settings(s, text, sizeof text));
    int problems = -1;
    VitaSettings back = parse_vita_settings(text, &problems);
    assert(problems == 0 && back.renderScale == 50 && back.batterySaver && back.showFps &&
           back.gesture == OpenGesture::Both && back.renderScaleSet && back.performanceSet && back.showFpsSet &&
           back.gestureSet);
    // Only what was chosen is written.
    VitaSettings one;
    one.showFps = false;
    one.showFpsSet = true;
    format_vita_settings(one, text, sizeof text);
    assert(std::strstr(text, "showFps") && !std::strstr(text, "renderScale") && !std::strstr(text, "performance"));
    back = parse_vita_settings(text, &problems);
    assert(problems == 0 && back.showFpsSet && !back.renderScaleSet && back.renderScale == 75 && !back.batterySaver);
    // Bad values are ignored and counted; unknown keys are ignored; other keys still read.
    back = parse_vita_settings("{\"renderScale\": 33, \"performance\": \"turbo\", \"showFps\": 1,"
                               " \"openGesture\": \"rear\", \"future\": {\"renderScale\": 50}}", &problems);
    assert(problems == 3 && !back.renderScaleSet && back.renderScale == 75 && !back.performanceSet &&
           !back.showFpsSet && back.gestureSet && back.gesture == OpenGesture::Rear);
    // Speed-ups: chosen keys only, both ways, and bad values counted.
    {
        VitaSettings sp;
        sp.skipUnseen = true; sp.skipUnseenSet = true;
        sp.crowd = 2; sp.crowdSet = true;
        char spText[256];
        assert(format_vita_settings(sp, spText, sizeof spText) > 0);
        assert(std::strstr(spText, "\"skipUnseenFrames\": true") && std::strstr(spText, "\"crowd\": \"low\"") &&
               !std::strstr(spText, "stillAnimals"));
        VitaSettings spBack = parse_vita_settings(spText, &problems);
        assert(problems == 0 && spBack.skipUnseen && spBack.skipUnseenSet && spBack.crowd == 2 && spBack.crowdSet &&
               !spBack.stillAnimalsSet && !spBack.restingAnimals);
        spBack = parse_vita_settings("{\"restingAnimals\": 2, \"crowd\": \"all\", \"stillAnimals\": true}", &problems);
        assert(problems == 2 && spBack.stillAnimals && !spBack.restingAnimalsSet && !spBack.crowdSet);
    }
    // The minimap: an Off/On entry of Display & speed, on by default, in force at once; on by
    // default in the file too and not written; a choice both ways; a bad value counted.
    {
        static_assert(st::section_of(st::Id::Minimap) == 0);
        const st::Entry& e = st::entry(st::Id::Minimap);
        assert(e.count == 2 && e.defaultIndex == 1 && e.applies == st::Applies::Now && e.choices == st::text::OffOn);
        // Display & speed is longer than the list now: it scrolls to its last entry.
        st::Page d;
        assert(d.section() == 0 && d.more_below() && !d.more_above());
        while (d.selected != int(st::Id::Minimap)) d.handle(st::KeyDown);
        int shown[st::VisibleRows];
        const int n = d.visible(shown);
        assert(shown[n - 1] == int(st::Id::Minimap) && d.more_above() && !d.more_below());

        VitaSettings mm;
        assert(mm.minimap && !mm.any_set());
        mm.minimap = false; mm.minimapSet = true;
        char mmText[128];
        assert(format_vita_settings(mm, mmText, sizeof mmText) > 0 && std::strstr(mmText, "\"minimap\": false"));
        VitaSettings mmBack = parse_vita_settings(mmText, &problems);
        assert(problems == 0 && !mmBack.minimap && mmBack.minimapSet && mmBack.any_set() && !mmBack.showFpsSet);
        mmBack = parse_vita_settings("{\"minimap\": true}", &problems);
        assert(problems == 0 && mmBack.minimap && mmBack.minimapSet);
        mmBack = parse_vita_settings("{\"minimap\": \"on\"}", &problems);
        assert(problems == 1 && mmBack.minimap && !mmBack.minimapSet);
        // The file of an older version, with every key it had: the minimap is shown, the rest stays, and the next
        // save writes the same keys.
        const char* const before = "{\n    \"renderScale\": 67,\n    \"performance\": \"battery\",\n    \"showFps\": true,\n"
            "    \"openGesture\": \"front\",\n    \"skipUnseenFrames\": true,\n    \"stillAnimals\": true,\n"
            "    \"restingAnimals\": true,\n    \"crowd\": \"half\"\n}\n";
        mmBack = parse_vita_settings(before, &problems);
        assert(problems == 0 && mmBack.minimap && !mmBack.minimapSet && mmBack.renderScale == 67 && mmBack.batterySaver);
        char again[512];
        assert(format_vita_settings(mmBack, again, sizeof again) == std::strlen(before) && std::strcmp(again, before) == 0);
    }
    back = parse_vita_settings("not json", &problems);
    assert(problems == 1 && !back.any_set());
    back = parse_vita_settings("", &problems);
    assert(problems == 0 && !back.any_set());
    // Files: written through the temporary file, replacing an older file; a missing file reads the
    // temporary one (a write cut between remove and rename).
    const auto dir = std::filesystem::temp_directory_path() / ("twv-settings-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "vita_settings.json").string(), temp = (dir / "vita_settings.json.tmp").string();
    VitaSettings got;
    assert(read_vita_settings(path.c_str(), temp.c_str(), got) == 0);
    assert(write_vita_settings(s, path.c_str(), temp.c_str()));
    assert(!std::filesystem::exists(temp));
    assert(read_vita_settings(path.c_str(), temp.c_str(), got, &problems) == 1 && problems == 0 && got.renderScale == 50);
    assert(write_vita_settings(one, path.c_str(), temp.c_str()));
    assert(read_file(path.c_str()).find("renderScale") == std::string::npos);
    // A sequence.txt run uses none of the player's values, and a change made on the settings page during
    // it leaves the others in the file.
    {
        VitaSettings mine;
        mine.renderScale = 100;
        mine.renderScaleSet = mine.batterySaver = mine.performanceSet = true;
        assert(write_vita_settings(mine, path.c_str(), temp.c_str()));
        const StartSettings play = start_settings(false, path.c_str(), temp.c_str());
        assert(play.read == 1 && play.used.renderScale == 100 && play.used.performanceSet && play.page.performanceSet);
        StartSettings run = start_settings(true, path.c_str(), temp.c_str());
        assert(run.read == 1 && !run.used.renderScaleSet && !run.used.performanceSet && !run.used.batterySaver);
        run.page.showFps = run.page.showFpsSet = true;
        assert(write_vita_settings(run.page, path.c_str(), temp.c_str()));
        assert(read_vita_settings(path.c_str(), temp.c_str(), got) == 1);
        assert(got.renderScaleSet && got.renderScale == 100 && got.performanceSet && got.batterySaver && got.showFps);
        assert(write_vita_settings(one, path.c_str(), temp.c_str()));
    }
    // A file that could not be opened at start is not a missing one: the player's other choices are still there
    // after a change on the page, saved at the first try or at the next.
    for (const bool all : {false, true}) for (const unsigned later : {0u, 1u, 2u, 3u}) {
        VitaSettings mine;
        mine.renderScale = 100, mine.gesture = OpenGesture::Front, mine.crowd = 2;
        mine.renderScaleSet = mine.batterySaver = mine.performanceSet = mine.gestureSet = mine.crowdSet = true;
        mine.skipUnseen = mine.skipUnseenSet = mine.stillAnimals = mine.stillAnimalsSet = all;
        mine.restingAnimals = mine.restingAnimalsSet = mine.minimapSet = all, mine.minimap = !all;
        assert(write_vita_settings(mine, path.c_str(), temp.c_str()));
        refuse(0, 1, false);
        StartSettings start = start_settings(false, path.c_str(), temp.c_str());
        assert(start.read == -2 && start.page.unread && !start.used.any_set() && !start.page.any_set());
        start.page.showFps = start.page.showFpsSet = true;
        start.page.crowd = 1, start.page.crowdSet = true;
        refuse(0, later, false); // bit 0: it does not open now either; bit 1: nor at the look before the write
        const bool first = save_page_settings(start.page, path.c_str(), temp.c_str());
        refuse(0, 0, false);
        assert(first == (later == 0));
        for (const bool saved : {first, true}) {
            assert(read_vita_settings(path.c_str(), temp.c_str(), got) == 1);
            assert(got.renderScale == 100 && got.batterySaver && got.gesture == OpenGesture::Front && got.minimap == !all);
            assert(got.skipUnseen == all && got.stillAnimals == all && got.restingAnimals == all);
            assert(got.showFps == saved && got.crowd == (saved ? 1 : 2));
            assert(save_page_settings(start.page, path.c_str(), temp.c_str()) && !start.page.unread);
        }
        // From then on the page holds everything: back at the default is a choice again.
        start.page.renderScale = 75, start.page.renderScaleSet = false;
        assert(save_page_settings(start.page, path.c_str(), temp.c_str()));
        assert(read_vita_settings(path.c_str(), temp.c_str(), got) == 1 && !got.renderScaleSet && got.batterySaver);
    }
    // One that opens and cannot be read holds nothing to keep.
    {
        std::ofstream(path) << std::string(VitaSettingsLimit + 10, ' ');
        StartSettings start = start_settings(false, path.c_str(), temp.c_str());
        assert(start.read == -1 && start.page.unread);
        start.page.showFps = start.page.showFpsSet = true;
        assert(save_page_settings(start.page, path.c_str(), temp.c_str()));
        assert(read_vita_settings(path.c_str(), temp.c_str(), got) == 1 && got.showFps && !got.renderScaleSet);
    }
    assert(write_vita_settings(one, path.c_str(), temp.c_str()));
    std::filesystem::rename(path, temp);
    assert(read_vita_settings(path.c_str(), temp.c_str(), got) == 1 && got.showFpsSet && !got.renderScaleSet);
    std::filesystem::remove(temp);
    std::ofstream(path) << std::string(VitaSettingsLimit + 10, ' ');
    assert(read_vita_settings(path.c_str(), temp.c_str(), got) == -1);
    // A read that fails is not an empty file (here: a folder).
    assert(read_vita_settings(dir.string().c_str(), nullptr, got) == -1);
    // Everything that can fail in a write, in every combination, from every state of the two files: the
    // next start finds the settings saved last or the new ones.
    ::signal(SIGXFSZ, SIG_IGN);
    const std::string old = "{\"renderScale\": 67}";
    unsigned cases = 0, saved = 0;
    for (const bool console : {false, true})
        for (int start = 0; start < 4; ++start) // none; the file; only the temporary one; the file and half a temporary one
            for (unsigned renames = 0; renames < 8; ++renames)
                for (unsigned opens = 0; opens < 32; ++opens)
                    for (const bool full : {false, true}) {
                        std::filesystem::remove(path);
                        std::filesystem::remove(temp);
                        if (start == 1 || start == 3) std::ofstream(path) << old;
                        if (start == 2) std::ofstream(temp) << old;
                        if (start == 3) std::ofstream(temp) << "{\"rend";
                        rlimit size{};
                        assert(::getrlimit(RLIMIT_FSIZE, &size) == 0);
                        rlimit none = size;
                        none.rlim_cur = 0;
                        if (full) assert(::setrlimit(RLIMIT_FSIZE, &none) == 0);
                        refuse(renames, opens, console);
                        const bool written = write_vita_settings(s, path.c_str(), temp.c_str());
                        refuse(0, 0, console);
                        assert(::setrlimit(RLIMIT_FSIZE, &size) == 0);
                        const int read = read_vita_settings(path.c_str(), temp.c_str(), got);
                        const bool isNew = read == 1 && got.renderScale == 50, isOld = read == 1 && got.renderScale == 67;
                        assert(!written || (isNew && std::filesystem::exists(path) && !full));
                        assert(start == 0 || isNew || isOld);
                        ++cases;
                        saved += written;
                        // And once nothing fails any more, a write is a write.
                        assert(write_vita_settings(s, path.c_str(), temp.c_str()) && !std::filesystem::exists(temp));
                        assert(read_vita_settings(path.c_str(), temp.c_str(), got) == 1 && got.renderScale == 50);
                    }
    refuse(0, 0, false);
    std::printf("settings_page_test: %u ways to fail, %u saved, none lost\n", cases, saved);
    std::filesystem::remove_all(dir);
    std::puts("settings_page_test: vita_settings.json round trip, chosen keys only, bad values, atomic write");
}

void script() {
    twv::vita::InputScript sc;
    {
        twv::vita::InputScript lr;
        assert(lr.parse("page open\npage R\npage L\n") && lr.next()->page == twv::vita::ScriptPageOpen);
        assert(lr.page_key() == st::KeySectionNext && lr.page_key() == st::KeySectionPrev);
    }
    assert(sc.parse("wait 2\npage open\npage DOWN\npage wait 2\npage RIGHT\npage SHOT\npage BACK\nhold A 1\n"));
    // Pad reads: the waits, then "page open" (a read without input).
    const twv::vita::InputStep* step = sc.next();
    assert(step && !step->page && !sc.page_pending() && sc.next() && sc.next()->page == twv::vita::ScriptPageOpen);
    // The step just read was "page open": the page now reads its keys; pad reads leave them alone.
    assert(sc.page_pending() && sc.page_pending());
    assert(sc.page_key() == st::KeyDown && sc.page_key() == twv::vita::ScriptPageWait &&
           sc.page_key() == twv::vita::ScriptPageWait && sc.page_key() == st::KeyRight &&
           sc.page_key() == twv::vita::ScriptPageShot && sc.page_key() == st::KeyBack);
    assert(sc.page_key() == 0 && !sc.page_pending()); // the next step is a pad step: not the page's
    step = sc.next();
    assert(step && step->buttons == twv::vita::ScriptButtonA && !step->page);
    assert(!sc.next());
    // The open and gesture steps belong to pad reads, never to the page.
    twv::vita::InputScript o;
    assert(o.parse("page open\n") && !o.page_pending() && o.page_key() == 0 && o.next()->page == twv::vita::ScriptPageOpen);
    assert(o.parse("page gesture\npage BACK\n") && !o.page_pending() && o.page_key() == 0);
    assert(o.next()->page == twv::vita::ScriptPageGesture && o.page_pending() && o.page_key() == st::KeyBack);
    for (const char* bad : {"page\n", "page down\n", "page OPEN\n", "page UP 2\n", "page JUMP\n", "page wait\n",
                            "page wait 0\n", "page wait x\n"})
        assert(!o.parse(bad));
    std::puts("settings_page_test: input script page steps (open by a pad read, keys by the page)");
}

void drawing(const char* ppm) {
    std::vector<uint32_t> pixels(std::size_t(st::Width) * st::Height, 0);
    std::vector<uint32_t> game(std::size_t(768) * 408);
    for (int y = 0; y < 408; ++y)
        for (int x = 0; x < 768; ++x)
            game[std::size_t(y) * 768 + x] = twv::ui::rgb(uint32_t(x * 255 / 720) & 0xff, uint32_t(y * 255 / 408) & 0xff, 160);
    const twv::ui::Canvas c{pixels.data(), st::Width, st::Height, st::Width};
    st::Page page;
    page.selected = 1;
    page.set_allowed(st::Id::Language, 0x1F, 0);
    st::PageText t;
    t.build = "DuskOnVita 00.01 build 1a2b3c4d (2026-10-28)";
    t.disc = "Disc GZ2P01 (Europe)";
    t.opens = "Settings: hold two fingers on the rear touch pad for 1 second";
    const st::Backdrop backdrop{game.data(), 720, 408, 768};
    st::draw_page(c, page, backdrop, t);
    // The backdrop is the game's frame at a quarter, under the left panel: a corner pixel samples
    // game (0,0).
    const uint32_t g00 = game[0];
    assert(pixels[std::size_t(st::Height - 1) * st::Width] != 0 &&
           pixels[0] == twv::ui::mix(0xff000000u | ((g00 >> 2) & 0x3f3f3fu), st::colors::Sidebar, st::colors::SidebarAlpha));
    // Every pixel is opaque, and text was drawn in the title, list, help and footer bands.
    for (uint32_t p : pixels) assert((p >> 24) == 0xff);
    const auto lit = [&](int y0, int y1) {
        int n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < st::Width; ++x) n += pixels[std::size_t(y) * st::Width + x] == st::colors::Text ||
                                                     pixels[std::size_t(y) * st::Width + x] == st::colors::Label ||
                                                     pixels[std::size_t(y) * st::Width + x] == st::colors::Value ||
                                                     pixels[std::size_t(y) * st::Width + x] == twv::ui::palette::Title ||
                                                     pixels[std::size_t(y) * st::Width + x] == st::colors::Help ||
                                                     pixels[std::size_t(y) * st::Width + x] == st::colors::Footer;
        return n;
    };
    // Pixels a glyph covers fully have the text's own colour.
    assert(lit(st::TitleY, st::TitleY + 36) > 100 && lit(st::ListTop, st::ListTop + st::RowHeight * st::VisibleRows) > 1500);
    assert(lit(st::HelpY, st::HelpY + 40) > 60 && lit(st::FooterY, st::Height) > 150);
    // A message takes the help's place, also on the Language entry of a disc that has only one.
    const auto help = [&](uint32_t languages, const char* status) {
        st::Page p;
        p.set_allowed(st::Id::Language, languages, 0);
        p.selected = idx(st::Id::Language);
        p.status = status;
        st::draw_page(c, p, st::Backdrop{}, t);
        return std::vector<uint32_t>(pixels.begin() + st::HelpY * st::Width,
                                     pixels.begin() + (st::HelpY + st::HelpLines * st::HelpLineHeight) * st::Width);
    };
    assert(help(0x1, nullptr) != help(0x1F, nullptr) && help(0x1, st::NotSaved) == help(0x1F, st::NotSaved));
    // Without a game frame: a plain backdrop.
    st::draw_page(c, page, st::Backdrop{}, t);
    assert(pixels[0] == twv::ui::mix(st::colors::Dim, st::colors::Sidebar, st::colors::SidebarAlpha));
    if (ppm) {
        st::draw_page(c, page, backdrop, t);
        std::FILE* f = std::fopen(ppm, "wb");
        assert(f);
        std::fprintf(f, "P6\n%d %d\n255\n", st::Width, st::Height);
        for (uint32_t p : pixels) {
            const unsigned char rgb[3] = {static_cast<unsigned char>(p), static_cast<unsigned char>(p >> 8),
                                          static_cast<unsigned char>(p >> 16)};
            std::fwrite(rgb, 1, 3, f);
        }
        std::fclose(f);
    }
    std::puts("settings_page_test: page drawn opaque over the dimmed game frame, plain without one");
}

// The credit (ui/credit.hpp): under the last section's entries only, above the help, inside the
// panel even with a two-digit version.
void credit(const char* ppm) {
    namespace cr = twv::ui::credit;
    static_assert(st::CreditGap > 0 && st::CreditHeight > 3 * twv::ui::font::Small.lineHeight);
    assert(st::LabelX + cr::line_width(twv::ui::font::Body, "DuskOnVita 10.10.10 by NathanKneT") <= st::ContentRight);
    assert(st::LabelX + twv::ui::text_width(twv::ui::font::Body, cr::Url) <= st::ContentRight);
    assert(st::LabelX + twv::ui::text_width(twv::ui::font::Small, cr::Bugs) <= st::ContentRight);
    std::vector<uint32_t> pixels(std::size_t(st::Width) * st::Height, 0);
    const twv::ui::Canvas c{pixels.data(), st::Width, st::Height, st::Width};
    st::PageText t;
    t.credit = TWV_CREDIT_WHO("0.9.2");
    const auto accent_in_band = [&](const st::Page& page) {
        std::fill(pixels.begin(), pixels.end(), 0u);
        st::draw_page(c, page, st::Backdrop{}, t);
        int rows[st::VisibleRows];
        const int top = st::ListTop + page.visible(rows) * st::RowHeight;
        int n = 0;
        for (int y = top; y < st::HelpY; ++y)
            for (int x = st::ContentX; x < st::ContentRight; ++x)
                n += pixels[std::size_t(y) * st::Width + x] == st::colors::Accent;
        return n;
    };
    st::Page page;
    page.open_section(st::SectionCount - 1);
    int rows[st::VisibleRows];
    assert(st::ListTop + page.visible(rows) * st::RowHeight + st::CreditGap + st::CreditHeight <=
           st::HelpY - st::CreditGap);
    assert(accent_in_band(page) > 150); // the address, in the accent colour
    if (ppm) {
        std::FILE* f = std::fopen(ppm, "wb");
        assert(f);
        std::fprintf(f, "P6\n%d %d\n255\n", st::Width, st::Height);
        for (uint32_t p : pixels) {
            const unsigned char rgb[3] = {static_cast<unsigned char>(p), static_cast<unsigned char>(p >> 8),
                                          static_cast<unsigned char>(p >> 16)};
            std::fwrite(rgb, 1, 3, f);
        }
        std::fclose(f);
    }
    for (int k = 0; k + 1 < st::SectionCount; ++k) {
        st::Page other;
        other.open_section(k);
        int shown[st::VisibleRows];
        if (other.visible(shown) == st::VisibleRows) continue; // a full list: no band left to check
        assert(accent_in_band(other) == 0);
    }
    std::puts("settings_page_test: credit under the last section only, inside the panel");
}
} // namespace

int main(int argc, char** argv) {
    entries();
    navigation();
    sections();
    actions_and_language();
    taps();
    presets();
    repeat();
    gesture();
    storage();
    script();
    drawing(argc > 1 ? argv[1] : nullptr);
    credit(argc > 2 ? argv[2] : nullptr);
    std::puts("settings_page_test: passed");
    return 0;
}
