#include "assets.h"
#include "util.h"
#include <errno.h>
#include <string.h>

const uint8 *g_asset_ptrs[kNumberOfAssets];
uint32 g_asset_sizes[kNumberOfAssets];
static uint8 *g_asset_storage;

// Version 0 emits a signature, reserves 32 bytes, then writes the asset and key tables.
enum { kAssetHeaderSize = 88, kAssetTableEnd = kAssetHeaderSize + kNumberOfAssets * 4,
       kMaxAssetsSize = 64 * 1024 * 1024 };

bool ValidateDialogueAssets(MemBlk text, MemBlk font) {
  size_t count;
  if (!PackedArrayCount(text, &count) || count != 2 ||
      !PackedArrayCount(FindIndexInMemblk(text, 0), &count) ||
      !PackedArrayCount(FindIndexInMemblk(text, 1), &count) || count < 397 ||
      !PackedArrayCount(font, &count) || count != 2 ||
      FindIndexInMemblk(font, 0).size != 0x1000)
    return false;
  MemBlk widths = FindIndexInMemblk(font, 1);
  if (widths.size < 99 || widths.size > 128) return false;
  for (size_t i = 0; i < widths.size; i++)
    if (widths.ptr[i] < 1 || widths.ptr[i] > 8) return false;
  return true;
}

bool ParseAssetTable(MemBlk file, MemBlk *records) {
  static const uint8 signature[] = { kAssets_Sig };
  if (!file.ptr || file.size < kAssetTableEnd || file.size > kMaxAssetsSize ||
      memcmp(file.ptr, signature, sizeof(signature)) != 0 ||
      ReadLe32(file.ptr + 80) != kNumberOfAssets)
    return false;
  const size_t keys_size = ReadLe32(file.ptr + 84);
  if (keys_size > file.size - kAssetTableEnd) return false;
  size_t offset = kAssetTableEnd + keys_size;
  MemBlk parsed[kNumberOfAssets];
  for (size_t i = 0; i < kNumberOfAssets; i++) {
    const size_t length = ReadLe32(file.ptr + kAssetHeaderSize + i * 4);
    offset = (offset + 3) & ~(size_t)3;
    if (offset > file.size || !length || length > file.size - offset) return false;
    parsed[i] = (MemBlk){file.ptr + offset, length};
    offset += length;
  }

  // Core fixed-size data used directly by startup, map capture or palette patches.
  static const struct { int index; size_t minimum; } fixed[] = {
    {4, 320 * 2}, {5, 320 * 2}, {7, 320 * 2},                         // dungeon offset tables
    {57, 0x7000}, {70, 3752 * 8}, {79, 1800 * 2}, {81, 75 * 2},      // Link, map tiles and palettes
    {107, 64}, {163, 512}, {164, 3824},                               // area sizes and tile attributes
  };
  for (size_t i = 0; i < countof(fixed); i++)
    if (parsed[fixed[i].index].size < fixed[i].minimum) return false;

  static const struct { int index; size_t minimum; } packed[] = {
    {64, 108}, {65, 1}, {94, 1}, {95, 1}, {96, 1}, {97, 14}, {98, 14}, {105, 160}, {106, 160},
  };
  for (size_t i = 0; i < countof(packed); i++) {
    size_t count;
    if (!PackedArrayCount(parsed[packed[i].index], &count) || count < packed[i].minimum)
      return false;
  }
  size_t names, dialogues, fonts;
  PackedArrayCount(parsed[94], &dialogues);
  PackedArrayCount(parsed[95], &fonts);
  PackedArrayCount(parsed[96], &names);
  for (size_t i = 0; i < names; i++) {
    MemBlk mapping = FindIndexInMemblk(parsed[96], i);
    MemBlk format = FindIndexInMemblk(mapping, 1);
    if (FindIndexInMemblk(mapping, 0).size == 0 || format.size != 3 ||
        format.ptr[0] >= dialogues || format.ptr[1] >= fonts || format.ptr[2] > 3 ||
        !ValidateDialogueAssets(FindIndexInMemblk(parsed[94], format.ptr[0]),
                                FindIndexInMemblk(parsed[95], format.ptr[1])))
      return false;
  }
  if (!ValidateDialogueAssets(FindIndexInMemblk(parsed[94], 0), FindIndexInMemblk(parsed[95], 0)))
    return false;
  if (records) memcpy(records, parsed, sizeof(parsed));
  return true;
}

static AssetStatus CheckAssets(uint8 *data, size_t length, bool publish) {
  MemBlk records[kNumberOfAssets];
  if (!ParseAssetTable((MemBlk){data, length}, publish ? records : NULL)) {
    free(data);
    return kAssetsInvalid;
  }
  if (publish) {
    uint8 *old = g_asset_storage;
    for (size_t i = 0; i < kNumberOfAssets; i++) {
      g_asset_ptrs[i] = records[i].ptr;
      g_asset_sizes[i] = (uint32)records[i].size;
    }
    g_asset_storage = data;
    free(old);
  } else {
    free(data);
  }
  return kAssetsReady;
}

static AssetStatus ReadAssets(const char *path, bool publish) {
  size_t length = 0;
  uint8 *data = ReadWholeFileBounded(path, kMaxAssetsSize, &length);
  if (!data) return errno == ENOENT ? kAssetsMissing : kAssetsInvalid;
  return CheckAssets(data, length, publish);
}

AssetStatus ZeldaReadAssets(bool publish) {
#ifdef __ANDROID__
  // Android sessions run in files/adventures/<id>/ and share a single validated data file.
  return ReadAssets("../../engine/zelda3_assets.dat", publish);
#else
  return ReadAssets("zelda3_assets.dat", publish);
#endif
}

AssetStatus ZeldaValidateAssetFile(const char *path) {
  return ReadAssets(path, false);
}

AssetStatus ZeldaReadLegacyAssetPatch(void) {
  size_t patch_size = 0, rom_size = 0, length = 0;
  uint8 *patch = ReadWholeFileBounded("zelda3_assets.bps", kMaxAssetsSize, &patch_size);
  if (!patch) return errno == ENOENT ? kAssetsMissing : kAssetsInvalid;
  uint8 *rom = ReadWholeFileBounded("zelda3.sfc", 4 * 1024 * 1024 + 512, &rom_size);
  uint8 *data = rom ? ApplyBps(rom, rom_size, patch, patch_size, kMaxAssetsSize, &length) : NULL;
  free(rom);
  free(patch);
  return data ? CheckAssets(data, length, true) : kAssetsInvalid;
}

MemBlk FindInAssetArray(int asset, int idx) {
  return FindIndexInMemblk((MemBlk){g_asset_ptrs[asset], g_asset_sizes[asset]}, idx);
}
