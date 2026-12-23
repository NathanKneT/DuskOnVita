#pragma once
// Port-only player settings, changed on the settings page (ui/settings_page.hpp): render size,
// performance mode, FPS counter and the gesture that opens the page. Game settings (prompts, gyro,
// camera, language, confirm button) stay in Dusklight's config.json (dusk/settings_bridge.cpp).
//
// File: ux0:data/twilight-vita/vita_settings.json, a flat JSON object. Only the values the player
// chose are written, as Dusklight writes only its Value layer: a built-in default that changes later
// still reaches a player who never chose. Written atomically: a temporary file, then a rename (if the
// rename cannot replace the old file, it is removed first; a reader that finds only the temporary
// file reads that).
//
// Precedence (main_vita.cpp, at start): an option typed in args.txt wins; then this file; then the
// built-in default. A sequence.txt run (bench and test lines) starts without the file's values, so a
// player's choice never changes a measurement; the settings page still gets them (start_settings), so
// a change made there during such a run is saved with the player's other choices.
//   renderScale  50 | 67 | 75 | 100   the play profile's render size (--vita-gxm-scale), default 75
//   performance  "normal" | "battery" normal: 444 MHz (--vita-clocks=legacy444, the default);
//                                     battery: the console's own clocks (--vita-clocks=system)
//   showFps      true | false         a frames-per-second counter (GXM renderer), default false
//   openGesture  "rear" | "front" | "both"   default rear
//   minimap      true | false         the minimap in play (--vita-fast-unseen-map=off with the play
//                                     profile), default true (a file from before 0.9.5 has no such line)
// SDK-free; host-tested (tests/settings_page_test.cpp, tests/clock_entry_test.cpp).
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace twv::vita {

constexpr const char* VitaSettingsFile = "ux0:data/twilight-vita/vita_settings.json";
constexpr const char* VitaSettingsTemp = "ux0:data/twilight-vita/vita_settings.json.tmp";
constexpr std::size_t VitaSettingsLimit = 4096;

enum class OpenGesture : uint8_t { Rear, Front, Both };
constexpr const char* OpenGestureNames[] = {"rear", "front", "both"};
constexpr const char* CrowdNames[] = {"full", "half", "low"};

struct VitaSettings {
    int renderScale = 75;      // 50, 67, 75 or 100
    bool batterySaver = false; // false: 444 MHz (legacy444); true: the console's own clocks (system)
    bool showFps = false;
    // Both by default: the rear hold, or three fingers on the screen if the rear pad gets in the way.
    OpenGesture gesture = OpenGesture::Both;
    // Speed-ups (runtime/visual_skips.hpp), off by default: skip the unseen tick's draw, still
    // off-screen animals, resting animals far away, Castle Town's crowd (0 full, 1 half, 2 low).
    bool skipUnseen = false, stillAnimals = false, restingAnimals = false;
    int crowd = 0;
    // The minimap in play (runtime/fast_painter.hpp, unseen-map), as the original shows it.
    bool minimap = true;
    // Chosen by the player (written to the file); the others follow the built-in defaults.
    bool renderScaleSet = false, performanceSet = false, showFpsSet = false, gestureSet = false;
    bool skipUnseenSet = false, stillAnimalsSet = false, restingAnimalsSet = false, crowdSet = false;
    bool minimapSet = false;
    // The settings page's copy when the file was there and could not be read at start: it only holds what was
    // changed on the page (save_page_settings).
    bool unread = false;

    bool any_set() const {
        return renderScaleSet || performanceSet || showFpsSet || gestureSet || skipUnseenSet || stillAnimalsSet ||
               restingAnimalsSet || crowdSet || minimapSet;
    }
};

inline bool valid_render_scale(long v) { return v == 50 || v == 67 || v == 75 || v == 100; }

namespace detail {
inline const char* skip_space(const char* p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    return p;
}
// The value text after "key": at the top level of the object (no nesting is expected), or nullptr.
inline const char* json_value(const char* text, const char* key) {
    const std::size_t keyLen = std::strlen(key);
    int depth = 0;
    for (const char* p = text; *p; ++p) {
        if (*p == '{' || *p == '[') { ++depth; continue; }
        if (*p == '}' || *p == ']') { --depth; continue; }
        if (*p != '"') continue;
        const char* start = p + 1;
        const char* q = start;
        while (*q && *q != '"') q += (*q == '\\' && q[1]) ? 2 : 1;
        if (!*q) return nullptr;
        const char* after = skip_space(q + 1);
        if (*after == ':' && depth == 1 && std::size_t(q - start) == keyLen && std::strncmp(start, key, keyLen) == 0)
            return skip_space(after + 1);
        p = q;
    }
    return nullptr;
}
inline bool json_long(const char* v, long& out) {
    if (!v) return false;
    const bool negative = *v == '-';
    const char* p = negative ? v + 1 : v;
    if (*p < '0' || *p > '9') return false;
    long n = 0;
    for (; *p >= '0' && *p <= '9'; ++p) {
        if (n > 1000000L) return false;
        n = n * 10 + (*p - '0');
    }
    if (*p == '.' || *p == 'e' || *p == 'E') return false;
    out = negative ? -n : n;
    return true;
}
inline bool json_bool(const char* v, bool& out) {
    if (!v) return false;
    if (std::strncmp(v, "true", 4) == 0) { out = true; return true; }
    if (std::strncmp(v, "false", 5) == 0) { out = false; return true; }
    return false;
}
// A short string without escapes.
inline bool json_word(const char* v, char* out, std::size_t size) {
    if (!v || *v != '"') return false;
    std::size_t n = 0;
    for (const char* p = v + 1; *p; ++p) {
        if (*p == '"') { out[n] = 0; return true; }
        if (*p == '\\' || n + 1 >= size) return false;
        out[n++] = *p;
    }
    return false;
}
} // namespace detail

// Reads the file's text. Unknown keys are ignored; a known key with a bad value is ignored and
// counted in `problems` (the receipt says so); the built-in default stays for it.
inline VitaSettings parse_vita_settings(const char* text, int* problems = nullptr) {
    using namespace detail;
    VitaSettings s;
    int bad = 0;
    if (!text) text = "";
    const char* p = skip_space(text);
    if (*p && *p != '{') ++bad;
    else if (*p) {
        long n = 0;
        bool b = false;
        char word[16];
        if (const char* v = json_value(p, "renderScale")) {
            if (json_long(v, n) && valid_render_scale(n)) { s.renderScale = int(n); s.renderScaleSet = true; }
            else ++bad;
        }
        if (const char* v = json_value(p, "performance")) {
            if (json_word(v, word, sizeof word) && (std::strcmp(word, "normal") == 0 || std::strcmp(word, "battery") == 0)) {
                s.batterySaver = std::strcmp(word, "battery") == 0;
                s.performanceSet = true;
            } else ++bad;
        }
        if (const char* v = json_value(p, "showFps")) {
            if (json_bool(v, b)) { s.showFps = b; s.showFpsSet = true; }
            else ++bad;
        }
        if (const char* v = json_value(p, "openGesture")) {
            bool ok = json_word(v, word, sizeof word);
            int g = -1;
            for (int i = 0; ok && i < 3; ++i)
                if (std::strcmp(word, OpenGestureNames[i]) == 0) g = i;
            if (g >= 0) { s.gesture = OpenGesture(g); s.gestureSet = true; }
            else ++bad;
        }
        if (const char* v = json_value(p, "skipUnseenFrames")) {
            if (json_bool(v, b)) { s.skipUnseen = b; s.skipUnseenSet = true; }
            else ++bad;
        }
        if (const char* v = json_value(p, "stillAnimals")) {
            if (json_bool(v, b)) { s.stillAnimals = b; s.stillAnimalsSet = true; }
            else ++bad;
        }
        if (const char* v = json_value(p, "restingAnimals")) {
            if (json_bool(v, b)) { s.restingAnimals = b; s.restingAnimalsSet = true; }
            else ++bad;
        }
        if (const char* v = json_value(p, "crowd")) {
            bool ok = json_word(v, word, sizeof word);
            int c = -1;
            for (int i = 0; ok && i < 3; ++i)
                if (std::strcmp(word, CrowdNames[i]) == 0) c = i;
            if (c >= 0) { s.crowd = c; s.crowdSet = true; }
            else ++bad;
        }
        if (const char* v = json_value(p, "minimap")) {
            if (json_bool(v, b)) { s.minimap = b; s.minimapSet = true; }
            else ++bad;
        }
    }
    if (problems) *problems = bad;
    return s;
}

// The file's text for the chosen values only ("{}" when none). Returns the length, or 0 if `size`
// is too small.
inline std::size_t format_vita_settings(const VitaSettings& s, char* out, std::size_t size) {
    std::size_t used = 0;
    bool first = true;
    const auto put = [&](const char* text) {
        const std::size_t n = std::strlen(text);
        if (used + n + 1 > size) { used = size; return; }
        std::memcpy(out + used, text, n);
        used += n;
        out[used] = 0;
    };
    const auto key = [&](const char* name) {
        put(first ? "{\n    \"" : ",\n    \"");
        put(name);
        put("\": ");
        first = false;
    };
    if (size == 0) return 0;
    out[0] = 0;
    char number[16];
    if (s.renderScaleSet) {
        key("renderScale");
        std::snprintf(number, sizeof number, "%d", s.renderScale);
        put(number);
    }
    if (s.performanceSet) { key("performance"); put(s.batterySaver ? "\"battery\"" : "\"normal\""); }
    if (s.showFpsSet) { key("showFps"); put(s.showFps ? "true" : "false"); }
    if (s.gestureSet) {
        key("openGesture");
        put("\"");
        put(OpenGestureNames[int(s.gesture)]);
        put("\"");
    }
    if (s.skipUnseenSet) { key("skipUnseenFrames"); put(s.skipUnseen ? "true" : "false"); }
    if (s.stillAnimalsSet) { key("stillAnimals"); put(s.stillAnimals ? "true" : "false"); }
    if (s.restingAnimalsSet) { key("restingAnimals"); put(s.restingAnimals ? "true" : "false"); }
    if (s.crowdSet) {
        key("crowd");
        put("\"");
        put(CrowdNames[s.crowd]);
        put("\"");
    }
    if (s.minimapSet) { key("minimap"); put(s.minimap ? "true" : "false"); }
    put(first ? "{}\n" : "\n}\n");
    return used >= size ? 0 : used;
}

// Reads `path` (or, when it is missing, `temp`: a write interrupted between removing the old file
// and renaming the new one). Returns 1 read, 0 no file, -1 too large or a read error, -2 it could not be
// opened and may be there.
inline int read_vita_settings(const char* path, const char* temp, VitaSettings& out, int* problems = nullptr) {
    if (problems) *problems = 0;
    errno = 0;
    FILE* file = std::fopen(path, "rb");
    if (!file && errno == ENOENT && temp) {
        errno = 0;
        file = std::fopen(temp, "rb");
    }
    if (!file) return errno == ENOENT ? 0 : -2;
    char text[VitaSettingsLimit + 1];
    const std::size_t n = std::fread(text, 1, VitaSettingsLimit, file);
    const bool tooLong = n == VitaSettingsLimit && std::fgetc(file) != EOF;
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (tooLong || failed) return -1;
    text[n] = 0;
    out = parse_vita_settings(text, problems);
    return 1;
}

// The settings at start: `used` for this run, `page` for the settings page, which writes the whole file
// when a value changes. Both are the file's, except that a sequence.txt run uses none of them.
struct StartSettings {
    VitaSettings used, page;
    int read = 0; // read_vita_settings' result
    int problems = 0;
};
inline StartSettings start_settings(bool sequenceRun, const char* path, const char* temp) {
    StartSettings s;
    s.read = read_vita_settings(path, temp, s.page, &s.problems);
    if (s.read < 0) {
        s.page = {};
        s.page.unread = true;
    }
    if (!sequenceRun) s.used = s.page;
    return s;
}

// Writes the chosen values: `temp`, then renamed over `path`. Where a rename cannot replace an
// existing file, the old file is removed and the rename tried once more. True when `path` holds
// the new text. If the old file is gone and `temp` cannot take its place, `temp` stays: the next
// read uses it. False: the settings saved last, or these, are still in one of the two files.
// The console's own rename removes the old file first, even with nothing to rename.
inline bool write_vita_settings(const VitaSettings& s, const char* path, const char* temp) {
    char text[VitaSettingsLimit];
    const std::size_t n = format_vita_settings(s, text, sizeof text);
    if (!n) return false;
    // 1 there, 0 not there, -1 the system does not say (no free descriptor, a read error).
    const auto look = [](const char* name) {
        errno = 0;
        FILE* f = std::fopen(name, "rb");
        if (f) std::fclose(f);
        return f ? 1 : errno == ENOENT ? 0 : -1;
    };
    // An earlier write left the settings under the temporary name: back to their own before anything is
    // written there. While that fails, or while it is not known, nothing is touched.
    const int file_there = look(path);
    if (file_there < 0) return false;
    if (!file_there) {
        const int temp_there = look(temp);
        if (temp_there < 0 || (temp_there && std::rename(temp, path) != 0)) return false;
    }
    FILE* file = std::fopen(temp, "wb");
    if (!file) return false;
    bool ok = std::fwrite(text, 1, n, file) == n;
    ok = std::fflush(file) == 0 && ok;
    ok = std::fclose(file) == 0 && ok;
    if (!ok) {
        std::remove(temp);
        return false;
    }
    if (std::rename(temp, path) == 0) return true;
    std::remove(path);
    if (std::rename(temp, path) == 0) return true;
    if (look(path) == 1) std::remove(temp);
    return false;
}

// The settings page's save. After a start that could not read the file, what it holds is read now, and what was
// changed on the page goes over it. A file that opens and still cannot be read is replaced; one that does not open
// is left alone.
inline bool save_page_settings(VitaSettings& page, const char* path, const char* temp) {
    VitaSettings file;
    const int read = page.unread ? read_vita_settings(path, temp, file) : 0;
    if (read == -2) return false;
    if (read == 1) {
        const auto keep = [](bool& set, auto& value, bool fileSet, const auto& fileValue) {
            if (set) return;
            set = fileSet;
            value = fileValue;
        };
        keep(page.renderScaleSet, page.renderScale, file.renderScaleSet, file.renderScale);
        keep(page.performanceSet, page.batterySaver, file.performanceSet, file.batterySaver);
        keep(page.showFpsSet, page.showFps, file.showFpsSet, file.showFps);
        keep(page.gestureSet, page.gesture, file.gestureSet, file.gesture);
        keep(page.skipUnseenSet, page.skipUnseen, file.skipUnseenSet, file.skipUnseen);
        keep(page.stillAnimalsSet, page.stillAnimals, file.stillAnimalsSet, file.stillAnimals);
        keep(page.restingAnimalsSet, page.restingAnimals, file.restingAnimalsSet, file.restingAnimals);
        keep(page.crowdSet, page.crowd, file.crowdSet, file.crowd);
        keep(page.minimapSet, page.minimap, file.minimapSet, file.minimap);
    }
    page.unread = false;
    return write_vita_settings(page, path, temp);
}

} // namespace twv::vita
