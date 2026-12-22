// Breadcrumbs for the two ways the process ends without a trap stub or a fatal log
// line: std::terminate (an uncaught exception, or one leaving a noexcept function)
// and abort() (newlib assert, libstdc++ internals, any direct call). Both write a
// receipt and flush before the process stops. abort() is wrapped at link time
// (-Wl,--wrap=abort, VitaApp.cmake) so calls from prebuilt libraries are covered too.
// The caller address maps to a function with arm-vita-eabi-addr2line on the ELF.
#include "telemetry.hpp"

#include <psp2/kernel/clib.h>

#include <atomic>
#include <cstdio>
#include <exception>
#include <typeinfo>

extern "C" [[noreturn]] void __real_abort(void);

// Weak: the probes link the runtime without Borealis (then the address is null).
namespace borealis::log {
[[gnu::weak]] void flush(); // borealis/log.hpp; plain signature, no enum crosses
}

extern "C" [[noreturn]] void __wrap_abort(void) {
    char text[64];
    std::snprintf(text, sizeof text, "caller=0x%08lx",
                  static_cast<unsigned long>(reinterpret_cast<unsigned long>(__builtin_return_address(0))));
    sceClibPrintf("twilight-vita: abort() %s\n", text);
    twv::vita::telemetryInit();
    twv::vita::telemetryText("abort", text);
    twv::vita::telemetrySync();
    if (&borealis::log::flush != nullptr) borealis::log::flush(); // after the receipt: the log may be what failed
    __real_abort();
}

// The reason the game gives when it stops itself (Log.fatal; patches/dusklight/0074 hands the text
// over just before the abort above). The log file may never reach the card with that line in it.
extern "C" void twv_vita_fatal_text(const char* text, unsigned size) {
    char line[480];
    std::snprintf(line, sizeof line, "%.*s", static_cast<int>(size < 470 ? size : 470), text ? text : "");
    sceClibPrintf("twilight-vita: fatal: %s\n", line);
    twv::vita::telemetryInit();
    twv::vita::telemetryText("fatal", line);
    twv::vita::telemetrySync();
}

// The game's error lines (patches/dusklight/0074): the first ones of a run are kept as receipts.
// A stop is preceded by a few of them; a run that logs errors all the time must not fill the file.
extern "C" void twv_vita_error_text(const char* text, unsigned size) {
    static unsigned kept = 0;
    if (kept >= 96 || !text) return;
    ++kept;
    char line[480];
    std::snprintf(line, sizeof line, "%.*s", static_cast<int>(size < 470 ? size : 470), text);
    twv::vita::telemetryText("game_error", line);
}

// Its warnings the same way, once the repeats are kept back (patches/dusklight/0098): the log file no longer waits
// for the card at each of them, so these are what is left of the last ones after a crash.
extern "C" void twv_vita_warning_text(const char* text, unsigned size) {
    static unsigned kept = 0;
    if (kept >= 96 || !text) return;
    ++kept;
    char line[480];
    std::snprintf(line, sizeof line, "%.*s", static_cast<int>(size < 470 ? size : 470), text);
    twv::vita::telemetryText("game_warning", line);
}

// Warnings and errors that were not written because they had been already (same patch), for the regular receipts.
static std::atomic<unsigned> sLogRepeats{0};
extern "C" void twv_vita_log_repeat(void) { sLogRepeats.fetch_add(1, std::memory_order_relaxed); }
unsigned twv::vita::logRepeats() { return sLogRepeats.load(std::memory_order_relaxed); }

// Test only (patches/dusklight/0078): which actor is about to execute (phase 0) or draw (1). With a
// file named "breadcrumb" in the data folder each one is printed, so the last line before a fault
// names the actor; the emulator's log keeps the lines. Without the file: one test.
extern "C" void twv_vita_actor_breadcrumb(int name, int phase) {
    static int on = -1;
    if (on < 0) {
        std::FILE* file = std::fopen("ux0:data/twilight-vita/breadcrumb", "rb");
        on = file != nullptr;
        if (file) std::fclose(file);
    }
    if (on) sceClibPrintf("twv-actor %d %d\n", name, phase);
}

namespace twv::vita {
namespace {
[[noreturn]] void onTerminate() {
    char text[224] = "no active exception";
    if (const std::exception_ptr current = std::current_exception()) {
        try {
            std::rethrow_exception(current);
        } catch (const std::exception& e) {
            std::snprintf(text, sizeof text, "%s: %s", typeid(e).name(), e.what());
        } catch (...) {
            std::snprintf(text, sizeof text, "non-std exception");
        }
    }
    sceClibPrintf("twilight-vita: std::terminate: %s\n", text);
    telemetryInit();
    telemetryText("terminate", text);
    telemetrySync();
    if (&borealis::log::flush != nullptr) borealis::log::flush();
    __real_abort();
}
}  // namespace

void installFaultReceipts() { std::set_terminate(onTerminate); }

}  // namespace twv::vita
