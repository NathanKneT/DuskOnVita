// patches/dusklight/0091 (--vita-fast-bg-boxes) and 0092 (--vita-fast-bg-prisms): the game's own terrain
// queries (d_bg_s.cpp, d_bg_s_acch.cpp, d_bg_w.cpp, d_bg_w_kcol.cpp) on a made-up place: two rooms' grounds
// in the game's collision format (hills, ceilings, walls, water, every pass code), and platforms, crates and
// ramps of their own that move, turn, lock, and are released and registered again. Actors walk, fall, swim
// and stand still there (dBgS_Acch::CrrPos), and cameras, arrows and shadows ask lines, floors and ceilings.
// Everything a query leaves behind has to be the same bit for bit with each switch off, on and in verify,
// and verify has to find a box or a triangle's byte that was tampered with.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <vector>
#define private public
#define protected public
#include "d/d_com_inf_game.h"
#include "d/d_bg_s.h"
#include "d/d_bg_s_acch.h"
#include "d/d_bg_s_gnd_chk.h"
#include "d/d_bg_s_lin_chk.h"
#include "d/d_bg_s_roof_chk.h"
#include "d/d_bg_s_spl_grp_chk.h"
#include "d/d_bg_w.h"
#include "d/d_bg_w_kcol.h"
#include "f_op/f_op_actor_mng.h"
#include "d/d_bg_s.cpp"
#include "d/d_bg_w_kcol.cpp"
#undef private
#undef protected

enum { List = 2, Boxes = 17, Prisms = 18 };
static int sMode[32];
static unsigned long sFast[32], sWalks[32], sVerified[32], sMissed[32];
extern "C" int twv_vita_fast_actor_mode(int which) {assert(which == List || which == Boxes || which == Prisms); return sMode[which];}
extern "C" void twv_vita_fast_actor_count(int which, int fast, int mismatch) {
  sFast[which] += fast != 0, sWalks[which] += fast == 2;
  if (mismatch >= 0) ++sVerified[which], sMissed[which] += mismatch;
}

// Big endian files.
struct File {
  std::vector<u8> bytes;
  std::size_t at() const {return bytes.size();}
  void u16be(unsigned v) {bytes.push_back(u8(v >> 8)); bytes.push_back(u8(v));}
  void u32be(u32 v) {u16be(v >> 16); u16be(v & 0xFFFF);}
  void f32be(float f) {u32 v; std::memcpy(&v, &f, 4); u32be(v);}
  void vec(const cXyz& v) {f32be(v.x); f32be(v.y); f32be(v.z);}
  void patch(std::size_t where, u32 v) {for (int i = 0; i < 4; ++i) bytes[where + i] = u8(v >> (24 - 8 * i));}
  void* keep() const {void* p = std::aligned_alloc(32, (bytes.size() + 63) & ~std::size_t(31)); std::memcpy(p, bytes.data(), bytes.size()); return p;}
};
using Random = std::mt19937;
static float frand(Random& r, float lo, float hi) {return lo + (hi - lo) * float(r() % 100001) * 1e-5f;}
static cXyz v3(float x, float y, float z) {cXyz v; v.x = x, v.y = y, v.z = z; return v;}
static cXyz sub(const cXyz& a, const cXyz& b) {return v3(a.x - b.x, a.y - b.y, a.z - b.z);}
static cXyz crossOf(const cXyz& a, const cXyz& b) {return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);}
static float dotOf(const cXyz& a, const cXyz& b) {return a.x * b.x + a.y * b.y + a.z * b.z;}
static bool unit(cXyz& v) {const float l = std::sqrt(dotOf(v, v)); if (l < 1e-3f) return false; v.x /= l, v.y /= l, v.z /= l; return true;}

struct Triangle {cXyz a, b, c; int code;};
struct Shape {
  std::vector<Triangle> triangles;
  void quad(const cXyz& a, const cXyz& b, const cXyz& c, const cXyz& d, int code) {
    triangles.push_back({a, b, c, code}); triangles.push_back({a, c, d, code});
  }
  // The six sides of a box, its normals outward (a crate) or inward (a hall).
  void box(const cXyz& lo, const cXyz& hi, int code, bool inward) {
    const cXyz p[8] = {v3(lo.x, lo.y, lo.z), v3(hi.x, lo.y, lo.z), v3(hi.x, lo.y, hi.z), v3(lo.x, lo.y, hi.z),
                       v3(lo.x, hi.y, lo.z), v3(hi.x, hi.y, lo.z), v3(hi.x, hi.y, hi.z), v3(lo.x, hi.y, hi.z)};
    const int sides[6][4] = {{4, 7, 6, 5}, {0, 1, 2, 3}, {0, 4, 5, 1}, {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}};
    for (auto& s : sides) inward ? quad(p[s[3]], p[s[2]], p[s[1]], p[s[0]], code) : quad(p[s[0]], p[s[1]], p[s[2]], p[s[3]], code);
  }
};

// The codes a triangle can have: what passes through it, wall codes 8 and 9, water, its special code.
constexpr int Codes = 64;
static void* sCodes;
static void makeCodes(Random& r) {
  File f;
  f.u32be(0x53504C43); f.u16be(0x14); f.u16be(Codes);
  for (int i = 0; i < Codes; ++i) {
    u32 through = 0;
    if (i % 4 == 3) through = 1u << (14 + r() % 10);
    if (i % 16 == 7) through |= 1u << 30;
    const u32 wall = i % 8 == 5 ? 8 : i % 8 == 6 ? 9 : r() % 8;
    const bool water = i >= Codes - 12;
    f.u32be(through | (r() % 16) << 24); f.u32be(wall << 8 | (r() & 3) << 24); f.u32be(r()); f.u32be(0);
    f.u32be((water ? 0x100 : 0) | (r() & 0xFF));
  }
  sCodes = f.keep();
}

// A room's ground: positions, normals, triangles, and the tree of cells down to 64 units.
struct Cell {bool leaf = true; std::vector<int> list; std::vector<Cell> children; std::size_t node = 0;};
static bool touches(const Triangle& t, const cXyz& lo, float width) {
  const float grow = 30.0f;
  const cXyz* p[3] = {&t.a, &t.b, &t.c};
  for (int k = 0; k < 3; ++k) {
    float mn = 1e9f, mx = -1e9f;
    for (auto* v : p) {const float x = (&v->x)[k]; mn = std::fmin(mn, x), mx = std::fmax(mx, x);}
    if (mn - grow > (&lo.x)[k] + width || mx + grow < (&lo.x)[k]) return false;
  }
  return true;
}
static void divide(Cell& cell, const std::vector<Triangle>& all, const std::vector<int>& from, const cXyz& lo, float width) {
  for (int i : from) if (touches(all[i - 1], lo, width)) cell.list.push_back(i);
  if (cell.list.size() <= 10 || width <= 64.0f) return;
  cell.leaf = false; cell.children.resize(8);
  const float half = width / 2;
  for (int i = 0; i < 8; ++i)
    divide(cell.children[i], all, cell.list, v3(lo.x + (i & 1 ? half : 0), lo.y + (i & 2 ? half : 0), lo.z + (i & 4 ? half : 0)), half);
  cell.list.clear();
}
static void* makeRoom(const Shape& shape, const cXyz& lo) {
  File f;
  std::vector<Triangle> kept; std::vector<cXyz> positions, normals; std::vector<std::array<unsigned, 6>> prisms; std::vector<float> heights;
  std::map<std::array<float, 3>, unsigned> known;
  const auto normal = [&](const cXyz& n) {
    auto [it, fresh] = known.try_emplace({n.x, n.y, n.z}, unsigned(normals.size()));
    if (fresh) normals.push_back(n);
    return it->second;
  };
  for (auto& t : shape.triangles) {
    cXyz n = crossOf(sub(t.b, t.a), sub(t.c, t.a));
    if (!unit(n)) continue;
    cXyz e1 = crossOf(n, sub(t.c, t.a)), e2 = crossOf(sub(t.b, t.a), n), e3 = crossOf(sub(t.c, t.b), n);
    if (!unit(e1) || !unit(e2) || !unit(e3)) continue;
    kept.push_back(t); positions.push_back(t.a); heights.push_back(dotOf(sub(t.b, t.a), e3));
    prisms.push_back({unsigned(positions.size() - 1), normal(n), normal(e1), normal(e2), normal(e3), unsigned(t.code)});
  }
  const std::size_t header = 0x38;
  for (std::size_t i = 0; i < header; ++i) f.bytes.push_back(0);
  f.patch(0, u32(f.at())); for (auto& p : positions) f.vec(p);
  f.patch(4, u32(f.at())); for (auto& n : normals) f.vec(n);
  while (f.at() % 4) f.bytes.push_back(0);
  f.patch(8, u32(f.at() - 0x10));
  for (std::size_t i = 0; i < prisms.size(); ++i) {f.f32be(heights[i]); for (unsigned v : prisms[i]) f.u16be(v);}
  const std::size_t blocks = f.at();
  f.patch(12, u32(blocks));
  std::vector<int> every; for (std::size_t i = 1; i <= kept.size(); ++i) every.push_back(int(i));
  // 8 x 4 x 8 cells of 512 units.
  std::vector<Cell> roots(256);
  for (int z = 0; z < 8; ++z) for (int y = 0; y < 4; ++y) for (int x = 0; x < 8; ++x)
    divide(roots[z << 5 | y << 3 | x], kept, every, v3(lo.x + x * 512.f, lo.y + y * 512.f, lo.z + z * 512.f), 512.0f);
  for (int i = 0; i < 256; ++i) f.u32be(0);
  std::vector<std::tuple<Cell*, std::size_t, std::size_t>> open; // cell, its entry, its parent's block
  for (int i = 0; i < 256; ++i) open.push_back({&roots[i], blocks + i * 4, blocks});
  std::vector<std::tuple<Cell*, std::size_t, std::size_t>> leaves;
  for (std::size_t i = 0; i < open.size(); ++i) {
    auto [cell, entry, parent] = open[i];
    if (cell->leaf) {leaves.push_back(open[i]); continue;}
    const std::size_t block = f.at();
    f.patch(entry, u32(block - parent));
    for (int k = 0; k < 8; ++k) f.u32be(0);
    for (int k = 0; k < 8; ++k) open.push_back({&cell->children[k], block + k * 4, block});
  }
  const std::size_t empty = f.at(); f.u16be(0); f.u16be(0);
  for (auto& [cell, entry, parent] : leaves) {
    std::size_t list = empty;
    if (!cell->list.empty()) {list = f.at(); f.u16be(0); for (int p : cell->list) f.u16be(unsigned(p)); f.u16be(0);}
    f.patch(entry, u32(list - parent) | 0x80000000u);
  }
  f.bytes[0x10] = 0x41; // thickness, unused
  File head; head.f32be(30.0f); head.vec(lo);
  for (u32 v : {~4095u, ~2047u, ~4095u, 9u, 3u, 5u}) head.u32be(v);
  std::memcpy(&f.bytes[0x10], head.bytes.data(), head.bytes.size());
  assert(0x10 + head.bytes.size() == header && kept.size() < 0x4000);
  return dBgWKCol::initKCollision(f.keep());
}
static Shape makeCountry(Random& r, const cXyz& lo) {
  Shape s;
  const int N = 16; const float step = 256.0f;
  std::vector<float> h((N + 1) * (N + 1));
  for (auto& v : h) v = frand(r, -260, 60);
  const auto point = [&](int x, int z) {return v3(lo.x + x * step, h[z * (N + 1) + x], lo.z + z * step);};
  const auto code = [&] {return int(r() % 4 ? 0 : r() % (Codes - 12));};
  for (int z = 0; z < N; ++z) for (int x = 0; x < N; ++x) s.quad(point(x, z), point(x, z + 1), point(x + 1, z + 1), point(x + 1, z), code());
  for (int i = 0; i < 26; ++i) { // halls and huts: walls, floors, ceilings
    const cXyz a = v3(lo.x + frand(r, 100, 3400), frand(r, -200, 100), lo.z + frand(r, 100, 3400));
    s.box(a, v3(a.x + frand(r, 150, 600), a.y + frand(r, 120, 420), a.z + frand(r, 150, 600)), code(), r() % 2);
  }
  for (int i = 0; i < 40; ++i) { // slopes of every angle, both ways up
    const cXyz a = v3(lo.x + frand(r, 100, 3900), frand(r, -200, 500), lo.z + frand(r, 100, 3900));
    s.triangles.push_back({a, v3(a.x + frand(r, -300, 300), a.y + frand(r, -200, 200), a.z + frand(r, -300, 300)),
                           v3(a.x + frand(r, -300, 300), a.y + frand(r, -200, 200), a.z + frand(r, -300, 300)), code()});
  }
  for (int i = 0; i < 9; ++i) { // ponds
    const cXyz a = v3(lo.x + frand(r, 0, 3000), frand(r, -150, 40), lo.z + frand(r, 0, 3000));
    const float w = frand(r, 300, 1000), d = frand(r, 300, 1000);
    s.quad(a, v3(a.x, a.y, a.z + d), v3(a.x + w, a.y, a.z + d), v3(a.x + w, a.y, a.z), Codes - 1 - int(r() % 12));
  }
  return s;
}

// A ground of its own in the game's format: a root group, one or two groups under it (one may be water),
// each with a tree of blocks.
static void* makeModel(const Shape& shape, Random& r) {
  const int groups = 1 + int(shape.triangles.size() > 8);
  struct Block {int first, count;};
  std::vector<Triangle> order; std::vector<int> groupOf; std::vector<std::vector<Block>> blocks(groups);
  for (int g = 0; g < groups; ++g) {
    std::vector<Triangle> mine;
    for (std::size_t i = 0; i < shape.triangles.size(); ++i) if (int(i * groups / shape.triangles.size()) == g) mine.push_back(shape.triangles[i]);
    for (std::size_t i = 0; i < mine.size(); i += 4) {
      const int n = int(std::min<std::size_t>(4, mine.size() - i));
      blocks[g].push_back({int(order.size()), n});
      for (int k = 0; k < n; ++k) order.push_back(mine[i + k]), groupOf.push_back(g + 1);
    }
  }
  File f;
  for (int i = 0; i < 13; ++i) f.u32be(0);
  const auto table = [&](int count, int at) {f.patch(at, u32(count)); f.patch(at + 4, u32(f.at()));};
  table(int(order.size() * 3), 0); for (auto& t : order) f.vec(t.a), f.vec(t.b), f.vec(t.c);
  table(int(order.size()), 8);
  for (std::size_t i = 0; i < order.size(); ++i) {f.u16be(i * 3); f.u16be(i * 3 + 1); f.u16be(i * 3 + 2); f.u16be(unsigned(order[i].code)); f.u16be(groupOf[i]);}
  int blockCount = 0; for (auto& b : blocks) blockCount += int(b.size());
  table(blockCount, 16); for (auto& b : blocks) for (auto& one : b) f.u16be(one.first);
  while (f.at() % 4) f.bytes.push_back(0);
  // Each group's tree: a root over its leaves.
  std::vector<int> treeOf; int tree = 0, block = 0;
  File trees;
  for (auto& b : blocks) {
    treeOf.push_back(tree);
    if (b.size() == 1) {trees.u16be(1); trees.u16be(0xFFFF); trees.u16be(block++); for (int k = 0; k < 7; ++k) trees.u16be(0xFFFF); ++tree; continue;}
    assert(b.size() <= 8);
    trees.u16be(0); trees.u16be(0xFFFF); for (int k = 0; k < 8; ++k) trees.u16be(k < int(b.size()) ? tree + 1 + k : 0xFFFF);
    for (std::size_t k = 0; k < b.size(); ++k) {trees.u16be(1); trees.u16be(tree); trees.u16be(block++); for (int j = 0; j < 7; ++j) trees.u16be(0xFFFF);}
    tree += 1 + int(b.size());
  }
  table(tree, 24); f.bytes.insert(f.bytes.end(), trees.bytes.begin(), trees.bytes.end());
  while (f.at() % 4) f.bytes.push_back(0);
  const std::size_t groupsAt = f.at();
  table(groups + 1, 32);
  for (int g = 0; g <= groups; ++g) {
    f.u32be(0); f.vec(v3(1, 1, 1)); f.u16be(0); f.u16be(0); f.u16be(0); f.u16be(0); f.vec(v3(0, 0, 0));
    f.u16be(g == 0 ? 0xFFFF : 0); f.u16be(g == 0 || g == groups ? 0xFFFF : g + 1); f.u16be(g == 0 ? 1 : 0xFFFF);
    f.u16be(0); f.u16be(0); f.u16be(g == 0 ? 0xFFFF : unsigned(treeOf[g - 1])); f.u32be(g == 2 && r() % 2 ? 0x100 : 0);
  }
  table(Codes, 40);
  for (int i = 0; i < Codes; ++i) {f.u32be(i % 4 == 3 ? 1u << (14 + r() % 10) : 0); f.u32be(i % 8 == 5 ? 0x800 : 0); f.u32be(0); f.u32be(0);}
  for (int g = 0; g <= groups; ++g) f.patch(groupsAt + g * 0x34, u32(f.at()));
  f.u32be(0x72000000); // the groups' name
  void* data = f.keep();
  return cBgS::ConvDzb(data);
}

// What the game's code needs around it.
static dBgS* sBgs;
dBgS& dComIfG_Bgsp() {return *sBgs;}
alignas(16) static unsigned char sInfo[sizeof(dComIfG_inf_c)] asm("g_dComIfG_gameInfo");
void* operator new(std::size_t n, JKRHeapToken) noexcept {return std::calloc(1, n);}
void* operator new[](std::size_t n, JKRHeapToken) noexcept {return std::calloc(1, n);}
void OSReport(const char*, ...) {}
void OSReport_Error(const char*, ...) {}
void OSReport_Warning(const char*, ...) {}
void OSPanic(const char* file, int line, const char* message, ...) {std::printf("panic %s:%d %s\n", file, line, message); std::abort();}

daHorse_c* dComIfGp_getHorseActor() {return nullptr;}
dVitaShadowFast_c* g_dVitaShadowFast = nullptr;

struct Hash {
  std::uint64_t h = 1469598103934665603ull;
  void bytes(const void* p, std::size_t n) {for (std::size_t i = 0; i < n; ++i) h = (h ^ static_cast<const u8*>(p)[i]) * 1099511628211ull;}
  template <class T> void add(const T& v) {static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>); bytes(&v, sizeof v);}
  void add(const cXyz& v) {bytes(&v, 12);}
  void poly(const cBgS_PolyInfo& p) {add(p.mPolyIndex); add(p.mBgIndex); add(p.mActorId);}
};

// A ground whose being met takes another away, or brings it back, in the middle of the query.
struct Meddler : dBgW {
  dBgW* other = nullptr; fopAc_ac_c* actor = nullptr; int met = 0;
  bool meddle(bool hit) {
    if (hit && ++met % 2 == 0) {if (other->ChkUsed()) sBgs->Release(other); else sBgs->Regist(other, actor);}
    return hit;
  }
  bool LineCheck(cBgS_LinChk* q) override {return meddle(dBgW::LineCheck(q));}
  bool GroundCross(cBgS_GndChk* q) override {return meddle(dBgW::GroundCross(q));}
  bool WallCorrect(dBgS_Acch* q) override {return meddle(dBgW::WallCorrect(q));}
  bool WallCorrectSort(dBgS_Acch* q) override {return meddle(dBgW::WallCorrectSort(q));}
  bool RoofChk(dBgS_RoofChk* q) override {return meddle(dBgW::RoofChk(q));}
  bool SplGrpChk(dBgS_SplGrpChk* q) override {return meddle(dBgW::SplGrpChk(q));}
};
// What the queries met, on a room's ground and on the others.
static unsigned long sMet[2][5];
static void met(int query, const cBgS_PolyInfo& p, bool hit) {
  if (hit && p.mBgIndex < 256 && sBgs->m_chk_element[p.mBgIndex].ChkUsed()) ++sMet[sBgs->m_chk_element[p.mBgIndex].m_actor_id >= 1000][query];
}

struct Mover {
  dBgW* ground; Mtx matrix; cXyz at, speed; float angle, turn; int kind; fopAc_ac_c* actor;
  void place() {
    const float s = std::sin(angle), c = std::cos(angle);
    const float m[3][4] = {{c, 0, s, at.x}, {0, 1, 0, at.y}, {-s, 0, c, at.z}};
    std::memcpy(matrix, m, sizeof m);
  }
};
struct Walker {fopAc_ac_c* actor; dBgS_Acch* acch; dBgS_AcchCir circles[3]; cXyz want; int kind; int rest;};
static fopAc_ac_c* makeActor(int id) {
  auto* actor = static_cast<fopAc_ac_c*>(std::aligned_alloc(16, (sizeof(fopAc_ac_c) + 31) & ~std::size_t(15)));
  std::memset(static_cast<void*>(actor), 0, sizeof *actor);
  static_cast<base_process_class*>(actor)->id = fpc_ProcID(id);
  return actor;
}

struct Tamper {int tick = -1, which = 0;};
static std::vector<std::uint64_t> play(unsigned seed, int list, int boxes, int prisms, int ticks, Tamper tamper = {}) {
  sMode[List] = list, sMode[Boxes] = boxes, sMode[Prisms] = prisms;
  Random r(seed);
  cM_initRnd(100, 200, 300);
  makeCodes(r);
  sBgs = new dBgS; sBgs->Ct();
  const cXyz corners[2] = {v3(-4096, -1024, -2048), v3(0, -1024, -2048)};
  dBgWKCol* rooms[2]; fopAc_ac_c* roomActors[2]; void* roomData[2];
  for (int i = 0; i < 2; ++i) {
    roomData[i] = makeRoom(makeCountry(r, corners[i]), corners[i]);
    rooms[i] = new dBgWKCol; rooms[i]->create(roomData[i], sCodes); rooms[i]->SetPriority(dBgW_Base::PRIORITY_0);
    roomActors[i] = makeActor(10 + i);
  }
  sBgs->Regist(rooms[0], roomActors[0]);
  std::vector<Mover> movers(60);
  for (std::size_t i = 0; i < movers.size(); ++i) {
    Mover& m = movers[i];
    if (i == 20) sBgs->Regist(rooms[1], roomActors[1]);
    Shape s;
    const float w = frand(r, 20, 160), h = frand(r, 10, 160), d = frand(r, 20, 160);
    s.box(v3(-w, 0, -d), v3(w, h, d), int(r() % Codes), false);
    if (r() % 2) s.triangles.push_back({v3(-w, h, d), v3(w, h + 60, d), v3(0, h, -d), int(r() % Codes)});
    if (r() % 3 == 0) s.box(v3(-w - 80, 0, -d), v3(-w - 40, h * 2, d), int(r() % Codes), false);
    m.at = v3(frand(r, -3900, 3900), frand(r, -250, 350), frand(r, -1900, 1900));
    m.speed = v3(frand(r, -6, 6), frand(r, -2, 2), frand(r, -6, 6)); m.angle = frand(r, -3, 3); m.turn = frand(r, -0.05f, 0.05f);
    m.kind = int(r() % 6); m.actor = makeActor(1000 + int(i));
    m.place();
    m.ground = i % 10 == 9 ? new Meddler : new dBgW;
    if (i % 10 == 9) static_cast<Meddler*>(m.ground)->other = movers[i - 1].ground, static_cast<Meddler*>(m.ground)->actor = movers[i - 1].actor;
    void* data = makeModel(s, r);
    const bool failed = m.ground->Set(static_cast<cBgD_t*>(data), m.kind == 5 ? cBgW::MOVE_BG_e | cBgW::LOCK_e : cBgW::MOVE_BG_e, &m.matrix);
    assert(!failed);
    m.ground->SetPriority(dBgW_Base::PRIORITY(r() % 3));
    sBgs->Regist(m.ground, m.actor);
  }
  std::vector<Walker> walkers(48);
  for (std::size_t i = 0; i < walkers.size(); ++i) {
    Walker& w = walkers[i];
    w.kind = int(i % 6); w.actor = makeActor(2000 + int(i)); w.rest = 0;
    w.acch = w.kind == 0 ? static_cast<dBgS_Acch*>(new dBgS_LinkAcch) : w.kind == 1 ? static_cast<dBgS_Acch*>(new dBgS_StatueAcch)
             : w.kind == 2 ? new dBgS_Acch : new dBgS_ObjAcch;
    if (w.kind == 2 && i % 4 == 2) w.acch->SetHorse();
    w.actor->current.pos = v3(frand(r, -3800, 3800), frand(r, 0, 400), frand(r, -1800, 1800));
    w.actor->old.pos = w.actor->current.pos;
    const int circles = 1 + int(r() % 3);
    for (int k = 0; k < circles; ++k) w.circles[k].SetWall(frand(r, 10, 60) + 40.0f * float(k), frand(r, 15, 90));
    w.acch->Set(w.actor, i == 40 ? 0 : circles, w.circles);
    if (i % 5 == 1) w.acch->OnWallSort();
    if (i % 2) w.acch->ClrRoofNone();
    if (i % 2) w.acch->SetRoofCrrHeight(frand(r, 20, 120));
    if (i % 7 == 3) w.acch->SetWaterNone();
    if (i % 9 == 4) w.acch->SetMoveBGOnly();
    if (i % 8 == 5) w.acch->OnLineCheck();
    if (i % 11 == 6) w.acch->SetWtrChkMode(0);
  }
  std::vector<std::uint64_t> out;
  for (int tick = 0; tick < ticks; ++tick) {
    for (std::size_t i = 0; i < movers.size(); ++i) {
      Mover& m = movers[i];
      if (r() % 400 == 0) { // a door is taken away, or comes back
        if (m.ground->ChkUsed()) sBgs->Release(m.ground); else sBgs->Regist(m.ground, m.actor);
      }
      if (m.kind <= 2) {m.at.x += m.speed.x, m.at.y += m.speed.y, m.at.z += m.speed.z;}
      if (m.kind == 2 || m.kind == 3) m.angle += m.turn;
      if (tick % 97 == 0) m.speed = v3(-m.speed.x, -m.speed.y, -m.speed.z);
      m.place();
      if (m.kind != 4 || tick % 16 == 0) m.ground->Move();
    }
    if (tick % 150 == 75) sBgs->Release(rooms[1]);
    if (tick % 150 == 95) { // the room comes back, in the same object, its bytes to be made again
      rooms[1]->create(roomData[(tick / 150) & 1], sCodes); rooms[1]->SetPriority(dBgW_Base::PRIORITY_0);
      sBgs->Regist(rooms[1], roomActors[1]);
    }
    // When the kept boxes are not about to be made again.
    if (tick >= tamper.tick && tamper.which == Boxes && s_bgBoxesGeneration == s_bgListGeneration) {
      tamper.which = 0;
      for (auto& m : movers) if (m.ground->ChkUsed()) m.ground->pm_grp[m.ground->m_rootGrpIdx].m_aab.mMax.y += 100.0f;
    }
    if (tick == tamper.tick && tamper.which == Prisms)
      for (int i = 0; i < s_prismKindsNum; ++i)
        for (int k = 0; k < s_prismKinds[i].count; ++k) if (s_prismKinds[i].kinds[k]) s_prismKinds[i].kinds[k] ^= 0x7F;
    Hash hash;
    for (std::size_t i = 0; i < walkers.size(); ++i) {
      Walker& w = walkers[i];
      cXyz& pos = w.actor->current.pos;
      w.actor->old.pos = pos;
      if (w.rest == 0 && r() % 60 == 0) w.rest = 40;
      if (w.rest > 0) --w.rest, w.want = v3(0, 0, 0);
      else if (r() % 30 == 0) w.want = v3(frand(r, -14, 14), 0, frand(r, -14, 14));
      w.actor->speed.y = std::fmax(w.actor->speed.y - 3.0f, -40.0f);
      if (r() % 50 == 0) w.actor->speed.y = frand(r, 10, 40);
      pos.x += w.want.x * (i % 8 == 5 ? 6 : 1), pos.z += w.want.z * (i % 8 == 5 ? 6 : 1), pos.y += w.actor->speed.y;
      if (r() % 500 == 0 || pos.y < -1500 || std::fabs(pos.x) > 4200 || std::fabs(pos.z) > 2100)
        pos = v3(frand(r, -4050, 4050), frand(r, 0, 500), frand(r, -2000, 2000)), w.actor->old.pos = pos;
      if (r() % 40 == 0) { // beside, on or under one of the other grounds
        const cXyz& near = movers[r() % movers.size()].at;
        pos = v3(near.x + frand(r, -180, 180), near.y + frand(r, -80, 220), near.z + frand(r, -180, 180)), w.actor->old.pos = pos;
      }
      w.actor->current.angle.y = w.actor->shape_angle.y = s16(r());
      w.acch->CrrPos(*sBgs);
      const dBgS_Acch& a = *w.acch;
      hash.add(pos); hash.add(w.actor->speed); hash.add(a.m_flags); hash.add(a.m_lin.mStart); hash.add(a.m_lin.mEnd);
      hash.add(a.m_wall_cyl.mCenter); hash.add(a.m_wall_cyl.mRadius); hash.add(a.m_wall_cyl.mHeight);
      hash.add(a.m_bg_index); hash.add(a.field_0x80); hash.add(a.field_0x90); hash.add(a.field_0x94); hash.add(a.m_ground_h);
      hash.add(a.field_0xa0.mNormal.x); hash.add(a.field_0xa0.mNormal.y); hash.add(a.field_0xa0.mD); hash.add(a.field_0xb8);
      hash.add(a.field_0xbc); hash.add(a.m_roof_height); hash.add(a.field_0xcc);
      hash.poly(a.m_gnd); hash.add(a.m_gnd.mNowY); hash.poly(a.m_roof); hash.add(a.m_roof.mNowY);
      hash.poly(a.m_wtr); hash.add(a.m_wtr.m_height); hash.add(a.m_wtr.m_flags);
      for (auto& c : w.circles) {hash.poly(c); hash.add(c.m_flags); hash.add(c.m_wall_angle_y); hash.add(c.m_wall_h_direct); hash.add(c.m_cir.GetCx()); hash.add(c.m_cir.GetCy());}
      met(0, a.m_gnd, a.ChkGroundHit()); met(1, a.m_roof, a.ChkRoofHit()); met(2, a.m_wtr, a.ChkWaterHit());
      for (auto& c : w.circles) met(3, c, c.ChkWallHit());
    }
    for (int q = 0; q < 24; ++q) {
      cXyz from = v3(frand(r, -4300, 4300), frand(r, -400, 700), frand(r, -2200, 2200));
      if (q % 2) {const cXyz& near = movers[r() % movers.size()].at; from = v3(near.x + frand(r, -200, 200), near.y + frand(r, -100, 300), near.z + frand(r, -200, 200));}
      cXyz to = v3(from.x + frand(r, -700, 700), from.y + frand(r, -500, 300), from.z + frand(r, -700, 700));
      if (q == 7) to = from;
      if (q == 8) to.x = from.x, to.z = from.z;
      dBgS_LinkLinChk link; dBgS_ArrowLinChk arrow; dBgS_CamLinChk camera; dBgS_ObjLinChk object;
      dBgS_LinChk* lines[4] = {&link, &arrow, &camera, &object};
      dBgS_LinChk& line = *lines[q & 3];
      line.Set(&from, &to, q % 5 ? nullptr : movers[r() % movers.size()].actor);
      const bool hit = sBgs->LineCross(&line);
      hash.add(hit); hash.poly(line); hash.add(line.mLin.mEnd);
      dBgS_GndChk any; dBgS_LinkGndChk linkFloor; dBgS_ObjGndChk_All all; dBgS_CamGndChk_Wtr water;
      dBgS_GndChk* floors[4] = {&any, &linkFloor, &all, &water};
      dBgS_GndChk& floor = *floors[q & 3];
      floor.SetPos(&from);
      if (q % 6 == 5) floor.OffWall();
      const f32 y = sBgs->GroundCross(&floor);
      hash.add(y); hash.poly(floor);
      dBgS_ObjRoofChk roof; roof.SetPos(from);
      const f32 top = sBgs->RoofChk(&roof);
      hash.add(top); hash.poly(roof);
      dBgS_WtrChk pond; pond.Set(from, from.y + frand(r, -50, 900));
      if (q % 4 == 1) pond.OnMoveBGOnly();
      const bool wet = sBgs->SplGrpChk(&pond);
      hash.add(wet); hash.add(pond.GetHeight()); hash.poly(pond); hash.add(pond.m_flags);
      met(4, line, hit); met(2, pond, wet); met(1, roof, top != G_CM3D_F_INF); met(0, floor, y != -G_CM3D_F_INF);
    }
    out.push_back(hash.h);
  }
  sBgs->Release(rooms[0]); sBgs->Release(rooms[1]); for (auto& m : movers) sBgs->Release(m.ground);
  return out;
}

extern "C" const char* __asan_default_options() {return "detect_leaks=0";} // the places are left standing
int main() {
  const int Ticks = 300;
  unsigned long ticks = 0;
  for (unsigned seed = 1; seed <= 2; ++seed) {
    const auto want = play(seed, 0, 0, 0, Ticks);
    const int ways[][3] = {{1, 0, 0}, {1, 1, 0}, {1, 0, 1}, {1, 1, 1}, {0, 2, 2}, {2, 2, 1}, {1, 1, 2}};
    for (auto& way : ways) {
      const auto got = play(seed, way[0], way[1], way[2], Ticks);
      for (int t = 0; t < Ticks; ++t) if (got[t] != want[t]) {
        std::printf("place %u, list %d boxes %d prisms %d: tick %d differs\n", seed, way[0], way[1], way[2], t);
        return 1;
      }
      ticks += Ticks;
    }
  }
  std::printf("%lu ticks the same; boxes: %lu queries, %lu went on as the original, %lu verified, %lu wrong; "
              "prisms: %lu queries, %lu verified, %lu wrong\n", ticks, sFast[Boxes], sWalks[Boxes], sVerified[Boxes], sMissed[Boxes],
              sFast[Prisms], sVerified[Prisms], sMissed[Prisms]);
  const char* const names[2] = {"rooms", "other grounds"};
  for (int i = 0; i < 2; ++i) {
    std::printf("%s: %lu floors, %lu ceilings, %lu waters, %lu walls, %lu lines\n", names[i], sMet[i][0], sMet[i][1], sMet[i][2], sMet[i][3], sMet[i][4]);
    for (unsigned long n : sMet[i]) assert(n > 500);
  }
  std::fflush(stdout);
  assert(sWalks[Boxes] > 500);
  assert(sFast[Boxes] > 100000 && sVerified[Boxes] > 100000 && sMissed[Boxes] == 0);
  assert(sFast[Prisms] > 100000 && sVerified[Prisms] > 100000 && sMissed[Prisms] == 0);
  play(5, 1, 2, 0, 60, {30, Boxes});
  assert(sMissed[Boxes] > 0);
  play(5, 1, 0, 2, 60, {30, Prisms});
  assert(sMissed[Prisms] > 0);
  std::puts("fast_bg_queries_test ok");
}
