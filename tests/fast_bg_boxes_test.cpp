// runtime/fast_bg_boxes.hpp: the grounds a query may touch. Compiled as the C++ form and as the NEON one
// (tests/fake_neon): for any boxes and any query, both keep exactly the boxes that the plain comparisons
// keep, and always the ones without a box; walking the places gives them once each, in order.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <vector>
#include "runtime/fast_bg_boxes.hpp"
using namespace twv::vita::bg_boxes;

int main() {
  std::mt19937 r(7);
  const auto number = [&](float scale) {return (float(r() % 20001) - 10000.0f) * 0.0001f * scale;};
  const float Inf = 1e9f, Nan = std::numeric_limits<float>::quiet_NaN();
  static Table table;
  unsigned long kept = 0, asked = 0;
  for (int round = 0; round < 4000; ++round) {
    const unsigned count = round < 257 ? unsigned(round) : r() % 70;
    struct Box {float min[3], max[3]; bool has, always;};
    std::vector<Box> boxes(count); std::vector<unsigned> grounds;
    for (unsigned g = 0; g < 256 && grounds.size() < count; ++g) if (256 - g == count - grounds.size() || r() % 256 < count) grounds.push_back(g);
    const auto make = [&](Box& b) {
      for (int k = 0; k < 3; ++k) b.min[k] = number(1000), b.max[k] = b.min[k] + std::fabs(number(400));
      b.has = r() % 9 != 0;
      if (r() % 13 == 0) b.min[1] = Inf, b.max[1] = -Inf;        // an empty ground
      if (r() % 40 == 0) b.max[r() % 3] = Nan;
      b.always = !b.has;
      for (int k = 0; k < 3; ++k) b.always |= !(b.min[k] <= b.max[k]);
    };
    table.clear();
    for (unsigned i = 0; i < count; ++i) make(boxes[i]), table.add(grounds[i], boxes[i].has ? boxes[i].min : nullptr, boxes[i].max);
    assert(table.count() == count);
    for (int move = 0; count && move < 10; ++move) {
      const unsigned i = r() % count;
      make(boxes[i]); table.move(grounds[i], boxes[i].has ? boxes[i].min : nullptr, boxes[i].max);
    }
    table.move(255 - (count == 256), boxes.empty() ? nullptr : boxes.back().min, boxes.empty() ? nullptr : boxes.back().max);
    if (count && grounds.back() == 255 - (count == 256)) boxes.back().always |= false, table.move(grounds.back(), boxes.back().has ? boxes.back().min : nullptr, boxes.back().max);
    for (unsigned i = 0; i < count; ++i) {
      assert(table.ground(i) == grounds[i] && table.place(grounds[i]) == int(i));
      if (!(count == 256 && i == 254)) assert(table.same(i, boxes[i].has ? boxes[i].min : nullptr, boxes[i].max));
    }
    if (count == 256) table.move(254, boxes[254].has ? boxes[254].min : nullptr, boxes[254].max);
    for (int query = 0; query < 20; ++query) {
      float low[3], high[3];
      for (int k = 0; k < 3; ++k) low[k] = number(1000), high[k] = low[k] + (query % 3 ? std::fabs(number(300)) : 0);
      if (query == 4) low[1] = -Inf;
      if (query == 5) high[1] = Inf;
      if (query == 6) low[r() % 3] = Nan;
      if (query == 7) for (int k = 0; k < 3; ++k) low[k] = high[k] = Nan;
      if (query == 8 && count) for (int k = 0; k < 3; ++k) low[k] = high[k] = boxes[r() % count].max[k];
      Near near; near.count = 0;
      table.near(low, high, near);
      assert(near.count == count);
      int walk = near.from(0);
      for (unsigned i = 0; i < count; ++i) {
        const Box& b = boxes[i];
        bool away = false;
        for (int k = 0; k < 3; ++k) away |= b.min[k] > high[k] || b.max[k] < low[k];
        const bool want = b.always || !away;
        assert(near.has(int(i)) == want);
        if (want) {assert(walk == int(i)); walk = near.from(walk + 1); ++kept;}
        ++asked;
      }
      assert(walk == -1);
    }
  }
#if defined(__ARM_NEON)
  const char* form = "NEON";
#else
  const char* form = "C++";
#endif
  std::printf("fast_bg_boxes_test ok (%s form): %lu of %lu kept\n", form, kept, asked);
}
