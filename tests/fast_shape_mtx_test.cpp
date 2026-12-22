// patches/dusklight/0088 and patches/aurora/0034 (--vita-fast-shape-mtx, runtime/fast_shape_mtx.hpp):
// a group's matrix block against the calls it stands for. The matrices are those of the game's
// C_MTXConcat and C_MTXInvXpose (Aurora's mtx.c itself), bit for bit; the GX worker's side leaves the
// state that the position and normal matrix loads leave, says whether it changed, and never touches a
// normal matrix's fourth column; verify counts exactly the pairs that differ.
// Built with the scalar code and with the console's NEON one (tests/fake_neon).
#include <dolphin/mtx.h>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "runtime/fast_shape_mtx.hpp"

using namespace twv::vita::shape_mtx;
namespace {
std::mt19937 rng(88);
int below(int n) {return int(rng() % unsigned(n));}
float real(float range) {return std::uniform_real_distribution<float>(-range, range)(rng);}

// What J3D multiplies: rotations with scales, now and then a flat or empty one, exact values and zeros of
// both signs, and any normal float.
void matrix(Mtx m) {
    const int kind = below(12);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) {
            float& v = m[i][j];
            if (kind < 6) v = j == 3 ? real(5000) : real(1);
            else if (kind < 8) v = float(below(5) - 2);
            else if (kind == 8) v = i == j ? 1.0f : below(2) ? 0.0f : -0.0f;
            else if (kind == 9) v = below(3) ? 0.0f : -0.0f;
            else v = std::ldexp(real(1), below(41) - 20);
        }
    if (kind == 7) std::memcpy(m[2], m[1], sizeof m[1]); // no inverse
}
bool same(const void* a, const void* b, std::size_t n) {return std::memcmp(a, b, n) == 0;}
}

int main() {
    unsigned long pairs = 0, without = 0, rotations = 0;
    for (int round = 0; round < 400000; ++round) {
        Mtx view, model, product, inverse;
        matrix(view), matrix(model);
        C_MTXConcat(view, model, product);
        const bool rotation = below(3) == 0;
        const bool possible = rotation || C_MTXInvXpose(product, inverse) != 0;
        std::uint8_t block[EntryBytes + 1 + 8];
        std::memset(block, 0xA5, sizeof block);
        const View kept(view);
        assert(kept.pair(block + 1, model, rotation) == possible);
        ++pairs;
        for (unsigned i = 0; i < 8; ++i) assert(block[1 + EntryBytes + i] == 0xA5);
        assert(block[0] == 0xA5);
        if (!possible) {++without; continue;}
        rotations += rotation;
        const auto& normal = rotation ? product : inverse;
        assert(same(block + 1, product, sizeof product));
        for (unsigned row = 0; row < 3; ++row) assert(same(block + 1 + 48 + row * 16, normal[row], 12));
    }
    assert(without > pairs / 40 && rotations > pairs / 4);

    // The worker's side: any slots, against one matrix after the other.
    unsigned long loads = 0, unchanged = 0;
    std::vector<std::uint8_t> state(MaxSlots * EntryBytes), expected;
    for (std::uint8_t& b : state) b = std::uint8_t(rng());
    for (int round = 0; round < 60000; ++round) {
        const unsigned slots = rng() % 5 ? rng() & 0x3ff : (2u << below(10)) - 1;
        std::vector<std::uint8_t> block(HeaderBytes + slotCount(slots) * EntryBytes + 1);
        std::uint8_t* const command = block.data() + 1; // odd address
        header(command, Load, slots);
        assert(command[0] == 0x50 && command[1] == 0 && command[2] == 0x43 && command[3] == 0 &&
               unsigned(command[4] << 8 | command[5]) == slots);
        for (std::size_t i = HeaderBytes; i + 1 < block.size(); ++i) command[i] = std::uint8_t(rng());
        // Now and then the values the slots already hold, or all of them but one bit.
        const int kind = below(4);
        expected = state;
        std::uint8_t* entry = command + HeaderBytes;
        unsigned different = 0;
        for (unsigned slot = 0; slot < MaxSlots; ++slot) {
            if (!(slots >> slot & 1)) continue;
            std::uint8_t* const held = expected.data() + slot * EntryBytes;
            if (kind) std::memcpy(entry, held, EntryBytes);
            if (kind == 1 && below(2)) entry[below(int(EntryBytes))] ^= std::uint8_t(1 << below(8));
            for (unsigned row = 3; row < 6; ++row) entry[row * 16 + 12 + rng() % 4] ^= std::uint8_t(rng()); // not read
            bool other = false;
            for (unsigned i = 0; i < EntryBytes; ++i) {
                if (i >= 48 && i % 16 >= 12) continue;
                other |= held[i] != entry[i];
                held[i] = entry[i];
            }
            different += other;
            entry += EntryBytes;
        }
        assert(differences(state.data(), command + HeaderBytes, slots) == different);
        assert(load(state.data(), command + HeaderBytes, slots) == (different != 0));
        assert(state == expected);
        assert(differences(state.data(), command + HeaderBytes, slots) == 0);
        ++loads;
        unchanged += different == 0;
    }
    assert(unchanged > loads / 4 && unchanged < loads);
    std::printf("fast_shape_mtx_test ok: %lu pairs (%lu without an inverse), %lu blocks, %lu of them no change\n",
                pairs, without, loads, unchanged);
}
