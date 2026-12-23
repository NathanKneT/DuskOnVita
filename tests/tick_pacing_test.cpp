// The main loop's waits (patches/dusklight/0110, --vita-tick-pacing) on the game's own lines: its clock, its frame limiter,
// JFramework's wait in the painter and the end of the loop, taken from the patched sources by tools/tick_pacing_fixture.py,
// with a clock that moves by the work of each part. The work of a place is its console figures of 23 Dec 2026.
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>

using u16 = std::uint16_t;
using u32 = std::uint32_t;
#define ZoneScopedN(name)
#define ZoneScopedC(color)
namespace dusk {
enum class FrameInterpMode : std::uint8_t {Off = 0, Capped = 1, Unlimited = 2};
template<class T> struct Var {T value; T getValue() const {return value;}};
struct Settings {
    struct {Var<FrameInterpMode> enableFrameInterpolation{FrameInterpMode::Off};} game;
    struct {Var<int> maxFrameRate{30};} video;
};
struct TransientSettings {bool turboMode = false, stateShareLoadActive = false;};
inline Settings& getSettings() {static Settings s; return s;}
inline TransientSettings& getTransientSettings() {static TransientSettings s; return s;}
namespace interp {inline bool is_enabled() {return false;}}
float frameUsagePct = 0;
}
inline bool fopOvlpM_IsPeek() {return false;}
inline std::uint64_t OSTicksToMicroseconds(u32 ticks) {return ticks * std::uint64_t(1'000'000) / 40'500'000;}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers" // upstream's designated initialisers
#include "dusk/game_clock.cpp"
#pragma GCC diagnostic pop
#include "dusk/time.h"
#include "time_internal.hpp"

extern "C" void dusk_vita_fixed_ticks(int);
extern "C" void dusk_vita_tick_pacing(int);

namespace {
using namespace std::chrono_literals;
using ns = std::chrono::nanoseconds;
aurora::time::native_clock::time_point now{1h};
aurora::time::native_clock::time_point fake_now() noexcept {return now;}
ns earlyWake{0}, longestSleep{0}, slept{0}, painterSlept{0};
ns ms(double value) {return ns(std::int64_t(value * 1e6));}
}
extern "C" Uint64 SDL_GetTicksNS() {return Uint64(now.time_since_epoch().count());}
extern "C" void SDL_DelayPrecise(Uint64 time) {
    const ns asked(time), real = asked > earlyWake ? asked - earlyWake : asked;
    longestSleep = std::max(longestSleep, asked);
    now += real; slept += real;
}
#include "tick_pacing_wait.inc"
namespace {
void painter_waits() {
    const u32 mTickRate = 40'500'000 / 30; const u16 mFrameRate = 1; // play: d_s_play.cpp's setTickRate
#include "tick_pacing_painter.inc"
}
void loop_ends() {
#include "tick_pacing_loop.inc"
}
struct Picture {int steps; ns late;}; // the steps it shows, and how long after its first step's time that one began
// `most`: a copy of the screen asked for after that many steps is made before the next one runs (dMw_isCapturePending).
Picture picture(ns step, ns paint, int most = 9) {
    now += 500us;
    const int steps = std::min(dusk::game_clock::advance().numSimTicks, most);
    const ns late = dusk::game_clock::game_clock::now() - (dusk::game_clock::s_currentSnapshotTime + dusk::game_clock::kSimPeriodDuration);
    for (int i = 0; i < steps; ++i) {
        dusk::game_clock::begin_sim_tick();
        now += step;
        dusk::game_clock::commit_sim_tick();
    }
    now += 300us;
    const ns before = slept;
    painter_waits();
    painterSlept += slept - before;
    now += paint;
    loop_ends();
    return {steps, late};
}
// A place: a step's work, the picture's, how much both vary, and how often and how much more a picture may take.
struct Place {const char* name; double step, paint, vary, longChance, longMean;};
struct Result {double fps; unsigned pictures, steps, none, two; double sleep, speed;}; // speed: of the game, 1 = 30 steps a second
Result play(const Place& place, bool pacing, unsigned pictures = 20'000) {
    dusk_vita_tick_pacing(pacing);
    std::mt19937 random(23);
    std::normal_distribution<double> vary(1, place.vary);
    std::exponential_distribution<double> more(1 / place.longMean);
    std::uniform_real_distribution<double> chance;
    for (int i = 0; i < 90; ++i) picture(ms(place.step), ms(place.paint));
    Result r{0, pictures, 0, 0, 0, 0, 0};
    const auto start = now; slept = painterSlept = {};
    for (unsigned i = 0; i < pictures; ++i) {
        const double k = std::max(.4, vary(random)), extra = chance(random) < place.longChance ? more(random) : 0;
        const int steps = picture(ms(place.step * k), ms(place.paint * k + extra)).steps;
        r.steps += steps; r.none += steps == 0; r.two += steps == 2;
    }
    const double seconds = std::chrono::duration<double>(now - start).count();
    r.fps = pictures / seconds; r.sleep = std::chrono::duration<double>(slept).count() / seconds; r.speed = r.steps / (30 * seconds);
    return r;
}
}

int main() {
    aurora::time::internal::set_now_function(fake_now);
    dusk::game_clock::initialize();
    dusk_vita_tick_pacing(1);
    assert(!dusk::game_clock::vita_tick_pacing()); // not without fixed ticks
    dusk_vita_fixed_ticks(2);
    picture(10ms, 10ms);
    assert(dusk::game_clock::vita_tick_pacing());
    // One picture of 45 ms among pictures of 20: with the pacing its delay is gone two pictures later, without it
    // every later picture has it, and the third such picture brings two steps at once.
    for (const bool pacing : {false, true}) {
        dusk_vita_tick_pacing(pacing);
        dusk::game_clock::reset();
        for (int i = 0; i < 90; ++i) picture(12ms, 8ms);
        const ns before = picture(12ms, 8ms).late;
        unsigned two = 0;
        for (int longOne = 0; longOne < 6; ++longOne) {
            two += picture(12ms, 33ms).steps == 2;
            for (int i = 0; i < 40; ++i) {
                const Picture p = picture(12ms, 8ms);
                two += p.steps == 2;
                assert(p.steps >= 1);
                if (pacing) assert(i < 2 || p.late == before);
                else if (longOne == 0) assert(p.late > before + 11ms);
            }
        }
        assert(pacing ? two == 0 : two >= 2);
    }
    // The console's places, their work alone (not the waits).
    const Place places[] = {
        {"Castle Town", 12.3, 6.5, .10, .06, 12}, {"Hyrule Field", 15.1, 7.5, .12, .07, 11}, {"Temple of Time", 15.2, 8.6, .12, .08, 13},
        {"Kakariko", 16.6, 13.2, .12, .06, 9}, {"Ordon", 17.9, 11.0, .13, .07, 9}, {"Faron Woods", 17.0, 10.7, .14, .10, 13},
    };
    for (const auto wake : {ns(0), ns(100us)}) for (const Place& place : places) {
        earlyWake = wake; longestSleep = {};
        const Result was = play(place, false), is = play(place, true);
        if (wake == 0ns)
            std::printf("tick_pacing_test: %-14s %.2f FPS, two steps in %.2f %% of the pictures -> %.2f FPS, %.2f %%\n", place.name,
                        was.fps, 100. * was.two / was.pictures, is.fps, 100. * is.two / is.pictures);
        assert(painterSlept == 0ns && play(place, false, 300).sleep > 0 && painterSlept > 0ns); // the painter's wait, only as before
        assert(!was.none && !is.none && longestSleep <= 33'333'334ns);
        assert(is.fps > was.fps && is.fps > 29.5 && is.fps < 30.01 && is.two * 3 < was.two);
        // The game's speed: a step is only dropped when more than two are due, which delays that add up bring more often.
        assert(was.speed > .99 && is.speed > .998 && is.speed >= was.speed && is.speed < 1.0002);
    }
    earlyWake = 0ns;
    // Too much work for 30 FPS: nothing to wait for either way, the same pictures.
    for (const Place& slow : {Place{"50 ms", 14, 28, 0, 0, 1}, Place{"80 ms", 15, 50, 0, 0, 1}}) {
        const Result was = play(slow, false, 900), is = play(slow, true, 900);
        assert(was.pictures == is.pictures && std::abs(int(was.two - is.two)) <= 1 && std::abs(was.fps - is.fps) < .05 && is.sleep < .001);
    }
    // A load of two seconds: one step, then a step per picture again.
    dusk_vita_tick_pacing(1);
    for (int i = 0; i < 30; ++i) picture(12ms, 8ms);
    now += 2s;
    for (int i = 0; i < 30; ++i) assert(picture(12ms, 8ms).steps == 1);
    // Steps left for the next picture by a copy of the screen: the loop does not wait, and they are run, none lost.
    const ns onTime = picture(12ms, 8ms).late;
    for (const int most : {0, 1}) {
        if (most) picture(12ms, 60ms); // two steps are due after it
        slept = {};
        assert(picture(12ms, 8ms, most).steps == most && slept == 0ns);
        assert(picture(12ms, 8ms).steps == 1);
        for (int i = 0; i < 4; ++i) assert(picture(12ms, 8ms).steps == 1);
        assert(picture(12ms, 8ms).late == onTime);
    }
    // --vita-ticks=single: never two steps, and the same waits.
    dusk_vita_fixed_ticks(1);
    for (const ns paint : {33ms, 90ms}) {
        assert(picture(12ms, paint).steps == 1);
        for (int i = 0; i < 6; ++i) assert(picture(12ms, 8ms).steps == 1);
        slept = {};
        assert(picture(12ms, 8ms).late < 1ms && slept > 10ms);
    }
    dusk_vita_fixed_ticks(2);
    for (int i = 0; i < 3; ++i) picture(12ms, 8ms);
    // Another speed, another cap or interpolated pictures: the two waits of before.
    assert(dusk::game_clock::vita_tick_pacing());
    dusk::getSettings().video.maxFrameRate.value = 60; assert(!dusk::game_clock::vita_tick_pacing());
    dusk::getSettings().video.maxFrameRate.value = 30; assert(dusk::game_clock::vita_tick_pacing());
    dusk::game_clock::set_sim_rate(60); assert(!dusk::game_clock::vita_tick_pacing());
    dusk::game_clock::set_sim_rate(30); picture(12ms, 8ms); assert(dusk::game_clock::vita_tick_pacing());
    dusk::getSettings().game.enableFrameInterpolation.value = dusk::FrameInterpMode::Capped;
    picture(12ms, 8ms); assert(!dusk::game_clock::vita_tick_pacing());
    std::printf("tick_pacing_test: a late picture is made up for within two; the same steps, 30 a second; no picture without a step; as before "
                "with too much work, after a load, and at another speed, cap or with interpolation; a copy of the screen loses no step\n");
}
