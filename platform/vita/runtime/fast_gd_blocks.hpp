#pragma once
// --vita-fast-gd-blocks (patches/dusklight/0083): the parts of a material's display list that are the
// same for every material of a model are encoded once and copied.
//
// A model's draw step writes, for each of its materials, up to eight lights (72 bytes each) and the
// fog (up to 55 bytes, with divisions). The room and actor light setup gives all the materials of a
// model the same light objects and fog values, so the bytes come out the same for each of them. A
// kept block remembers the values it was encoded from: the same values give the same bytes, copied;
// other values are encoded by the original code and kept in turn.
// No game header here (tests/fast_gd_blocks_test.cpp).
#include <cstdint>
#include <cstring>

namespace twv::vita::gd {
constexpr unsigned LightBytes = 72, FogMaxBytes = 55, MaxLights = 8;

// The words of two values, compared as bits (so -0 and 0 differ, and a NaN equals itself).
template<unsigned Words>
inline bool sameWords(const std::uint32_t (&kept)[Words], const void* value) {
    const unsigned char* p = static_cast<const unsigned char*>(value);
    for (unsigned i = 0; i < Words; ++i) {
        std::uint32_t word;
        std::memcpy(&word, p + 4 * i, 4);
        if (word != kept[i]) return false;
    }
    return true;
}

template<unsigned Words, unsigned MaxBytes>
struct KeptBlock {
    std::uint32_t values[Words];
    std::uint32_t size = 0; // 0: nothing kept
    std::uint8_t bytes[MaxBytes];

    // The bytes for these values at out; 0 when they are not the kept ones.
    unsigned put(const void* value, std::uint8_t* out) const {
        if (size == 0 || !sameWords(values, value)) return 0;
        std::memcpy(out, bytes, size);
        return size;
    }
    void keep(const void* value, const std::uint8_t* from, std::size_t n) {
        size = 0;
        if (n == 0 || n > MaxBytes) return;
        std::memcpy(values, value, sizeof values);
        std::memcpy(bytes, from, n);
        size = std::uint32_t(n);
    }
};

// All the lights of the last material, by their addresses: valid for the materials of one model's
// diff only (one serial), during which nothing changes a light.
struct KeptLights {
    const void* lights[MaxLights];
    std::uint32_t serial = 0, count = 0, size = 0;
    std::uint8_t bytes[MaxLights * LightBytes];

    unsigned put(std::uint32_t model, const void* const* list, std::uint32_t n, std::uint8_t* out) const {
        if (model != serial || n != count || size == 0) return 0;
        for (std::uint32_t i = 0; i < n; ++i)
            if (lights[i] != list[i]) return 0;
        std::memcpy(out, bytes, size);
        return size;
    }
    void keep(std::uint32_t model, const void* const* list, std::uint32_t n, const std::uint8_t* from,
              std::size_t length) {
        size = 0;
        if (n > MaxLights || length > sizeof bytes) return;
        for (std::uint32_t i = 0; i < n; ++i) lights[i] = list[i];
        std::memcpy(bytes, from, length);
        serial = model;
        count = n;
        size = std::uint32_t(length);
    }
};
} // namespace twv::vita::gd
