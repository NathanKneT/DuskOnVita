// --vita-fast-sound-mix (patches/dusklight/0099, platform/vita/audio/fast_mix.hpp): the game's own mixer with its
// decoder and its reverb, on made-up sounds that start, loop, end and change at random. The lighter loops give the same
// samples and leave the same state as the original ones, bit for bit. Subnormals are flushed, as on the console's sound
// thread. Then the samples handed to the console.
#include <dolphin/os.h>

#include "dusk/audio/DuskDsp.cpp"

#include <immintrin.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

// What the mixer takes from the rest of the game and from the platform.
JASDsp::TChannel* JASDsp::CH_BUF;
static std::vector<u8> gMemory;
void* ARGetStorageAddress() { return gMemory.data(); }
f32 dusk::audio::VolumeFromU16(u16 value) { return static_cast<f32>(value) / 16383.0f; }
extern "C" unsigned long long twv_vita_audio_clock_us(void) { static unsigned long long now = 0; return ++now; }
static unsigned gTimed = 0, gTimedVoices = 0;
extern "C" void twv_vita_audio_mix_split(const unsigned*, unsigned voices, unsigned, unsigned) { ++gTimed; gTimedVoices += voices; }
static int gMode = 0;
static unsigned gFast = 0, gVerified = 0, gWrong = 0;
extern "C" int twv_vita_fast_actor_mode(int which) { return which == TwvFastSoundMix ? gMode : 0; }
extern "C" void twv_vita_fast_actor_count(int, int exact, int differs) {
    gFast += exact != 0;
    gVerified += differs >= 0;
    gWrong += differs == 1;
}

#define check(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

struct Random {
    std::mt19937 engine;
    u32 operator()(u32 below) { return engine() % below; }
    bool oneIn(u32 n) { return engine() % n == 0; }
};

static u16 somePitch(Random& r) {
    switch (r(10)) {
    case 0: return static_cast<u16>(r(0x1000));
    case 1: return static_cast<u16>(r(0x10000));
    case 2: return static_cast<u16>(r(0x4000));
    case 3: return 0x1000;
    default: return static_cast<u16>(0x0800 + r(0x1400));
    }
}

static void someFilter(Random& r, JASDsp::TChannel& voice) {
    voice.mFilterMode = r.oneIn(2) ? 0x20 : r(0x40);
    s16* const w = voice.iir_filter_params;
    if (r.oneIn(4)) { // anything, most of it unstable: held between -1 and 1
        do {
            for (int i = 0; i < 4; i++) w[i] = static_cast<s16>(r(0x10000));
        } while (w[0] == -w[1]); // a zero at 0 Hz: the game's remapping divides by it
    } else {
        const int cut = r(128);
        w[0] = static_cast<s16>(0x0F5C + cut * 224), w[1] = static_cast<s16>(0x0A3D - cut * 20);
        w[2] = static_cast<s16>(0x4665 - cut * 141), w[3] = static_cast<s16>((0x1E73 - cut * 61) * (r.oneIn(8) ? -1 : 1));
    }
}

static void someVolumes(Random& r, JASDsp::TChannel& voice) {
    const auto volume = [&] { return static_cast<u16>(r.oneIn(5) ? 0 : r(0x4000)); };
    voice.mAutoMixerBeenSet = !r.oneIn(4);
    voice.mAutoMixerVolume = volume(), voice.mAutoMixerInitVolume = volume();
    voice.mAutoMixerPanDolby = static_cast<u16>((r.oneIn(4) ? r(2) * 127 : r(128)) << 8 | r(128));
    voice.mAutoMixerFxMix = static_cast<u16>(r.oneIn(3) ? r(256) : r(0x8000));
    static constexpr u16 places[] = {0x0D00, 0x0D60, 0x0D00, 0x0D60, 0, 0x0F40};
    for (auto& out : voice.mOutputChannels) {
        out.mBusConnect = places[r(6)], out.mTargetVolume = volume(), out.mCurrentVolume = volume();
    }
}

static void startSound(Random& r, JASDsp::TChannel& voice) {
    memset(static_cast<void*>(&voice), 0, sizeof(voice));
    voice.mIsActive = 1, voice.mResetFlag = 1;
    voice.mPitch = somePitch(r);
    someVolumes(r, voice);
    if (r.oneIn(2)) someFilter(r, voice);
    if (r.oneIn(8)) { // an oscillator
        static constexpr u16 types[] = {0, 1, 3, 4, 7, 10, 11, 12};
        voice.mBytesPerBlock = types[r(8)];
        return;
    }
    const bool pcm = r.oneIn(8);
    voice.mSamplesPerBlock = pcm ? 1 : 16, voice.mBytesPerBlock = pcm ? 16 : 9;
    voice.mWaveAramAddress = (16 + r(400000)) * 2;
    if (r.oneIn(4)) voice.mAramBaseAddress = gMemory.data() + 2 * r(1000);
    static constexpr u32 lengths[] = {24, 200, 3000, 60000};
    voice.mEndSample = 1 + r(lengths[r(4)]);
    if (r.oneIn(2)) voice.mEndSample = ALIGN_NEXT(voice.mEndSample, 16);
    voice.mLoopFlag = r.oneIn(2);
    voice.mLoopStartSample = r(voice.mEndSample);
    if (r.oneIn(2)) voice.mLoopStartSample &= ~15u;
    voice.mpLast = static_cast<s16>(r(0x10000)), voice.mpPenult = static_cast<s16>(r(0x10000));
    if (r.oneIn(4)) voice.mSamplePosition = r(voice.mEndSample);
}

// What the game's sound driver may do between two subframes.
static void change(Random& r, int busy) {
    for (int i = 0; i < DSP_CHANNELS; i++) {
        auto& voice = JASDsp::CH_BUF[i];
        if (voice.mIsActive && voice.mIsFinished && r.oneIn(2)) voice.mIsActive = 0;
        if (!voice.mIsActive) {
            if (static_cast<int>(r(64)) < busy && r.oneIn(4)) startSound(r, voice);
            continue;
        }
        if (r.oneIn(20)) voice.mPitch = somePitch(r);
        if (r.oneIn(10)) someVolumes(r, voice);
        if (r.oneIn(30)) someFilter(r, voice);
        if (r.oneIn(200)) voice.mPauseFlag = !voice.mPauseFlag;
        if (r.oneIn(400)) voice.mForcedStop = 1;
        if (r.oneIn(300)) startSound(r, voice);
    }
    if (r.oneIn(50)) MasterVolume = r.oneIn(2) ? 1.0f : r(1001) / 1000.0f;
    if (r.oneIn(300)) EnableReverb = !EnableReverb;
}

struct World {
    TwvMixState state;
    s16 harmonic[64];
    f32 master;
    bool reverb;
    OutputSubframe out;
    void take() { state.take(); memcpy(harmonic, gEvolvingHarmonic, sizeof(harmonic)); master = MasterVolume, reverb = EnableReverb; }
    void put() const { state.put(); memcpy(gEvolvingHarmonic, harmonic, sizeof(harmonic)); MasterVolume = master, EnableReverb = reverb; }
};

static void sameSamples(const OutputSubframe& a, const OutputSubframe& b, int step) {
    for (int side = 0; side < OutputSubframe::NUM_CHANNELS; side++) {
        for (int i = 0; i < DSP_SUBFRAME_SIZE; i++) {
            if (memcmp(&a.channels[side][i], &b.channels[side][i], 4) != 0) {
                std::fprintf(stderr, "subframe %d, side %d, sample %d: %.9g instead of %.9g\n", step, side, i,
                             b.channels[side][i], a.channels[side][i]);
                std::exit(1);
            }
        }
    }
}

static void silence() {
    memset(static_cast<void*>(JASDsp::CH_BUF), 0, DSP_CHANNELS * sizeof(JASDsp::TChannel));
    memset(static_cast<void*>(ChannelAux), 0, sizeof(ChannelAux));
    DspInit();
    ReverbHasTail = false, MasterVolume = PrevMasterVolume = 1.0f, EnableReverb = true;
}

int main(int argc, char** argv) {
    _mm_setcsr(_mm_getcsr() | 0x8040); // subnormals are zero
    const int subframes = argc > 1 ? std::atoi(argv[1]) : 6000;
    constexpr int seeds = 4;
    static JASDsp::TChannel channels[DSP_CHANNELS];
    JASDsp::CH_BUF = channels;
    OutChannelCount = 2;
    GenerateEvolvingHarmonic(); // its first call sets it up
    Random bytes{std::mt19937(1)};
    gMemory.resize(2 << 20);
    for (size_t i = 0; i < gMemory.size(); i++) { // half of it loud, half of it as quiet as real sounds are
        gMemory[i] = static_cast<u8>(bytes.engine());
        if (i > gMemory.size() / 2 && i % 9 == 0) gMemory[i] &= 0x5F;
    }

    // One world with the original loops, one with the fast ones, and the same changes in both.
    const auto a = std::make_unique<World>(), b = std::make_unique<World>();
    int reverbs = 0, active = 0, ends = 0, compared = 0;
    for (int seed = 1; seed <= seeds; seed++) {
        silence();
        Random r{std::mt19937(seed)};
        a->take(), b->take();
        // After its last step every sound stops, until the reverb has died away.
        for (int step = 0; step < subframes || (a->state.reverbHasTail && step < subframes + 20000); step++) {
            const int busy = step >= subframes ? 0 : step / 500 % 3 == 0 ? 3 : step / 500 % 3 == 1 ? 30 : 64;
            const auto change = [&](Random& random, int most) {
                ::change(random, most);
                if (most == 0) {
                    EnableReverb = true;
                    for (int i = 0; i < DSP_CHANNELS; i++) channels[i].mIsActive = 0;
                }
            };
            Random same = r;
            a->put();
            change(r, busy);
            gMode = 0;
            a->out = {};
            DspRender(a->out);
            a->take();
            b->put();
            change(same, busy);
            gMode = 1;
            b->out = {};
            DspRender(b->out);
            b->take();
            sameSamples(a->out, b->out, step);
            check(a->state.same(b->state));
            check(memcmp(a->harmonic, b->harmonic, sizeof(a->harmonic)) == 0);
            reverbs += ReverbHasTail;
            for (int i = 0; i < DSP_CHANNELS; i++) active += channels[i].mIsActive && !channels[i].mPauseFlag;
            ++compared;
        }
        ends += !ReverbHasTail;
    }
    check(static_cast<int>(gFast) == compared && active > 15 * seeds * subframes && reverbs > subframes && ends == seeds);
    check(gTimed >= 2 * (compared / 16) && gTimedVoices > 0);

    // Stereo speakers only: the headphone surround keeps the original loops.
    gFast = 0;
    EnableHrtf = true;
    b->out = {};
    DspRender(b->out);
    EnableHrtf = false;
    check(gFast == 0);

    // Verify: one subframe in sixteen both ways, on the state the fast ones left.
    silence();
    gMode = 2;
    Random r{std::mt19937(9)};
    for (int step = 0; step < 1600; step++) {
        change(r, 40);
        OutputSubframe out = {};
        DspRender(out);
    }
    check(gVerified == 100 && gWrong == 0 && gFast == 1500);
    // A difference is seen: filter weights kept from something else. The original never finds a negative weight in its
    // u16 copy and makes them again.
    silence();
    startSound(r, channels[5]);
    channels[5].mSamplesPerBlock = 16, channels[5].mBytesPerBlock = 9, channels[5].mEndSample = 60000, channels[5].mLoopFlag = 1;
    channels[5].mLoopStartSample = channels[5].mSamplePosition = 0, channels[5].mPitch = 0x1000, channels[5].mWaveAramAddress = 64;
    channels[5].mAutoMixerBeenSet = 1, channels[5].mAutoMixerVolume = 0x3000, channels[5].mFilterMode = 0x20;
    static constexpr s16 weights[4] = {0x2000, 0x0800, 0x3000, -0x1000};
    memcpy(channels[5].iir_filter_params, weights, sizeof(weights));
    for (int step = 0; step < 16; step++) {
        OutputSubframe out = {};
        DspRender(out);
    }
    check(gVerified == 101 && gWrong == 0);
    ChannelAux[5].remappedBiquadCoefs.b1 *= 0.5f;
    for (int step = 0; step < 16; step++) {
        OutputSubframe out = {};
        DspRender(out);
    }
    check(gVerified == 102 && gWrong == 1);
    // And one that only the state shows: the same voice, at volume 0.
    channels[5].mAutoMixerVolume = channels[5].mAutoMixerFxMix = 0;
    ChannelAux[5].remappedBiquadCoefs.b1 *= 0.5f;
    for (int step = 0; step < 16; step++) {
        OutputSubframe out = {};
        DspRender(out);
    }
    check(gVerified == 103 && gWrong == 2);

    // The samples for the console: as std::lrintf(clamp(v, -1, 1) * 32767), 0 for a NaN.
    std::vector<f32> in;
    for (int i = -70000; i <= 70000; i++) in.push_back(static_cast<f32>(i) / 65534.0f); // whole numbers and halves
    for (int i = 0; i < 200000; i++) { u32 bits = bytes.engine(); f32 v; memcpy(&v, &bits, 4); in.push_back(v); }
    for (int i = 0; i < 200000; i++) in.push_back((static_cast<f32>(bytes(2000001)) - 1e6f) / 9e5f);
    in.resize(in.size() / 8 * 8);
    std::vector<s16> out(in.size());
    mix::toDevice(in.data(), out.data(), static_cast<int>(in.size()));
    for (size_t i = 0; i < in.size(); i++) {
        const s16 want = in[i] == in[i] ? static_cast<s16>(std::lrintf(std::clamp(in[i], -1.0f, 1.0f) * 32767.0f)) : 0;
        check(out[i] == want);
    }
    std::printf("fast_sound_mix_test ok: %d subframes, %d voices on average, the same samples and state; %u verified\n",
                compared, active / (seeds * subframes), gVerified - 2);
    std::fflush(stdout);
    std::_Exit(0);
}
