#pragma once
// --vita-fast-<name>=off|on|verify: exact fast paths inside actor execute (patches/dusklight/0031 on).
// Each switch replaces work whose result the game uses with a cheaper path that produces the same
// result bit for bit; verify runs the original for the game and the fast path beside it, and counts
// the calls whose results differ. Not renderer choices, so the play profile stays.
// Plain integer C ABI between main_vita.cpp, this file and the game patches.
#include <cstdint>
#include <cstring>

namespace twv::vita {
enum : int { FastActorOff = 0, FastActorOn = 1, FastActorVerify = 2 };
constexpr const char* FastActorModeNames[] = {"off", "on", "verify"};

// Switch numbers are part of the patches' ABI (each patch names its own).
//  obstacle (0031): the passers' path obstacle search keeps its candidate actors while no node list
//    changed, instead of walking every process per passer.
//  search (0032): every process search (fpcLyIt_AllJudge) hands the judge the processes of a kept
//    walk while no node list changed, and goes on as the original loop once a judge changes one.
//  bg-list (0033): terrain queries visit the used check elements from a bitmap kept where elements
//    are registered and released, instead of testing all 256 (walls: three times 256).
//  flow-bind (0034): a message flow binding is kept per resource and group while no message
//    resource was set since, instead of parsing the whole BMG on every dMsgFlow_c::init (doors).
//  mtx (aurora 0022): C_MTXConcat, every 3x4 matrix product (joints, envelopes, draw matrices,
//    the matrix stack), through NEON with the C code's operations in its order (runtime/fast_mtx.h).
//    Not limited to actor execute; verify counts every product (subnormals, NaN payloads differ).
//  search-index (0039, with search on): searches by process ID or name answer from an index of the
//    kept walk; the fish's name-first judges see only processes of that name.
//  hair (0041): E_s1's hair segments with C_MTXConcat's and C_MTXMultVec's expressions written out
//    in registers instead of the matrix stack.
//  rnd (0040): cM_rnd / cM_rnd2 without the fmodf call (v - trunc(v) is exact below 2^23).
//  envelopes (0053, with mtx on): a weight envelope calc multiplies each joint's animation matrix by
//    its inverse bind matrix once per call instead of once per mix that uses the joint.
//  pad (aurora 0024): PADRead keeps the SDL gamepad values asked since SDL last pumped events (they
//    cannot change in between): each button or axis is asked once per pump instead of once per use
//    per tick, and buttons the pad's mapping does not have are not asked. Verify asks every time
//    and counts the reads whose kept value differed.
//  pad-events (aurora 0024, with pad on): the kept values are not dropped at each pump but brought
//    up to date by SDL's own gamepad button and axis events; SDL is asked only for a value not seen
//    since the pad was added or remapped. Verify asks every time and counts the differences.
//  gd-write (dusklight 0081): a material's diff (each tick's draw step) writes its display list with
//    each u16/u32 value stored at once instead of byte by byte through a reloaded cursor: the same
//    bytes. Not limited to actor execute. Verify writes each list both ways and compares them.
//  gd-blocks (dusklight 0083, runtime/fast_gd_blocks.hpp): in the same diff, the lights and the fog,
//    which are the same for all the materials of a model, are encoded once and copied. Verify
//    writes each list both ways and compares them, as for gd-write.
//  hidden-diff (dusklight 0084): the lists a diff writes are read by the painter only, so in a game
//    tick that another tick follows before the paint, whose diff writes them again, they are not
//    written. Verify writes them all, and counts the lists the painter reads that the shown tick
//    had not written (on: those are written then).
//  leaves-update (dusklight 0085): each tick the grass and the flowers build 184 sway matrices and
//    one matrix per blade in view. On, a sway matrix is built when the first blade uses it, and a
//    blade's matrix, read by the painter only, is not built in a tick that another tick follows;
//    the blades' state is the same. Verify runs both and compares the state and the matrices.
//  anim-keys (dusklight 0087): a joint's animation curves are searched for the frame's keys with
//    integer comparisons instead of float ones: the same keys, and the same interpolation between
//    them. Not limited to actor execute. Verify runs both for every joint and compares the transforms.
//  hidden-shadow (dusklight 0089): the ground triangles under a real shadow are read by the painter
//    only, so in a tick that another tick follows before the paint they are not collected. Verify
//    collects them, and counts the lists the painter reads that the shown tick had not collected
//    (on: those are collected then).
//  bg-boxes (dusklight 0091, runtime/fast_bg_boxes.hpp): the boxes around the grounds that are not the
//    room's (doors, bridges, crates) are kept side by side, and a terrain query visits only the grounds
//    whose box it touches. Verify visits them all, compares the kept boxes with the grounds' own, and
//    counts the answers that would have been missed.
//  bg-prisms (dusklight 0092): whether a triangle of a room's ground can be a floor, a ceiling, a wall
//    or water is kept in one byte per triangle, and a query reads only the triangles that can answer
//    it. Verify reads them all, and counts the ones it keeps that would have been left out.
//  hidden-weights (dusklight 0093, runtime/kept_places.hpp): in a tick that another tick follows before
//    the paint, a skinned model's joints are copied instead of mixed into its weighted matrices, and the
//    mixes are made from the copy if anybody asks for one. Verify mixes in every tick, and again from
//    the copy, and compares.
//  hidden-lines (dusklight 0094, runtime/kept_places.hpp): in such a tick the points of the ropes and the
//    hair are copied instead of turned into ribbons facing the camera, and the ribbons are made from the
//    copy if they are painted. Verify makes them in every tick, and again from the copy, and compares.
//  joints (dusklight 0095, runtime/fast_joints.hpp): at every calc, a joint's matrix is made and multiplied
//    by its parent's in registers and stored once in each of its two places, without dividing by a parent's
//    scale of 1; and the quaternion of its rotation is made only when a fade between two animations starts
//    from it. Verify makes each matrix both ways, and each quaternion that is used, and compares.
//  crowd (dusklight 0097): the skeletons of Castle Town's passers and townspeople are calculated down to the
//    head, which the game reads at every tick, and finished when one is drawn or changes animation. Verify
//    calculates them whole, then both parts alone, and compares.
//  sound-mix (dusklight 0099, audio/fast_mix.hpp): on the sound thread, the voices are decoded, resampled,
//    filtered, faded and mixed, and the reverb made, by loops that work on four values or four voices at a
//    time, and the samples for the console are rounded eight at a time. Verify makes one 80-sample subframe
//    in sixteen both ways from the same state, and compares the samples and the state left. On also lets
//    the game's thread take the sound lock first (dusklight 0100, audio/audio_out.hpp).
//  unpack (dusklight 0103, runtime/fast_unpack.hpp): while a place loads, a compressed file is read from the
//    disc in pieces of 128 KiB instead of 16 and unpacked by copies of eight and sixteen bytes instead of one.
//    Verify runs the game's loop, then this one on the same file, and compares.
enum FastActorSwitch : int { FastObstacle = 0, FastSearch = 1, FastBgList = 2, FastFlowBind = 3,
                             FastMtx = 4, FastSearchIndex = 5, FastHair = 6, FastRnd = 7, FastEnvelopes = 8,
                             FastPad = 9, FastPadEvents = 10, FastGdWrite = 11,
                             FastGdBlocks = 12, FastHiddenDiff = 13, FastLeavesUpdate = 14,
                             FastAnimKeys = 15, FastHiddenShadow = 16, FastBgBoxes = 17,
                             FastBgPrisms = 18, FastHiddenWeights = 19, FastHiddenLines = 20,
                             FastJoints = 21, FastCrowd = 22, FastSoundMix = 23,
                             FastUnpack = 24,
                             FastActorSwitchCount };
constexpr const char* FastActorSwitchNames[FastActorSwitchCount] = {"obstacle", "search", "bg-list",
                                                                    "flow-bind", "mtx", "search-index",
                                                                    "hair", "rnd", "envelopes", "pad",
                                                                    "pad-events", "gd-write", "gd-blocks",
                                                                    "hidden-diff", "leaves-update",
                                                                    "anim-keys", "hidden-shadow", "bg-boxes",
                                                                    "bg-prisms", "hidden-weights",
                                                                    "hidden-lines", "joints", "crowd",
                                                                    "sound-mix", "unpack"};
// The switches of this version that wait for a console session, for --vita-fast-new (main_vita.cpp).
constexpr bool fastActorIsNew(int which) { return which >= FastGdBlocks; }

// "--vita-fast-<name>=off|on|verify" for a known name: 1 (choices[name] set), -1 for another value
// or a second time, 0 for any other token.
inline int fastActorOption(const char* token, int (&choices)[FastActorSwitchCount]) {
    constexpr const char Prefix[] = "--vita-fast-";
    if (std::strncmp(token, Prefix, sizeof Prefix - 1) != 0) return 0;
    const char* rest = token + sizeof Prefix - 1;
    for (int which = 0; which < FastActorSwitchCount; ++which) {
        const std::size_t n = std::strlen(FastActorSwitchNames[which]);
        if (std::strncmp(rest, FastActorSwitchNames[which], n) != 0 || (rest[n] != '=' && rest[n] != '\0'))
            continue;
        if (choices[which] >= 0 || rest[n] == '\0') return -1;
        for (int mode = 0; mode < 3; ++mode)
            if (std::strcmp(rest + n + 1, FastActorModeNames[mode]) == 0) {
                choices[which] = mode;
                return 1;
            }
        return -1;
    }
    return 0;
}

struct FastActorStats {
    // calls: every use; fast: answered by the fast path; walks: fast answers that rebuilt their
    // kept state first; verified/mismatches: verify mode comparisons.
    std::uint64_t calls = 0, fast = 0, walks = 0, verified = 0, mismatches = 0;
};
FastActorStats fastActorStats(int which);
}

extern "C" {
// main_vita.cpp, before game_main: switch, 0 off, 1 on, 2 verify. Returns 0 for any other value.
int twv_vita_fast_actor_select(int which, int mode);
// The game patches, per use: the switch's mode, then what happened (fast 0 original path, 1 fast,
// 2 fast after rebuilding; mismatch -1 not verified, 0 same, 1 different).
int twv_vita_fast_actor_mode(int which);
void twv_vita_fast_actor_count(int which, int fast, int mismatch);
// The actor profile's receipt window: every used switch's totals.
void twv_vita_fast_actor_publish(void);
}
