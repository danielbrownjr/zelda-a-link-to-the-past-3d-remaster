#ifndef ZELDA3_UTIL_H_
#define ZELDA3_UTIL_H_

#include "types.h"
#include <stdio.h>

typedef struct SDL_Window SDL_Window;

struct RendererFuncs {
  bool (*Initialize)(SDL_Window *window);
  void (*Destroy)();
  void (*BeginDraw)(int width, int height, uint8 **pixels, int *pitch);
  void (*EndDraw)();
};


// Recreate the renderer-owned context on its existing SDL window.
bool OpenGLRenderer_RecreateContext(void);

typedef struct ByteArray {
  uint8 *data;
  size_t size, capacity;
} ByteArray;

void ByteArray_Resize(ByteArray *arr, size_t new_size);
void ByteArray_Destroy(ByteArray *arr);
void ByteArray_AppendData(ByteArray *arr, const uint8 *data, size_t data_size);
void ByteArray_AppendByte(ByteArray *arr, uint8 v);

uint8 *ReadWholeFile(const char *name, size_t *length);
uint8 *ReadWholeFileBounded(const char *name, size_t max_size, size_t *length);
uint8 *ReadRegularFileBounded(const char *name, size_t max_size, size_t *length);
FILE *OpenRegularFileForRead(const char *name);
bool ArchiveFile(const char *prefix, const char *filename, FILE *source);
bool AtomicWriteFile(const char *name, bool (*write_file)(FILE *, void *), void *context);
bool WriteFileContents(FILE *to, void *source_file);

static inline uint16 ReadLe16(const uint8 *ptr) {
  return (uint16)(ptr[0] | ptr[1] << 8);
}

static inline void WriteLe16(uint8 *ptr, uint16 value) {
  ptr[0] = (uint8)value;
  ptr[1] = (uint8)(value >> 8);
}

static inline uint32 ReadLe32(const uint8 *ptr) {
  return ReadLe16(ptr) | (uint32)ReadLe16(ptr + 2) << 16;
}

bool PackedArrayCount(MemBlk data, size_t *count);
char *NextDelim(char **s, int sep);
char *NextLineStripComments(char **s);
char *NextPossiblyQuotedString(char **s);
char *SplitKeyValue(char *p);
bool StringEqualsNoCase(const char *a, const char *b);
const char *StringStartsWithNoCase(const char *a, const char *b);
bool ParseBool(const char *value, bool *result);
const char *SkipPrefix(const char *big, const char *little);
void StrSet(char **rv, const char *s);
char *StrFmt(const char *fmt, ...);
char *ReplaceFilenameWithNewPath(const char *old_path, const char *new_path);
uint8 *ApplyBps(const uint8 *src, size_t src_size_in,
  const uint8 *bps, size_t bps_size, size_t max_output, size_t *length_out);

#endif  // ZELDA3_UTIL_H_