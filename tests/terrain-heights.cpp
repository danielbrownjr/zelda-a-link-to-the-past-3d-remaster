// ROM-free height queries use the production room and terrain builders.
#include "hd2d/terrain.h"
#include "hd2d/settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
Hd2dScene scene;
uint16_t art[0x8000], colours[256], objects[0x8000];
}

extern "C" {
Hd2dPrefs g_hd2d_prefs = {};
float g_hd2d_dev_zoom = 1.0f;
// Synthetic object signatures, as in the room-update fixture.
const uint16_t *Dungeon_ObjectTiles(int) { return objects; }
}

namespace {
using hd2d::Terrain;
constexpr int kCells = 64;
constexpr float kCell = 8;
int scenes, heights;

void Check(bool ok, const char *label) {
  if (!ok) {
    std::fprintf(stderr, "terrain heights failed %s\n", label);
    std::exit(1);
  }
}

void Height(float actual, float expected, const char *label) {
  if (!std::isfinite(actual) || std::fabs(actual - expected) > 0.0001f) {
    std::fprintf(stderr, "%s expected %.4f, got %.4f\n", label, expected, actual);
    std::exit(1);
  }
  ++heights;
}

void Rect(int x, int y, int w, int h, int attr, int word, bool low = false) {
  Check(x >= 0 && y >= 0 && w > 0 && h > 0 &&
        x + w <= kCells && y + h <= kCells, "fixture rectangle");
  for (int r = y; r < y + h; ++r) for (int c = x; c < x + w; ++c) {
    const int i = r * kCells + c;
    scene.attr[i] = attr;
    scene.words[i] = word;
    scene.rooms[0].low[i] = low;
  }
}

void Start(int x0, int y0) {
  scene = {};
  scene.indoors = true;
  scene.w = scene.h = kCells;
  scene.x0 = x0;
  scene.y0 = y0;
  scene.num_rooms = 1;
  scene.rooms[0].number = 1;
  scene.rooms[0].group2 = -1;
  scene.vram = art;
  scene.cgram = scene.full_colours = colours;
  std::fill_n(art, 0x8000, 0x00ff);
  std::fill_n(colours, 256, 0x2b5f);
  std::fill_n(objects, 0x8000, 0x1ed);
  Rect(0, 0, kCells, kCells, 1, 0x102);
  Rect(5, 5, 54, 54, 0, 0xe0);
}

void Build(Terrain &t) {
  t.Build(scene);
  Check(t.indoors() && !t.vertices().empty(), "production room geometry");
  ++scenes;
}

void Expect(const Terrain &t, int x, int y, float ground, float feet,
            Terrain::Way way = Terrain::kNoDoor) {
  for (float fraction : {0.25f, 0.5f, 0.75f}) {
    const float wx = scene.x0 + (x + fraction) * kCell;
    const float wy = scene.y0 + (y + fraction) * kCell;
    float edge = 0;
    Check(t.DoorAt(wx, wy + 6, &edge) == way, "fixture door direction");
    for (bool below : {false, true}) {
      Height(t.GroundAt(wx, wy, below), ground, "local ground height");
      Height(t.FeetAt(wx, wy, wy + 6, below), feet, "walking height");
    }
  }
}

void Interior(int x0, int y0) {
  Start(x0, y0);
  Terrain t;
  Build(t);
  for (int y : {-1, 0, 5, 32, 58, 63, 64})
    for (int x : {-1, 0, 5, 32, 58, 63, 64}) Expect(t, x, y, 0, 0);
  std::puts("PASS interior, capture edges and exterior height queries");
}

void Doors(int x0, int y0) {
  for (Terrain::Way way : {Terrain::kNorth, Terrain::kSouth, Terrain::kWest, Terrain::kEast}) {
    Start(x0, y0);
    const bool vertical = way == Terrain::kNorth || way == Terrain::kSouth;
    const bool far = way == Terrain::kSouth || way == Terrain::kEast;
    const int end = far ? 59 : 0;
    Rect(vertical ? 31 : end, vertical ? end : 31,
         vertical ? 2 : 5, vertical ? 5 : 2, 0x80, 0x10c);
    Terrain t;
    Build(t);
    for (int d = -1; d <= 5; ++d) {
      const int p = end + d;
      for (int width = 31; width <= 32; ++width) {
        const bool opening = d >= 0 && d < 5;
        const bool exterior = far ? d == 5 : d == -1;
        Expect(t, vertical ? width : p, vertical ? p : width, 0, 0,
               opening || exterior ? way : Terrain::kNoDoor);
      }
    }
  }
  std::puts("PASS entry and exit heights for north, south, west and east doorways");
}

// These are ordinary generated layouts. All assertions run with the preserved
// bounds correction in place. No test removes it or executes a prior version.
void Columns(int x0, int y0) {
  for (int kind = 0; kind < 6; ++kind) {
    Start(x0, y0);
    const bool north_floor = kind == 1 || kind == 5;
    const bool south_floor = kind >= 2 && kind <= 4;
    const int first = north_floor ? 8 : 0, last = south_floor ? 56 : 64;
    Rect(31, first, 2, last - first, 0x80, 0x10c);
    // A lower floor lies three eight-pixel cells below the upper floor.
    // The selected upper group leaves that floor outside the visible group.
    if (north_floor) Rect(5, 5, 54, 3, kind == 5 ? 8 : 0, 0xe0, true);
    if (south_floor) Rect(5, 56, 54, 3, kind == 3 ? 9 : 0, 0xe0, kind == 4);
    Terrain t;
    Build(t);
    const float expected = kind == 1 || kind == 4 ? -24 : 0;
    if (north_floor) {
      const float wx = x0 + 31.5f * kCell, wy = y0 + 7.5f * kCell;
      Check(!t.FloorAt(wx, wy), "lower floor is outside the visible group");
      Height(t.GroundAt(wx, wy), -24, "known lower floor height");
    }
    if (south_floor) {
      const float wx = x0 + 31.5f * kCell, wy = y0 + 56.5f * kCell;
      Check(t.FloorAt(wx, wy) == (kind != 4), "southern floor visibility");
      Height(t.GroundAt(wx, wy), expected, "known southern floor height");
    }
    for (int y = first; y < last; ++y)
      for (int x : {31, 32}) Expect(t, x, y, 0, expected);
    if (north_floor) Expect(t, 31, 6, -24, -24);
    if (south_floor) Expect(t, 31, 57, expected, expected);
  }
  std::puts("PASS column endpoints at both edges, opposite floor, visible floor and floor attributes");
}

void StairAndHeightRules(int x0, int y0) {
  Start(x0, y0);
  Rect(31, 8, 2, 56, 0x80, 0x10c);
  Rect(5, 5, 54, 3, 0, 0xe0, true);
  Rect(30, 32, 1, 1, 0x30, 0x10c);
  Terrain stairs;
  Build(stairs);
  Expect(stairs, 31, 32, 0, 0);
  Expect(stairs, 31, 40, 0, -24);

  Start(x0, y0);
  Rect(31, 8, 2, 48, 0x80, 0x10c);
  Rect(5, 5, 54, 3, 0, 0xe0, true);
  Terrain lower;
  Build(lower);
  const float wx = x0 + 31.5f * kCell, wy = y0 + 7.5f * kCell;
  const float door_y = y0 + 8.5f * kCell + 6;
  float edge = 0;
  Check(lower.DoorAt(wx, door_y, &edge) == Terrain::kNoDoor, "height-rule column");
  for (bool below : {false, true}) {
    Height(lower.GroundAt(wx, wy, below), -24, "lower standing position");
    Height(lower.GroundAt(wx, y0 + 56.5f * kCell, below), 0, "upper destination floor");
    Height(lower.FeetAt(wx, wy, door_y, below), -24, "keep a standing position below the destination");
  }
  std::puts("PASS stair neighbors and retained lower standing height");
}
}  // namespace

int main() {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  const int origins[][2] = {{0, 0}, {512, -256}, {-80, 96}};
  for (const auto &origin : origins) {
    Interior(origin[0], origin[1]);
    Doors(origin[0], origin[1]);
    Columns(origin[0], origin[1]);
    StairAndHeightRules(origin[0], origin[1]);
  }
  std::printf("PASS terrain walking heights, %d generated scenes and %d height assertions\n", scenes, heights);
}
