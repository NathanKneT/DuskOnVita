// The line shown while the shaders of a place compile (ui/wait_note.hpp): whole at the four render sizes
// (the same dots, none cut at the sides), in the bottom strip only, and nothing outside the picture.
#include "ui/wait_note.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    constexpr uint32_t Before = 0xFF123456u, Guard = 0xDEADBEEFu;
    constexpr struct { int width, height, stride; } Sizes[] = {
        {960, 544, 960}, {720, 408, 768}, {640, 368, 640}, {480, 272, 512}};
    for (const unsigned shaders : {1u, 27u, 290u, 9999u}) {
        long dots = 0;
        for (const auto& size : Sizes) {
            const size_t row = size_t(size.stride), pixels = row * size_t(size.height);
            std::vector<uint32_t> memory(pixels + 2 * row, Guard);
            uint32_t* picture = memory.data() + row;
            for (int y = 0; y < size.height; ++y)
                for (int x = 0; x < size.width; ++x) picture[size_t(y) * row + size_t(x)] = Before;
            twv::ui::draw_wait_note({picture, size.width, size.height, size.stride}, shaders);
            const int scale = size.width == 480 ? 1 : 2, strip = 17 * scale;
            long text = 0;
            for (int y = -1; y <= size.height; ++y) {
                for (int x = 0; x < size.stride; ++x) {
                    const uint32_t c = memory[size_t(y + 1) * row + size_t(x)];
                    if (y < 0 || y == size.height || x >= size.width) assert(c == Guard);
                    else if (y < size.height - strip) assert(c == Before);
                    else if (c == twv::ui::palette::Text) {
                        ++text;
                        assert(x >= 4 * scale && x < size.width - 4 * scale); // room on both sides
                    } else assert(c == twv::ui::palette::Background);
                }
            }
            assert(text > 0 && text % (scale * scale) == 0);
            text /= scale * scale;
            if (!dots) dots = text;
            assert(text == dots); // no dot is missing at any size
        }
    }
    std::puts("wait_note_test ok: four render sizes");
}
