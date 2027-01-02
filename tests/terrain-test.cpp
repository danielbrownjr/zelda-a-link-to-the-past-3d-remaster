#include "hd2d/terrain.h"
#include "hd2d/settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

// The linked room builder refers to these symbols. The overworld tests
// never use room assets or the developer's room camera.
extern "C" {
Hd2dPrefs g_hd2d_prefs = {};  // rooms.o reads wall_steep, whose default is zero
float g_hd2d_dev_zoom = 1.0f;
const uint16_t *Dungeon_ObjectTiles(int index) {
  static constexpr uint16_t peg[] = {0x210, 0x211, 0x212, 0x213};
  static constexpr uint16_t pillar[8] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff};
  if (index == 0x96) return peg;
  if (index == 5 || index == 6 || index == 0x65 || index == 0x66) return pillar;
  std::abort();
}
}

namespace {

Hd2dScene scene;
uint16_t vram[0x8000];
uint16_t colours[256];
uint16_t blocks[0x1000 * 4];

void Check(bool ok, const char *message) {
  if (!ok) {
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
  }
}

void SetCapture(int cells, int left, int top, bool dark) {
  scene = {};
  scene.w = scene.h = cells;
  scene.x0 = left * 8;
  scene.y0 = top * 8;
  scene.dark_world = dark;
  scene.vram = vram;
  scene.cgram = scene.full_colours = colours;
  // The blank tilemap must not match the block patterns for unrelated props.
  std::fill(std::begin(blocks), std::end(blocks), 1);
  scene.blocks = blocks;
  scene.bg_tile_addr = 0x2000;
  for (int y = 0; y < cells; y++)
    for (int x = 0; x < cells; x++) {
      const int wx = left + x, wy = top + y;
      scene.from[y * cells + x] = wx >= 0 && wx < 512 && wy >= 0 && wy < 512
          ? wy * 512 + wx : -1;
    }
}

bool IsLarge(int area) {
  // The eight 2-by-2 area heads shared by both worlds.
  constexpr int heads[] = {0x00, 0x03, 0x05, 0x18, 0x1b, 0x1e, 0x30, 0x35};
  return std::find(std::begin(heads), std::end(heads), area) != std::end(heads);
}

bool IsAreaHead(int area) {
  const int x = area % 8, y = area / 8;
  return !(x && IsLarge(area - 1)) && !(y && IsLarge(area - 8)) &&
         !(x && y && IsLarge(area - 9));
}

void TestArea(int screen) {
  const int area = screen & 63, margin = kHd2dMargin;
  Check(IsAreaHead(area), "select a canonical area head");
  SetCapture((IsLarge(area) ? 128 : 64) + 2 * margin,
             area % 8 * 64 - margin, area / 8 * 64 - margin, screen >= 64);
  std::printf("Terrain area %02x (%d x %d)\n", screen, scene.w, scene.h);
  std::fflush(stdout);
  hd2d::Terrain terrain;
  terrain.Build(scene);
  Check(!terrain.vertices().empty(), "terrain should retain visible geometry");
}

void TestModel(const char *name, int columns, int rows, bool fits) {
  // Use the Ice Palace's world anchor with blank tile and palette data. Vary
  // how much of the 40-by-41 model is inside the capture below and to its right.
  constexpr int cells = 64 + 2 * kHd2dMargin;
  SetCapture(cells, 385 - (cells - columns), 417 - (cells - rows), true);
  hd2d::Terrain terrain;
  terrain.Build(scene);
  const auto &vertices = terrain.vertices();
  const auto objects = std::count_if(vertices.begin(), vertices.end(), [](const hd2d::Vertex &v) {
    return v.material == hd2d::kMatObject;
  });
  std::printf("%s: %zu vertices, %td object vertices\n", name, vertices.size(), objects);
  Check(!vertices.empty(), "capture should retain its terrain geometry");
  Check((objects > 0) == fits, "only a model whose full footprint fits should emit object geometry");
}

void TestFittingModels() {
  TestModel("Model inside capture", 48, 49, true);
  TestModel("Model fitting both edges exactly", 40, 41, true);
}

void TestHammerPeg() {
  SetCapture(64, 0, 0, true);
  scene.indoors = scene.skulls = true;
  scene.num_rooms = 1;
  scene.rooms[0].number = 1;
  scene.bg_tile_addr = 0;
  for (int i = 0; i < 64 * 64; i++) {
    const int x = i % 64, y = i / 64;
    const bool wall = x < 5 || y < 5 || x >= 59 || y >= 59;
    scene.attr[i] = wall;
    scene.words[i] = wall ? 0x102 : 0xe0;
  }
  colours[1] = 31;
  // A peg beside a pot. Both get replacement slots. Only the last tile differs.
  for (int i = 0; i < 4; i++) {
    const int at = (24 + i % 2) * 64 + 24 + i / 2;
    scene.words[at] = Dungeon_ObjectTiles(0x96)[i] | 0x2000;
    scene.words[at + 2] = Dungeon_ObjectTiles(0x96)[i] + (i == 3);
    scene.attr[at] = 0x70;
    scene.attr[at + 2] = 0x71;
  }
  for (int tile = 0x210; tile <= 0x214; tile++) std::fill_n(vram + tile * 16, 8, 0xff);
  hd2d::Terrain terrain;
  terrain.Build(scene);
  Check(terrain.skull_pots().size() == 1 && terrain.skull_pots()[0].x == 26 * 8,
        "only the pot should be replaced with a skull");
  Check(std::any_of(terrain.vertices().begin(), terrain.vertices().end(), [](const hd2d::Vertex &v) {
    return v.material == hd2d::kMatObject && v.x > 24 * 8 && v.x < 26 * 8 && v.y > 0;
  }), "the hammer peg should keep its raised tile drawing");
  std::puts("PASS dark-world hammer peg and adjacent pot");
}

}  // namespace

int main(int argc, char **argv) {
  if (argc == 2 && std::strcmp(argv[1], "--fit") == 0) {
    TestFittingModels();
    return 0;
  }
  if (argc == 3 && std::strcmp(argv[1], "--area") == 0) {
    char *end;
    const long screen = std::strtol(argv[2], &end, 16);
    Check(end != argv[2] && *end == '\0' && screen >= 0 && screen < 128, "expected a hexadecimal area");
    TestArea(screen);
    return 0;
  }
  Check(argc == 1, "usage: terrain-test.out [--area hex | --fit]");

  int areas = 0;
  for (int screen = 0; screen < 128; screen++)
    if (IsAreaHead(screen & 63)) {
      TestArea(screen);
      ++areas;
    }
  Check(areas == 80, "expected 80 canonical area configurations");
  std::printf("PASS %d terrain configurations\n", areas);
  TestFittingModels();
  TestModel("Model clipped at right edge", 39, 41, false);
  TestModel("Model clipped at bottom edge", 40, 40, false);
  TestModel("Model with only its anchor in the capture", 1, 1, false);
  std::puts("PASS terrain model bounds");
  TestHammerPeg();
}
