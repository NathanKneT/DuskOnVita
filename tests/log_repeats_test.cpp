// The game's log on the memory card (patches/dusklight/0098): the game's own logging.cpp and collision file with
// borealis' real logger, writing into a folder. A warning or an error that comes back is written four times, then
// each time its count doubles; the two range warnings that came at every step of a fight are written once; a warning
// does not flush the file, an error does.
//   log_repeats_test FOLDER
#include "dusk/logging.h"
#include "SSystem/SComponent/c_cc_d.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

// What the test does not take from the game or from borealis.
namespace borealis::io {
std::string fs_path_to_string(const fs::path& path) { return path.string(); }
}
void borealis::cli::StandardOptions::apply_to(log::Options& options) const { options.console = false; }
int gStubs = 0;
void dusk::SendToStubLog(borealis::LogLevel, std::string_view, std::string_view) { ++gStubs; }

std::vector<std::string> gErrors, gWarnings;
std::mutex gTexts; // four threads write at the end
std::atomic<unsigned> gKeptBack{0};
static void keep(std::vector<std::string>& in, const char* text, unsigned size) {
    const std::lock_guard lock(gTexts);
    in.emplace_back(text, size);
}
extern "C" void twv_vita_error_text(const char* text, unsigned size) { keep(gErrors, text, size); }
extern "C" void twv_vita_warning_text(const char* text, unsigned size) { keep(gWarnings, text, size); }
extern "C" void twv_vita_log_repeat(void) { ++gKeptBack; }

static fs::path gFolder;
static std::vector<std::string> lines() {
    std::vector<std::string> out;
    for (const auto& entry : fs::directory_iterator(gFolder / "logs")) {
        std::ifstream file(entry.path());
        for (std::string line; std::getline(file, line);) {
            out.push_back(line);
        }
    }
    return out;
}
static int count(const std::vector<std::string>& in, const char* part) {
    int n = 0;
    for (const std::string& line : in) {
        n += line.find(part) != std::string::npos;
    }
    return n;
}
#define check(x) do { if (!(x)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

int main(int, char** argv) {
    gFolder = argv[1];
    fs::remove_all(gFolder);
    DuskLog.warn("before the start {}", 1); // kept by borealis until the log opens
    dusk::InitializeLogging(gFolder, {});
    check(count(lines(), "File logging initialized") == 1);

    // Not flushed: a warning stays in the program until a line that asks for a flush, or until the buffer is full.
    DuskLog.warn("a warning {}", 12);
    check(count(lines(), "a warning 12") == 0);
    DuskLog.error("an error {}", 34);
    check(count(lines(), "a warning 12") == 1 && count(lines(), "an error 34") == 1);
    check(gErrors == std::vector<std::string>{"an error 34"});
    check((gWarnings == std::vector<std::string>{"before the start 1", "a warning 12"}));

    // The same line with other numbers, 700 times: 1, 2, 3, 4, then 8, 16 .. 512 with the count.
    gWarnings.clear();
    for (int i = 0; i < 700; ++i) {
        DuskLog.warn("out of range: {} at 0x{:08x}, {}", i - 350, 0x81a0b0c0u + i, i * 0.37);
    }
    borealis::log::flush();
    auto all = lines();
    check(count(all, "out of range:") == 4 + 7);
    for (const char* times : {"(8 times so far)", "(16 times so far)", "(512 times so far)"}) {
        check(count(all, times) == 1);
    }
    check(count(all, "(4 times") == 0 && count(all, "(1024 times") == 0);
    check(gWarnings.size() == 11 && gKeptBack == 696);

    // Errors the same way; an info line never. Another text, another module or another level has its own count.
    gKeptBack = 0;
    for (int i = 0; i < 100; ++i) {
        DuskLog.error("no heap for actor {}", i);
        DuskLog.info("a line {}", i);
    }
    static constexpr borealis::Log other{"dusk::other"};
    other.error("no heap for actor 5");
    DuskLog.warn("no heap for actor 6");
    DuskLog.error("no heap for room 7");
    borealis::log::flush();
    all = lines();
    check(count(all, "[ERROR | dusk] no heap for actor") == 4 + 4 && count(all, "(64 times so far)") == 2);
    check(count(all, "[INFO | dusk] a line") == 100);
    check(count(all, "[ERROR | dusk::other] no heap for actor 5") == 1);
    check(count(all, "[WARNING | dusk] no heap for actor 6") == 1);
    check(count(all, "no heap for room 7") == 1 && gKeptBack == 96);

    // More different lines than the table holds: every one of them is still written.
    for (int i = 0; i < 300; ++i) {
        DuskLog.warn("line {}{}{}", char('g' + i % 17), char('g' + i / 17 % 17), char('g' + i / 289));
    }
    // From four threads.
    gKeptBack = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([] { for (int i = 0; i < 1024; ++i) DuskLog.warn("many hands {}", i); });
    }
    for (auto& thread : threads) thread.join();
    borealis::log::flush();
    all = lines();
    check(count(all, "] line ") == 300);
    check(count(all, "many hands") == 4 + 10 && count(all, "(4096 times so far)") == 1 && gKeptBack == 4092);
    check(gStubs == 0);

    // The collision boxes at the edges of the area, as in a fight in the field: the clamp is the same at every step,
    // the line comes once for each of the six.
    cM3dGAab area, box;
    cXyz low(-1000.0f, -1000.0f, -1000.0f), high(1000.0f, 1000.0f, 1000.0f);
    area.Set(&low, &high);
    cCcD_DivideArea divide;
    divide.SetArea(area);
    for (int i = 0; i < 1000; ++i) {
        cCcD_DivideInfo info;
        box.Set(&high, &high); // 32: one past the last
        divide.CalcDivideInfo(&info, box, 0);
        check(info.mXDivInfo == 0x80000000u && info.mYDivInfo == 0x80000000u && info.mZDivInfo == 0x80000000u);
        cXyz below(-5000.0f, -5000.0f, -5000.0f), under(-4000.0f, -4000.0f, -4000.0f);
        box.Set(&below, &under);
        divide.CalcDivideInfo(&info, box, 0);
        check(info.mXDivInfo == 1 && info.mYDivInfo == 1 && info.mZDivInfo == 1);
        box.Set(&low, &high);
        divide.CalcDivideInfo(&info, box, 0);
        check(info.mXDivInfo == 0xFFFFFFFFu);
    }
    borealis::log::flush();
    all = lines();
    for (const char* axis : {"xDiv", "yDiv", "zDiv"}) {
        for (const char* var : {"var1", "var3"}) {
            const std::string text = std::string(axis) + " " + var + " out of range";
            check(count(all, text.c_str()) == 1);
        }
    }
    std::puts("log repeats passed: 700 warnings in 11 lines, 1000 steps at the edge in 6");
    return 0;
}
