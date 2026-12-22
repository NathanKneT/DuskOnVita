#pragma once
// What the GX sources of tests/pipeline_regs_test.cpp need around them (tools/pipeline_regs_fixture.py).
#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <type_traits>
#include <vector>
#include <dolphin/gx.h>
#include <dolphin/gd/GDGeometry.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-copy"
#include <aurora/math.hpp>
#pragma GCC diagnostic pop
#include "gfx_vgl/gpu_api.h"

namespace aurora {
struct Module {
    const char* name;
    template<class... A> void debug(const char*, const A&...) const {}
    template<class... A> void warn(const char*, const A&...) const {}
    template<class... A> void error(const char*, const A&...) const {}
    template<class... A> [[noreturn]] void fatal(const char* text, const A&...) const {
        std::fprintf(stderr, "fatal: %s\n", text);
        std::abort();
    }
};
}
#define CHECK(cond, ...) do { if (!(cond)) Log.fatal(__VA_ARGS__); } while (false)
#define AURORA_ASSERT(cond, ...) assert(cond)
#define FATAL(...) Log.fatal(__VA_ARGS__)
#define LIKELY [[likely]]
#define UNLIKELY [[unlikely]]
#define ZoneScoped
#include "gx_decode_types.inc"
#include "pipeline_regs_types.inc"
namespace aurora::gx {
u8 comp_type_size(GXAttr attr, GXCompType type) noexcept;
u8 comp_cnt_count(GXAttr attr, GXCompCnt cnt) noexcept;
}
namespace aurora::gfx { using PipelineRef = uint32_t; }
namespace twv::vgl { void count(const char* name, uint32_t amount = 1) noexcept; }
