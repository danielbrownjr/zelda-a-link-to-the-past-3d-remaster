// ROM-free differential checks for the room fast path. Build real geometry
// for every accepted map, including the intermediate maps in a sequence.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
extern "C" {
#include "src/assets.h"
#include "src/zelda_rtl.h"
#include "hd2d/hd2d.h"
#include "hd2d/settings.h"
}
#include "hd2d/terrain.h"

namespace {
using hd2d::Terrain;
using Ranges = std::vector<std::pair<int, int>>;
Hd2dScene s;
uint16_t art[0x8000], colours[256], objects[0x8000];
int accepted, refused;

constexpr int At(int x, int y) { return y * 64 + x; }

void Rect(int x, int y, int w, int h, int attr, int word) {
  for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) {
    s.attr[At(x + c, y + r)] = attr;
    s.words[At(x + c, y + r)] = word;
  }
}

void Start() {
  std::memset(&s, 0, sizeof(s));
  s.indoors = true;
  s.w = s.h = 64;
  s.num_rooms = 1;
  s.rooms[0].number = 1;
  s.vram = art;
  s.cgram = s.full_colours = colours;
  std::fill_n(art, 0x8000, 0x00ff);
  std::fill_n(colours, 256, 0x2b5f);
  Rect(0, 0, 64, 64, 1, 0x102);
  Rect(5, 5, 54, 54, 0, 0xe0);
}

template<class T>
bool Same(const std::vector<T> &a, const std::vector<T> &b) {
  return a.size() == b.size() && (a.empty() || !std::memcmp(a.data(), b.data(), sizeof(T) * a.size()));
}

void Compare(const Terrain &kept, const char *label) {
  Terrain rebuilt;
  rebuilt.Build(s);
  if (!Same(kept.vertices(), rebuilt.vertices()) || !Same(kept.spare(), rebuilt.spare()) ||
      !Same(kept.painted(), rebuilt.painted()) || !Same(kept.fires(), rebuilt.fires()) ||
      !Same(kept.skull_pots(), rebuilt.skull_pots())) {
    std::fprintf(stderr, "unsafe reuse: %s (vertices %zu vs %zu)\n", label, kept.vertices().size(), rebuilt.vertices().size());
    std::exit(2);
  }
  for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++)
    assert(kept.GroundAt(8*x+4, 8*y+4) == rebuilt.GroundAt(8*x+4, 8*y+4));
}

void Edit(Terrain &t, const char *label, int expected) {
  const auto *p = t.vertices().data();
  Ranges changed;
  const bool reuse = t.Clear(s, &changed);
  if (reuse) {
    Compare(t, label);
    assert(p == t.vertices().data() && changed.empty());
    ++accepted;
  } else {
    assert(changed.empty());
    ++refused;
  }
  std::printf("%s reuse=%d reason=%d\n", label, reuse, t.refused_);
  if (expected >= 0 && (reuse != (expected == 0) || t.refused_ != expected)) {
    std::fprintf(stderr, "%s expected %d received %d\n", label, expected, t.refused_);
    std::exit(3);
  }
}

void Ordinary() {
  Start();
  Terrain t;
  t.Build(s);
  assert(!t.vertices().empty());
  Rect(20, 20, 2, 2, 0, 0xe1);
  Edit(t, "floor", 0);
  Rect(20, 20, 2, 2, 0, 0xe0);
  Edit(t, "revert to first words", 0);
  Rect(20, 20, 8, 8, 0, 0xd2);
  Edit(t, "64 cells", 0);
  Rect(20, 20, 13, 5, 0, 0xd3);
  Edit(t, "65 cells", 22);
  Rect(20, 20, 13, 5, 0, 0xe0);
  Rect(20, 20, 8, 8, 0, 0xd2);
  Edit(t, "failed edit did not advance words", 25);
  const int i = At(28, 28);
  for (int word : {0, 0x18c9, 0x1a4, 0x404e, 0x8104, 0x2112, 0x0f6, 0x1f1, 0x165, 0x1b3, 0x21ed}) {
    s.words[i] = word;
    Edit(t, "new pattern", 29);
  }
  s.words[i] = 0xe1;
  s.attr[i] = 2;
  Edit(t, "changed attribute", 22);
  s.attr[i] = 0;
  s.rooms[0].low[0] = 1;
  Edit(t, "height metadata", 21);
  s.rooms[0].low[0] = 0;
  s.rooms[0].number++;
  Edit(t, "room change", 21);
  t.Build(s);
  s.words[i] = 0xe0;
  Edit(t, "new room", 0);
  s.words[i] = 0xe1;
  s.bg_tile_addr += 16;
  Edit(t, "tile base", 21);
  s.bg_tile_addr = 0;
  s.x0++;
  Edit(t, "origin", 1);
  --s.x0;
  s.skulls = true;
  Edit(t, "skull art", 21);
  s.skulls = false;
  colours[1] ^= 1;
  Edit(t, "changed sampled palette", 32);
  colours[1] ^= 1;
  art[0x102*16] ^= 1;
  Edit(t, "changed sampled border tile", 32);
  art[0x102*16] ^= 1;
  s.words[i] = 0x100;
  t.Build(s);
  s.words[i] = 0xe0;
  Edit(t, "old pattern", 29);
  s.attr[i] = 8;
  t.Build(s);
  s.attr[i] = 0;
  Edit(t, "prior attribute", 31);
}

void Neighbours() {
  Terrain t;
  for (const auto &feature : {std::pair<int,const char *>{2, "furniture"}, {4, "wall"}, {0x80, "door"}, {0x20, "pit"}}) {
    Start();
    Rect(24, 24, 4, 2, feature.first, 0x10c);
    t.Build(s);
    // All four sides. Exercise the real alternatives instead of assuming a safe distance.
    for (int i : {At(24,23), At(28,24), At(25,26), At(23,25)}) {
      s.words[i] = 0xe1;
      // The object samples the row immediately above to choose the floor under it.
      const bool read = feature.first == 2 && i == At(24,23);
      Edit(t, feature.second, read ? 28 : -1);
      if (t.refused_) t.Build(s);
    }
  }
  Start();
  Rect(20, 21, 8, 10, 0x20, 0xdf);
  Rect(20, 31, 8, 1, 0x28, 0xdf);
  t.Build(s);
  s.words[At(40,40)] = 0xe1;
  Edit(t, "painted pit", 30);
  Terrain separate;
  Start();
  separate.Build(s);
  s.words[At(40,40)] = 0xe1;
  Edit(separate, "independent terrain", 0);
  t.Build(s);
  s.words[At(40,40)] = 0xe0;
  Edit(t, "fresh dependency set", 0);
}

// Reconstruct each pit, then replay just the advertised range over the
// preceding CPU buffer. The full build remains the independent oracle.
void Structural() {
  Start();
  Terrain t;
  std::pair<int, int> patch;
  t.Build(s, &patch);
  assert(patch.first < 0);
  int partial = 0, whole = 0;
  for (int step = 0; step < 8; step++) {
    auto mirror = t.vertices();
    Rect(16 + (step % 4) * 2, 20, 2, 2, step < 4 ? 0x20 : 0, step < 4 ? 0xe1 : 0xe0);
    Ranges cleared;
    assert(!t.Clear(s, &cleared) && cleared.empty());
    t.Build(s, &patch);
    Compare(t, "structural rebuild");
    const auto &next = t.vertices();
    if (patch.first < 0) {
      ++whole;
      continue;
    }
    assert(mirror.size() == next.size() && patch.second > patch.first && (size_t)patch.second <= next.size());
    assert(!Same(mirror, next));
    std::copy(next.begin()+patch.first, next.begin()+patch.second, mirror.begin()+patch.first);
    assert(Same(mirror, next));
    ++partial;
  }
  const size_t before = t.vertices().size();
  Rect(24,24,4,2,2,0x10c);
  t.Build(s, &patch);
  Compare(t, "changed size");
  assert(before != t.vertices().size() && patch.first < 0);
  std::printf("PASS structural mesh oracle, %d exact patches and %d full transfers\n", partial, whole);
  assert(partial > 0);
}

// Build each opening alone, then compose its changes in row order relative
// to the same closed wall. East and west occupy the same rows. A combined
// pass must retain every untouched triangle before, between and after cuts.
void Doorways() {
  using V = hd2d::Vertex;
  using Row = std::vector<V>;
  struct Cut { size_t first, end; Row insert; };
  auto difference = [](const Row &before, const Row &after) {
    size_t first = 0, b = before.size(), a = after.size();
    while (first < b && first < a && !std::memcmp(&before[first], &after[first], sizeof(V))) ++first;
    while (b > first && a > first && !std::memcmp(&before[b-1], &after[a-1], sizeof(V))) --b, --a;
    return Cut{first, b, Row(after.begin() + first, after.begin() + a)};
  };
  Row wall[64];
  std::vector<Cut> cuts[64];
  for (int mask : {0, 1, 2, 4, 8, 15}) {
    Start();
    // Leave a repeated outer border and a distinct four-cell solid wall.
    // An opening through the border alone need not intersect any triangles.
    Rect(2, 2, 60, 60, 4, 0x10c);
    Rect(6, 6, 52, 52, 0, 0xe0);
    if (mask & 1) Rect(31, 0, 2, 6, 0x80, 0x111);
    if (mask & 2) Rect(31, 58, 2, 6, 0x80, 0x111);
    if (mask & 4) Rect(0, 31, 6, 2, 0x80, 0x111);
    if (mask & 8) Rect(58, 31, 6, 2, 0x80, 0x111);
    Terrain t;
    t.Build(s);
    float edge;
    assert(t.DoorAt(256, 24, &edge) == (mask & 1 ? Terrain::kNorth : Terrain::kNoDoor));
    assert(t.DoorAt(256, 490, &edge) == (mask & 2 ? Terrain::kSouth : Terrain::kNoDoor));
    assert(t.DoorAt(24, 256, &edge) == (mask & 4 ? Terrain::kWest : Terrain::kNoDoor));
    assert(t.DoorAt(490, 256, &edge) == (mask & 8 ? Terrain::kEast : Terrain::kNoDoor));
    const auto &mesh = t.vertices();
    int jamb = 0, hollow = 0;
    for (const V &v : mesh) {
      jamb += v.material == hd2d::kMatJamb || v.material == hd2d::kMatJambSouth;
      hollow += v.material == hd2d::kMatHollow || v.material == hd2d::kMatHollowSouth;
    }
    assert(mask ? (jamb > 900 && hollow > 900) : (!jamb && !hollow));
    int offset = 0, double_cuts = 0, untouched = 0;
    for (int y = 0; y < 64; ++y) {
      int first, n;
      t.Rows(1, 8*y, 8*y, &first, &n);
      assert(first == offset && n > 0 && n % 3 == 0 && size_t(first + n) <= mesh.size());
      offset += n;
      Row row(mesh.begin() + first, mesh.begin() + offset);
      auto &base = wall[y];
      if (!mask) {
        base.swap(row);
      } else if (mask == 15) {
        double_cuts += cuts[y].size() == 2;
        untouched += cuts[y].empty();
        Row expected;
        size_t cursor = 0;
        for (const auto &c : cuts[y]) {
          assert(c.first >= cursor);
          expected.insert(expected.end(), base.begin() + cursor, base.begin() + c.first);
          expected.insert(expected.end(), c.insert.begin(), c.insert.end());
          cursor = c.end;
        }
        expected.insert(expected.end(), base.begin() + cursor, base.end());
        assert(Same(row, expected));
      } else if (!Same(row, base)) {
        cuts[y].push_back(difference(base, row));
      }
    }
    assert(size_t(offset) == mesh.size());  // no furniture in this room
    if (mask != 15) continue;
    assert(double_cuts >= 2 && untouched >= 40);
    // The second pit extends the first. Its changed span is small enough to
    // patch, but an open doorway still requires a complete buffer transfer.
    assert(mesh.size() * sizeof(V) <= (32u << 20));
    for (int k = 0; k < 2; ++k) {
      Rect(23 + 2*k, 34, 2, 2, 0x20, 0xe1);
      Ranges changed;
      assert(!t.Clear(s, &changed) && t.refused_ == 22 && changed.empty());
      Row before = mesh;
      std::pair<int, int> patch;
      t.Build(s, &patch);
      assert(patch.first < 0 && !Same(before, mesh));
      if (k == 1) {
        assert(before.size() == mesh.size());
        const Cut span = difference(before, mesh);
        assert(span.end > span.first && span.end - span.first < mesh.size() / 2);
      }
      Compare(t, "four doors and a collapsing floor");
    }
  }
  std::puts("PASS four directional openings, exact combined rows and full transfer guard");
}

// The middle wall cell is divided by a diagonal from (120,128) to
// (128,120). Check both the half-floor and the rise at every mesh corner.
void DiagonalHeights() {
  for (int turn = 0; turn < 4; ++turn) {
    Start();
    for (int j = 0; j < 21; ++j) {
      const int w = 21 - j;
      Rect(turn & 1 ? 59 - w : 5, turn & 2 ? 58 - j : 5 + j, w, 1, 4, 0x105);
    }
    Terrain t;
    t.Build(s);
    bool seen[5][5] = {};
    for (const auto &v : t.vertices()) {
      if (v.material != hd2d::kMatGround) continue;
      const float x = turn & 1 ? 512 - v.u : v.u;
      const float y = turn & 2 ? 512 - v.v : v.v;
      if (x < 120 || y < 120 || x > 128 || y > 128) continue;
      assert(v.y == std::max(0.0f, 248 - x - y));
      seen[(int(y) - 120) / 2][(int(x) - 120) / 2] = true;
    }
    for (const auto &line : seen)
      for (bool point : line) assert(point);
  }
  std::puts("PASS all four diagonal wall orientations and shared corner heights");
}

void SkullLifts() {
  Start();
  s.skulls = true;
  s.x0 = 384;
  s.y0 = -128;
  auto square = [](int x, int y, int attr, int word) {
    for (int k = 0; k < 4; ++k)
      Rect(x + k % 2, y + k / 2, 1, 1, attr, word | ((k & 1) << 14) | ((k >> 1) << 4));
  };
  for (int k = 0; k < 4; ++k) square(24 + 4 * (k % 2), 24 + 4 * (k / 2), 0x70 + k, 0x128);
  // The same tile pattern on a wall has no matching pot geometry.
  square(60, 60, 1, 0x128);
  Terrain t;
  t.Build(s);
  assert(t.skull_pots().size() == 4);
  square(28, 24, 0, 0xd0e);
  square(60, 60, 0, 0xd0e);
  Edit(t, "missing second pot plate", 26);
  assert(t.skull_pots().size() == 4);
  square(60, 60, 1, 0x128);
  auto verify = [&](size_t remaining) {
    Ranges changes;
    if (!t.Clear(s, &changes) || changes.empty()) {
      std::fprintf(stderr, "expected skull patches, refusal %d\n", t.refused_);
      std::exit(4);
    }
    Terrain rebuilt;
    rebuilt.Build(s);
    assert(rebuilt.skull_pots().size() == remaining);
    assert(Same(t.skull_pots(), rebuilt.skull_pots()));
  };
  // Leave one neighbour in the same row and one in the same column.
  square(24, 28, 0, 0xd0e);
  verify(2);
  square(24, 24, 0, 0xd0e);
  verify(1);
  square(28, 28, 0, 0xd0e);
  verify(0);
  std::puts("PASS skull lifts preserve the remaining draw positions and reject incomplete batches");
}

void Pot() {
  Start();
  const int i = At(24,24);
  Rect(24,24,2,2,0x70,0x128);
  s.words[i+1] = 0x4128;
  s.words[i+64] = 0x138;
  s.words[i+65] = 0x4138;
  Terrain t;
  t.Build(s);
  s.attr[i] = 0;
  s.words[i] = 0xe0;
  Edit(t, "partial pot", 24);
  Rect(24,24,2,2,0,0xe0);
  Ranges changes;
  if (!t.Clear(s, &changes) || changes.empty()) {
    std::fprintf(stderr, "expected pre-existing pot patches, refusal %d\n", t.refused_);
    std::exit(4);
  }
  s.words[At(37,37)] = 0xe1;
  Edit(t, "pot invalidates footprint", 32);
  std::puts("PASS whole pot keeps existing non-empty vertex patches");
}
} // namespace

int main() {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  ZeldaInitialize();
  std::fill_n(objects, 0x8000, 0x1ed);
  g_asset_ptrs[69] = reinterpret_cast<const uint8 *>(objects);
  g_asset_sizes[69] = sizeof(objects);
  Ordinary();
  Neighbours();
  Structural();
  Doorways();
  DiagonalHeights();
  Pot();
  SkullLifts();
  std::printf("PASS %d floor reuses compared with fresh geometry, %d refusals\n", accepted, refused);
}
