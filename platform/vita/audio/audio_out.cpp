// SceAudioOut side of the Vita audio output (audio_out.hpp). SDK domain: built with
// the toolchain's short enums and exchanging only plain types with Dusklight.
//
// Design verified on a Vita 1000 in an earlier Vita project by the same author: one kernel
// worker thread owns the port and blocks in
// sceAudioOutOutput, which returns when the previous buffer has been consumed, so
// two device buffers alternate. Differences: 48 kHz on the MAIN port (Dusklight's
// DSP rate), and pull rendering of F32 frames that are converted to S16 here.
// SDK out-parameter rule (from a data abort on a Vita 1000): every pointer handed to the SDK
// points at word-sized storage (volume array, thread argument, wait timeout).
#include "audio_out.hpp"
#include "audio/fast_mix.hpp"
#include "runtime/fast_actors.hpp"
#include "runtime/telemetry.hpp"

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace twv::vita::audio {
namespace {

static_assert(sizeof(int) == 4 && sizeof(SceUInt) == 4, "volume words and wait timeout");

constexpr int kFrames = 512;    // per device buffer: 10.7 ms at 48 kHz (a multiple of 64, as the port requires)
constexpr int kChannels = 2;
constexpr SceUInt kJoinTimeoutUs = 2000000;
// Core 2, below the game's threads in importance but above loaders (PORT_DESIGN 3.3).
constexpr int kPriority = 0x10000100;
// --vita-audio-priority=high: 16 steps above the priority of the thread that opens the port (the
// game's main thread, at the default), as an absolute value like the timing and telemetry threads
// use. Lower numbers are higher priorities; 64 is the highest a user thread may have.
constexpr int kHighPrioritySteps = 16;
constexpr int kAffinity = 0x40000; // SCE_KERNEL_CPU_MASK_USER_2
constexpr int kLastCore = 0x80000; // --vita-audio-core=3
constexpr int kStackSize = 256 * 1024; // the DSP render (64 voices, reverb) runs on this thread

struct State {
    int port = -1;
    SceUID thread = -1;
    PullFn pull = nullptr;
    std::atomic<bool> running{false};
    std::atomic<bool> paused{true};
    // FIFO of interleaved F32 samples, touched only by the worker (put() runs inside pull()).
    std::vector<float> fifo;
    std::size_t fifoRead = 0;
    alignas(64) std::int16_t device[2][kFrames * kChannels]{};
    std::atomic<std::uint32_t> buffers{0}, late{0}, maxRenderUs{0}, silent{0};
    std::atomic<std::int32_t> deviceError{0};
    std::atomic<std::uint64_t> renderWallUs{0}, renderRunClocks{0}, lateWallUs{0}, lateRunClocks{0};
    std::atomic<bool> highPriority{false};
    std::atomic<bool> lastCore{false};
    std::atomic<bool> subframePull{false};
    std::atomic<std::uint32_t> pulls{0}, buffersWithoutPull{0}, renderHist[8];
    std::atomic<std::uint64_t> putFrames{0};
    std::atomic<std::uint64_t> subframes{0}, voiceSubframes{0}, driverUs{0}, mixUs{0}, restUs{0};
    std::atomic<std::uint64_t> mixTimed{0}, mixStageUs[5], mixVoices{0}, mixBiquads{0}, mixInput{0};
    std::atomic<std::uint32_t> fpscr{0};
    struct Waits { std::atomic<std::uint64_t> count{0}, us{0}; std::atomic<std::uint32_t> maxUs{0}; };
    Waits stepWaits, otherWaits, soundWaits, gaveWay;
    std::atomic<bool> gameStep{false};     // the game's thread is in its sound step
    std::atomic<std::int32_t> gameThread{-1}, waiting{0}; // waiting: threads that wait for the lock
    unsigned giveWayLeft = 0;              // of this device buffer (worker only)
};
State gState;

void waited(State::Waits& waits, std::uint32_t us) {
    waits.count.fetch_add(1, std::memory_order_relaxed);
    waits.us.fetch_add(us, std::memory_order_relaxed);
    if (us > waits.maxUs.load(std::memory_order_relaxed)) waits.maxUs.store(us, std::memory_order_relaxed);
}

// The calling thread's run clocks so far (kernel units), 0 when unavailable.
std::uint64_t run_clocks() {
    SceKernelThreadInfo info{};
    info.size = sizeof info;
    return sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) == 0 ? static_cast<std::uint64_t>(info.runClocks) : 0;
}

std::int16_t to_s16(float v) {
    if (!(v == v)) return 0; // NaN
    const float scaled = std::clamp(v, -1.0f, 1.0f) * 32767.0f;
    return static_cast<std::int16_t>(std::lrintf(scaled));
}

// Fills one device buffer from the FIFO, pulling more frames first if needed.
void render(std::int16_t* out) {
    constexpr std::size_t want = kFrames * kChannels;
    gState.giveWayLeft = GiveWayUs;
    if (gState.fifo.size() - gState.fifoRead >= want) gState.buffersWithoutPull.fetch_add(1, std::memory_order_relaxed);
    while (gState.fifo.size() - gState.fifoRead < want) {
        const std::size_t have = gState.fifo.size() - gState.fifoRead;
        const std::size_t before = gState.fifo.size();
        gState.pulls.fetch_add(1, std::memory_order_relaxed);
        gState.pull(static_cast<int>((want - have) * sizeof(float)));
        if (gState.fifo.size() == before) {
            // The renderer produced nothing: pad with silence rather than spin.
            gState.fifo.resize(gState.fifoRead + want, 0.0f);
        }
    }
    const float* in = gState.fifo.data() + gState.fifoRead;
    const int fast = twv_vita_fast_actor_mode(FastSoundMix);
    static_assert(want % 8 == 0);
    if (fast == FastActorOn) {
        mix::toDevice(in, out, want);
    } else {
        for (std::size_t i = 0; i < want; ++i) {
            out[i] = to_s16(in[i]);
        }
        static unsigned serial = 0;
        if (fast == FastActorVerify && (++serial & 15) == 0) {
            alignas(16) static std::int16_t same[want];
            mix::toDevice(in, same, want);
            twv_vita_fast_actor_count(FastSoundMix, 0, std::memcmp(same, out, sizeof same) != 0);
        }
    }
    gState.fifoRead += want;
    if (gState.fifoRead == gState.fifo.size()) {
        gState.fifo.clear();
        gState.fifoRead = 0;
    } else if (gState.fifoRead > 16 * want) {
        gState.fifo.erase(gState.fifo.begin(), gState.fifo.begin() + static_cast<std::ptrdiff_t>(gState.fifoRead));
        gState.fifoRead = 0;
    }
}

int worker(SceSize, void*) {
    constexpr std::uint64_t bufferUs = 1000000ull * kFrames / 48000;
    {
        // Whether this thread flushes denormals to zero (bit 24) decides what a decaying filter
        // costs; reported with the sound receipts.
        unsigned fpscr = 0;
        asm volatile("vmrs %0, fpscr" : "=r"(fpscr));
        gState.fpscr.store(fpscr, std::memory_order_relaxed);
    }
    int which = 0;
    while (gState.running.load(std::memory_order_acquire)) {
        std::int16_t* out = gState.device[which];
        if (gState.paused.load(std::memory_order_acquire)) {
            std::memset(out, 0, sizeof gState.device[which]);
            gState.silent.fetch_add(1, std::memory_order_relaxed);
        } else {
            const std::uint64_t clocks = run_clocks();
            const std::uint64_t start = processTimeUs();
            render(out);
            const auto took = static_cast<std::uint32_t>(processTimeUs() - start);
            const std::uint64_t ran = run_clocks() - clocks;
            if (took > gState.maxRenderUs.load(std::memory_order_relaxed)) {
                gState.maxRenderUs.store(took, std::memory_order_relaxed);
            }
            gState.renderWallUs.fetch_add(took, std::memory_order_relaxed);
            const unsigned bin = took < 2000 ? 0 : took < 4000 ? 1 : took < 6000 ? 2 : took < 8000 ? 3 :
                                 took <= bufferUs ? 4 : took < 13000 ? 5 : took < 16000 ? 6 : 7;
            gState.renderHist[bin].fetch_add(1, std::memory_order_relaxed);
            gState.renderRunClocks.fetch_add(ran, std::memory_order_relaxed);
            if (took > bufferUs) {
                gState.late.fetch_add(1, std::memory_order_relaxed);
                gState.lateWallUs.fetch_add(took, std::memory_order_relaxed);
                gState.lateRunClocks.fetch_add(ran, std::memory_order_relaxed);
            }
        }
        const int rc = sceAudioOutOutput(gState.port, out);
        if (rc < 0) {
            gState.deviceError.store(rc, std::memory_order_relaxed);
            break;
        }
        gState.buffers.fetch_add(1, std::memory_order_relaxed);
        which ^= 1;
    }
    return 0;
}

}  // namespace

bool open(int sampleRate, int channels, PullFn pull) {
    if (gState.port >= 0 || pull == nullptr || sampleRate != 48000 || channels != kChannels) {
        return false;
    }
    const int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, kFrames, sampleRate, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) {
        telemetryEvent("audio_open_error", port);
        return false;
    }
    int volume[2] = {SCE_AUDIO_OUT_MAX_VOL, SCE_AUDIO_OUT_MAX_VOL}; // master volume is applied by the DSP
    sceAudioOutSetVolume(port, static_cast<SceAudioOutChannelFlag>(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH),
                         volume);
    const bool high = gState.highPriority.load(std::memory_order_relaxed);
    const int opener = sceKernelGetThreadCurrentPriority();
    const int priority = !high || opener < 64 + kHighPrioritySteps ? kPriority : opener - kHighPrioritySteps;
    SceUID thread = -1;
    if (gState.lastCore.load(std::memory_order_relaxed)) {
        thread = sceKernelCreateThread("twv_audio_out", worker, priority, kStackSize, 0, kLastCore, nullptr);
        telemetryEvent("audio_core_3", thread < 0 ? thread : 1); // refused: 0x80028025
    }
    if (thread < 0) thread = sceKernelCreateThread("twv_audio_out", worker, priority, kStackSize, 0, kAffinity, nullptr);
    if (thread < 0) {
        telemetryEvent("audio_thread_error", thread);
        sceAudioOutReleasePort(port);
        return false;
    }
    gState.port = port;
    gState.thread = thread;
    gState.pull = pull;
    gState.fifo.clear();
    gState.fifo.reserve(kFrames * kChannels * 8);
    gState.fifoRead = 0;
    gState.paused.store(true, std::memory_order_release);
    gState.running.store(true, std::memory_order_release);
    if (sceKernelStartThread(thread, 0, nullptr) < 0) {
        gState.running.store(false, std::memory_order_release);
        sceKernelDeleteThread(thread);
        sceAudioOutReleasePort(port);
        gState.port = -1;
        gState.thread = -1;
        return false;
    }
    telemetryEvent("audio_open_hz", sampleRate);
    telemetryEvent("audio_opener_priority", opener);
    telemetryEvent("audio_priority", priority);
    return true;
}

void put(const float* interleaved, std::size_t bytes) {
    const std::size_t count = bytes / sizeof(float);
    gState.fifo.insert(gState.fifo.end(), interleaved, interleaved + count);
    gState.putFrames.fetch_add(count / kChannels, std::memory_order_relaxed);
}

void resume() { gState.paused.store(false, std::memory_order_release); }
void pause() { gState.paused.store(true, std::memory_order_release); }
bool isOpen() { return gState.port >= 0; }

void close() {
    if (gState.port < 0) {
        return;
    }
    gState.running.store(false, std::memory_order_release);
    SceUInt timeout = kJoinTimeoutUs;
    if (sceKernelWaitThreadEnd(gState.thread, nullptr, &timeout) < 0) {
        // Stuck in a device call: leave the thread and port to process exit rather
        // than free state it may still touch.
        telemetryEvent("audio_close_timeout", 1);
        return;
    }
    sceKernelDeleteThread(gState.thread);
    sceAudioOutOutput(gState.port, nullptr); // waits for the buffer in flight
    sceAudioOutReleasePort(gState.port);
    gState.port = -1;
    gState.thread = -1;
    gState.pull = nullptr;
    const Stats s = stats();
    telemetryEvent("audio_buffers", s.buffers);
    telemetryEvent("audio_late_buffers", s.late);
    telemetryEvent("audio_max_render_us", s.maxRenderUs);
}

Stats stats() {
    Stats s;
    s.buffers = gState.buffers.load(std::memory_order_relaxed);
    s.late = gState.late.load(std::memory_order_relaxed);
    s.maxRenderUs = gState.maxRenderUs.load(std::memory_order_relaxed);
    s.silentBuffers = gState.silent.load(std::memory_order_relaxed);
    s.deviceError = gState.deviceError.load(std::memory_order_relaxed);
    s.renderWallUs = gState.renderWallUs.load(std::memory_order_relaxed);
    s.renderRunClocks = gState.renderRunClocks.load(std::memory_order_relaxed);
    s.lateWallUs = gState.lateWallUs.load(std::memory_order_relaxed);
    s.lateRunClocks = gState.lateRunClocks.load(std::memory_order_relaxed);
    s.pulls = gState.pulls.load(std::memory_order_relaxed);
    s.buffersWithoutPull = gState.buffersWithoutPull.load(std::memory_order_relaxed);
    s.putFrames = gState.putFrames.load(std::memory_order_relaxed);
    for (int i = 0; i < 8; ++i) s.renderHist[i] = gState.renderHist[i].load(std::memory_order_relaxed);
    s.subframes = gState.subframes.load(std::memory_order_relaxed);
    s.voiceSubframes = gState.voiceSubframes.load(std::memory_order_relaxed);
    s.driverUs = gState.driverUs.load(std::memory_order_relaxed);
    s.mixUs = gState.mixUs.load(std::memory_order_relaxed);
    s.restUs = gState.restUs.load(std::memory_order_relaxed);
    s.mixTimed = gState.mixTimed.load(std::memory_order_relaxed);
    for (int i = 0; i < 5; ++i) s.mixStageUs[i] = gState.mixStageUs[i].load(std::memory_order_relaxed);
    s.mixVoices = gState.mixVoices.load(std::memory_order_relaxed);
    s.mixBiquads = gState.mixBiquads.load(std::memory_order_relaxed);
    s.mixInput = gState.mixInput.load(std::memory_order_relaxed);
    s.fpscr = gState.fpscr.load(std::memory_order_relaxed);
    const auto waits = [](const State::Waits& from) {
        return Stats::Waits{from.count.load(std::memory_order_relaxed), from.us.load(std::memory_order_relaxed),
                            from.maxUs.load(std::memory_order_relaxed)};
    };
    s.stepWaits = waits(gState.stepWaits), s.otherWaits = waits(gState.otherWaits);
    s.soundWaits = waits(gState.soundWaits), s.gaveWay = waits(gState.gaveWay);
    return s;
}
void setHighPriority(bool on) { gState.highPriority.store(on, std::memory_order_relaxed); }
bool highPriority() { return gState.highPriority.load(std::memory_order_relaxed); }
void setLastCore(bool on) { gState.lastCore.store(on, std::memory_order_relaxed); }
void setSubframePull(bool on) { gState.subframePull.store(on, std::memory_order_relaxed); }
bool subframePull() { return gState.subframePull.load(std::memory_order_relaxed); }
std::int32_t threadId() { return gState.thread; }

}  // namespace twv::vita::audio

// patches/dusklight/0071 (DuskAudioSystem.cpp, on the audio thread, measurement only): the clock
// and one rendered subframe's split.
extern "C" unsigned long long twv_vita_audio_clock_us(void) { return twv::vita::processTimeUs(); }
extern "C" void twv_vita_audio_split(unsigned driverUs, unsigned mixUs, unsigned restUs, unsigned voices) {
    using twv::vita::audio::gState;
    gState.subframes.fetch_add(1, std::memory_order_relaxed);
    gState.voiceSubframes.fetch_add(voices, std::memory_order_relaxed);
    gState.driverUs.fetch_add(driverUs, std::memory_order_relaxed);
    gState.mixUs.fetch_add(mixUs, std::memory_order_relaxed);
    gState.restUs.fetch_add(restUs, std::memory_order_relaxed);
}

// patches/dusklight/0072 (DuskDsp.cpp, on the audio thread, measurement only): one timed subframe.
extern "C" void twv_vita_audio_mix_split(const unsigned* us, unsigned voices, unsigned biquads, unsigned inputSamples) {
    using twv::vita::audio::gState;
    gState.mixTimed.fetch_add(1, std::memory_order_relaxed);
    for (int i = 0; i < 5; ++i) gState.mixStageUs[i].fetch_add(us[i], std::memory_order_relaxed);
    gState.mixVoices.fetch_add(voices, std::memory_order_relaxed);
    gState.mixBiquads.fetch_add(biquads, std::memory_order_relaxed);
    gState.mixInput.fetch_add(inputSamples, std::memory_order_relaxed);
}

// patches/dusklight/0067 (DuskAudioSystem.cpp, on the audio thread): 1 with --vita-audio-pull=subframe.
extern "C" int twv_vita_audio_subframe_pull(void) { return twv::vita::audio::subframePull() ? 1 : 0; }

// patches/dusklight/0100. JASCriticalSection.cpp, only when the lock is taken: 1 before the wait, 0 after it
// with its length.
extern "C" void twv_vita_audio_lock_wait(int begins, unsigned us) {
    using namespace twv::vita::audio;
    gState.waiting.fetch_add(begins ? 1 : -1, std::memory_order_acq_rel);
    if (begins) return;
    const std::int32_t self = sceKernelGetThreadId();
    waited(self == gState.thread ? gState.soundWaits :
           self == gState.gameThread.load(std::memory_order_relaxed) && gState.gameStep.load(std::memory_order_relaxed) ?
           gState.stepWaits : gState.otherWaits, us);
}
// m_Do_audio.cpp, around the game's sound step.
extern "C" void twv_vita_audio_game_step(int begins) {
    using namespace twv::vita::audio;
    if (begins) gState.gameThread.store(sceKernelGetThreadId(), std::memory_order_relaxed);
    gState.gameStep.store(begins != 0, std::memory_order_release);
}
// DuskAudioSystem.cpp, on the sound thread before each subframe, without the lock.
extern "C" void twv_vita_audio_give_way(void) {
    using namespace twv::vita::audio;
    const auto wanted = [] {
        return gState.gameStep.load(std::memory_order_acquire) || gState.waiting.load(std::memory_order_acquire) > 0;
    };
    if (gState.giveWayLeft == 0 || !wanted() || twv_vita_fast_actor_mode(twv::vita::FastSoundMix) != twv::vita::FastActorOn) return;
    const std::uint64_t start = twv::vita::processTimeUs();
    std::uint32_t us = 0;
    do {
        sceKernelDelayThread(50);
        us = static_cast<std::uint32_t>(twv::vita::processTimeUs() - start);
    } while (us < gState.giveWayLeft && wanted());
    gState.giveWayLeft -= std::min<unsigned>(us, gState.giveWayLeft);
    waited(gState.gaveWay, us);
}
