// The game's config.json when the memory card refuses a rename (patches/dusklight/0051 and 0101): the replacement and
// the start's choice of file, cut from the patched src/dusk/config.cpp by tools/host_tests.sh. Whatever is refused, one
// complete file is left, and the next start reads it.
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

static int gRefuse = 0; // how many renames from now on are refused
namespace std::filesystem {
static void twv_rename(const path& from, const path& to, error_code& ec) {
    if (gRefuse > 0) --gRefuse, ec = make_error_code(errc::file_exists);
    else rename(from, to, ec);
}
} // namespace std::filesystem
namespace fmt { using std::format; }
namespace borealis::io { static std::string fs_path_to_string(const std::filesystem::path& p) { return p.string(); } }

static std::filesystem::path gConfig;
static std::string gRead; // the file the start read
static std::filesystem::path GetConfigJsonPath() { return gConfig; }
static void load_from_file_name(const char* path) { gRead = std::filesystem::path(path).filename().string(); }

#define rename twv_rename
#include "config_replace.inc"
#undef rename

static std::string text(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

int main(int, char** argv) {
    namespace fs = std::filesystem;
    const fs::path folder = argv[1];
    for (const bool blocked : {false, true}) // the old file cannot be removed either (here, a folder with something in it)
        for (int refuse = 0; refuse < 3; ++refuse) {
            if (blocked && !refuse) continue;
            fs::remove_all(folder);
            fs::create_directories(folder);
            gConfig = folder / "config.json";
            if (blocked) fs::create_directories(gConfig / "old");
            else std::ofstream(gConfig) << "old";
            const fs::path fresh = GetTempConfigJsonPath(gConfig);
            assert(fresh.filename() == ".config.json.tmp" && fresh.parent_path() == folder);
            std::ofstream(fresh) << "new";
            gRefuse = refuse;
            bool failed = false;
            try {
                ReplaceFile(fresh, gConfig);
            } catch (const std::system_error&) {
                failed = true;
            }
            gRefuse = 0;
            load_from_user_preferences();
            if (blocked) assert(failed && fs::exists(gConfig / "old") && !fs::exists(fresh) && gRead == "config.json");
            else if (refuse < 2) assert(!failed && text(gConfig) == "new" && !fs::exists(fresh) && gRead == "config.json");
            else assert(failed && !fs::exists(gConfig) && text(fresh) == "new" && gRead == ".config.json.tmp");
        }
    // Nothing yet, and an old temporary file beside a good config.json.
    fs::remove_all(folder);
    fs::create_directories(folder);
    load_from_user_preferences();
    assert(gRead == "config.json");
    std::ofstream(GetTempConfigJsonPath(gConfig)) << "stale";
    std::ofstream(gConfig) << "good";
    gRead.clear();
    load_from_user_preferences();
    assert(gRead == "config.json");
    std::puts("config_replace_test ok: a refused rename never loses the settings");
}
