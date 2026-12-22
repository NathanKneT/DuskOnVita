#pragma once
// Vita runtime receipts: ux0:data/twilight-vita/runtime.jsonl (EventLog lines).
// Callable from any thread and from game-side code: plain C types only, so it is
// safe across the enum-ABI boundary (docs/ARCHITECTURE.md, "Enum ABI").
#include <cstdint>

namespace twv::vita {

constexpr const char* DataRoot = "ux0:data/twilight-vita";
constexpr const char* RuntimeLog = "ux0:data/twilight-vita/runtime.jsonl";
constexpr const char* DefaultDisc = "ux0:data/twilight-vita/game.iso";

// Creates DataRoot and starts the log; the records stay in memory until telemetryQuiet().
void telemetryInit();
// Switch to buffered mode once the game loop runs; flush() at explicit points. Before that each record
// goes to the background writer thread (core 2, lowest priority) as it is made.
void telemetryBuffered(bool buffered);
void telemetryEvent(const char* name, long long value);
void telemetryText(const char* name, const char* text);
void telemetryFlush();
// Flush and wait (bounded, ~3 s) until the background writer has put every
// queued byte on the card. For fault, exit and end-of-run paths.
void telemetrySync();
struct TelemetryStats {
    std::uint64_t writtenBytes=0,writeUs=0,maxWriteUs=0;
    std::uint32_t writes=0,writeFailures=0,overflowFlushes=0,lost=0;
    // Background writer: bytes still queued, producer waits for room, bytes lost
    // to failed card writes. With it, writeUs is writer-thread time, not game time.
    std::uint32_t asyncQueuedBytes=0,asyncWaits=0,asyncLostBytes=0;
    bool async=false;
};
// Snapshot under the same mutex; report it outside the lock, without recursion.
TelemetryStats telemetryStats();
// Called once by main_vita.cpp after the options; until then this boot's records are held in
// memory (error exits flush them). Free play (quiet, --vita-receipts): a runtime.jsonl past 8 MB
// moves to runtime.1.jsonl at boot, and the frame and scene receipts thin out to one window per
// 300 frames. Read from any thread.
constexpr const char* RuntimeLogPrevious = "ux0:data/twilight-vita/runtime.1.jsonl";
constexpr std::uint64_t QuietRotateBytes = 8ull << 20;
constexpr unsigned QuietReceiptFrames = 300;
void telemetryQuiet(bool quiet);
bool telemetryIsQuiet();
// --vita-receipts=brief (hand-played console runs): quiet, with one 30-frame window in every 90
// frames instead of 300, so a 40-second visit to a slow place still gives several windows of
// thread times. frames: a multiple of 30. quietReceiptFrames() is the value in use.
constexpr unsigned BriefReceiptFrames = 90;
void telemetryQuietFrames(unsigned frames);
unsigned quietReceiptFrames();
std::uint64_t processTimeUs();
// std::terminate handler that records the exception (fault_receipts.cpp).
void installFaultReceipts();
// Lines of the game's log that came back too often to be written (patches/dusklight/0098; fault_receipts.cpp).
unsigned logRepeats();

}
