#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <vector>

namespace twv::vgl {
// --vita-fast-pipeline-regs (pipeline_fast.cpp). A pipeline's config is a function of the GX registers;
// its ~700 bytes in use are those registers unpacked, one enum per word. Here a pipeline is looked up by
// the registers themselves, ~25 words, and a set already seen needs neither the config nor its hash.
//
// What populate_pipeline_config reads, and where the key takes it:
//   counts, cull mode, fog type and range, pixel format, destination alpha, clamp, array strides and
//   byte orders, texgens: Aurora's decoded state, packed;
//   everything else: Aurora's shadow registers (regs.cpp keeps each one's last value and decodes the
//   state from it), only the bits that are decoded, of the TEV stages in use only.
// A shadow holds its register's number in its top byte once written, 0 before; the state then has a
// default the shadow does not say, and no key is made.
struct PipelineRegsKey {
    static constexpr unsigned Fixed = 14, MaxWords = Fixed + 8 + 3 * 16 + 3;
    unsigned words = 0;
    std::array<uint32_t, MaxWords> word;
};

template<class State>
bool pipeline_regs_key(const State& s, unsigned fmt, unsigned lineMode, PipelineRegsKey& key) noexcept {
    const auto& bp = s.bpRegCache;
    const auto& cp = s.cpRegCache;
    const unsigned tev = s.numTevStages, gens = s.numTexGens, ind = s.numIndStages;
    if (tev > 16 || gens > 8 || ind > 4) return false;
    const uint32_t depth = bp[0x40], blend = bp[0x41], alpha = bp[0xF3];
    if (!(depth >> 24) || !(blend >> 24) || !(alpha >> 24)) return false;

    uint32_t* w = key.word.data();
    w[0] = tev | gens << 5 | ind << 9 | uint32_t(s.cullMode) << 12 | uint32_t(s.fog.type) << 14 |
           uint32_t(s.fog.rangeEnabled) << 18 | lineMode << 19 | uint32_t(s.pixelFmt) << 21 |
           uint32_t(s.cpRegValid[0x70 + fmt]) << 25; // VAT A is the one whose default is not its 0
    w[1] = (depth & 0x1F) | (blend & 0xFFFB) << 5 | (s.dstAlpha & 0x1FF) << 21; // dither (bit 2) is not decoded
    // Both comparisons "always": the config leaves the references out.
    w[2] = (alpha >> 16 & 0x3F) == 0x3F ? 0x3F0000u : alpha & 0xFFFFFF;
    w[3] = std::bit_cast<uint32_t>(s.clamp);
    // Vertex descriptors, formats, and the stride and byte order of the indexed arrays.
    const uint32_t lo = cp[0x50] & 0x1FFFF, hi = cp[0x60] & 0xFFFF;
    constexpr unsigned FirstArray = 9; // GX_VA_POS
    uint32_t le = 0, strides[3] = {};
    for (uint32_t indexed = ((lo >> 9) | hi << 8) >> 1 & 0x555555; indexed; indexed &= indexed - 1) {
        const unsigned i = unsigned(std::countr_zero(indexed)) / 2;
        const auto& array = s.arrays[FirstArray + i];
        strides[i / 4] |= uint32_t(array.stride) << i % 4 * 8;
        le |= uint32_t(array.le) << i;
    }
    w[4] = lo;
    w[5] = hi | le << 16;
    w[6] = cp[0x70 + fmt];
    w[7] = cp[0x80 + fmt];
    w[8] = cp[0x90 + fmt];
    w[9] = strides[0];
    w[10] = strides[1];
    w[11] = strides[2];
    // The swap tables: four bits of each TEV K select register.
    uint32_t swap = 0, selects = ~0u;
    for (unsigned i = 0; i < 8; ++i) {
        const uint32_t v = bp[0xF6 + i];
        selects &= v;
        swap |= (v & 0xF) << i * 4;
    }
    w[12] = swap;
    // Channel controls: material source and lighting, and the rest only when lit; never the light mask.
    uint32_t channels = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t v = s.xfRegCache[0x0E + i];
        channels |= (v & 2 ? (v & 3) | (v >> 4 & 0x7C) : v & 1) << i * 7;
    }
    w[13] = channels;
    w += PipelineRegsKey::Fixed;
    for (unsigned i = 0; i < gens; ++i) {
        const auto& g = s.tcgs[i];
        *w++ = uint32_t(g.type) | uint32_t(g.src) << 4 | uint32_t(g.mtx) << 9 | uint32_t(g.postMtx) << 15 |
               uint32_t(g.normalize) << 22 | uint32_t(g.embossSrc) << 23;
    }
    // Per TEV stage: colour and alpha combiners, its half of the order and K select registers, the
    // indirect command.
    uint32_t combiners = ~0u, orders = ~0u, indirects = ~0u;
    for (unsigned i = 0; i < tev; ++i) {
        const uint32_t color = bp[0xC0 + i * 2], alphaEnv = bp[0xC1 + i * 2], order = bp[0x28 + i / 2],
                       indirect = bp[0x10 + i];
        combiners &= color & alphaEnv;
        orders &= order;
        indirects &= indirect;
        const uint32_t half = order >> (i & 1 ? 12 : 0) & 0x3FF, select = bp[0xF6 + i / 2] >> (i & 1 ? 14 : 4) & 0x3FF;
        w[0] = (color & 0xFFFFFF) | half << 24;
        w[1] = (alphaEnv & 0xFFFFFF) | half >> 8 << 24;
        w[2] = (indirect & 0x1FFFFF) | select << 21;
        w += 3;
    }
    if (ind) {
        w[0] = bp[0x25];
        w[1] = bp[0x26];
        w[2] = bp[0x27];
        combiners = (w[0] & w[1] & w[2]) >> 24 ? combiners : 0;
        w += 3;
    }
    key.words = unsigned(w - key.word.data());
    // 0xF6-0xFD, 0xC0-0xDF, 0x28-0x2F and 0x10-0x1F have these bits in common.
    return selects >> 28 == 0xF && combiners >> 30 == 3 && orders >> 27 == 5 && (indirects >> 28 & 1);
}

inline uint32_t pipeline_regs_hash(const PipelineRegsKey& key) noexcept {
    uint32_t h = key.words;
    for (unsigned i = 0; i < key.words; ++i) h = (std::rotl(h, 5) ^ key.word[i]) * 0x9E3779B1u;
    return h; // its top bits, which every word reaches, choose the slot
}

// Register keys -> pipeline ids. The hash chooses the slot; every word of the key is compared. When the
// table is full it is emptied: a key found missing costs one lookup by config.
class PipelineRegsTable {
public:
    static constexpr uint32_t Missing = UINT32_MAX;
    static constexpr unsigned Slots = 1024, MaxEntries = 640;
    uint32_t find(const PipelineRegsKey& key, uint32_t hash) const noexcept {
        if (slots.empty()) return Missing;
        for (unsigned i = hash / (UINT32_MAX / Slots + 1);; i = (i + 1) % Slots) {
            const Slot slot = slots[i];
            if (!slot.entry) return Missing;
            if (slot.hash != hash) continue;
            const uint32_t* e = entries.data() + slot.entry;
            if (e[1] != key.words) continue;
            uint32_t differ = 0;
            for (unsigned k = 0; k < key.words; ++k) differ |= e[2 + k] ^ key.word[k];
            if (!differ) return e[0];
        }
    }
    void insert(const PipelineRegsKey& key, uint32_t hash, uint32_t id) {
        if (used == MaxEntries) clear();
        if (slots.empty()) {
            slots.resize(Slots);
            entries.reserve(MaxEntries * 32);
            entries.push_back(0); // entry 0: an empty slot
        }
        unsigned i = hash / (UINT32_MAX / Slots + 1);
        while (slots[i].entry) i = (i + 1) % Slots;
        slots[i] = {hash, uint32_t(entries.size())};
        entries.push_back(id);
        entries.push_back(key.words);
        entries.insert(entries.end(), key.word.data(), key.word.data() + key.words);
        ++used;
    }
    void clear() noexcept {
        slots.clear();
        entries.clear();
        used = 0;
        ++clears;
    }
    unsigned size() const noexcept { return used; }
    unsigned cleared() const noexcept { return clears; }

private:
    struct Slot { uint32_t hash = 0, entry = 0; };
    std::vector<Slot> slots;
    std::vector<uint32_t> entries; // per entry: id, words, the key
    unsigned used = 0, clears = 0;
};
} // namespace twv::vgl
