#include "util.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

char *NextDelim(char **s, int sep) {
  char *r = *s;
  if (r) {
    while (r[0] == ' ' || r[0] == '\t')
      r++;
    char *t = strchr(r, sep);
    *s = t ? (*t++ = 0, t) : NULL;
  }
  return r;
}

static inline int ToLower(int a) {
  return a + (a >= 'A' && a <= 'Z') * 32;
}

bool StringEqualsNoCase(const char *a, const char *b) {
  for (;;) {
    int aa = ToLower(*a++), bb = ToLower(*b++);
    if (aa != bb)
      return false;
    if (aa == 0)
      return true;
  }
}

const char *StringStartsWithNoCase(const char *a, const char *b) {
  for (;; a++, b++) {
    int aa = ToLower(*a), bb = ToLower(*b);
    if (bb == 0)
      return a;
    if (aa != bb)
      return NULL;
  }
}

uint8 *ReadWholeFileBounded(const char *name, size_t max_size, size_t *length) {
  FILE *f = fopen(name, "rb");
  if (!f) return NULL;
  long end;
  if (fseek(f, 0, SEEK_END) != 0 || (end = ftell(f)) < 0 ||
      (uint64)end > max_size || (uint64)end >= SIZE_MAX ||
      fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    errno = EINVAL;
    return NULL;
  }
  size_t size = (size_t)end;
  uint8 *buffer = malloc(size + 1);
  if (!buffer) {
    fclose(f);
    errno = ENOMEM;
    return NULL;
  }
  // Always zero terminate so this function can also read text.
  buffer[size] = 0;
  bool ok = fread(buffer, 1, size, f) == size;
  if (fclose(f) != 0) ok = false;
  if (!ok) {
    free(buffer);
    errno = EIO;
    return NULL;
  }
  if (length) *length = size;
  return buffer;
}

uint8 *ReadWholeFile(const char *name, size_t *length) {
  return ReadWholeFileBounded(name, SIZE_MAX - 1, length);
}

char *NextLineStripComments(char **s) {
  char *p = *s;
  if (p == NULL)
    return NULL;
  // find end of line
  char *eol = strchr(p, '\n');
  *s = eol ? eol + 1 : NULL;
  eol = eol ? eol : p + strlen(p);
  // strip comments
  char *comment = memchr(p, '#', eol - p);
  eol = comment ? comment : eol;
  // strip trailing whitespace
  while (eol > p && (eol[-1] == '\r' || eol[-1] == ' ' || eol[-1] == '\t'))
    eol--;
  *eol = 0;
  // strip leading whitespace
  while (p[0] == ' ' || p[0] == '\t')
    p++;
  return p;
}

// Return the next possibly quoted string, space separated, or the empty string
char *NextPossiblyQuotedString(char **s) {
  char *r = *s, *t;
  while (*r == ' ' || *r == '\t')
    r++;
  if (*r == '"') {
    for (t = ++r; *t && *t != '"'; t++);
  } else {
    for (t = r; *t && *t != ' ' && *t != '\t'; t++);
  }
  if (*t) *t++ = 0;
  while (*t == ' ' || *t == '\t')
    t++;
  *s = t;
  return r;
}

char *ReplaceFilenameWithNewPath(const char *old_path, const char *new_path) {
  size_t olen = strlen(old_path);
  size_t nlen = strlen(new_path) + 1;
  while (olen && old_path[olen - 1] != '/' && old_path[olen - 1] != '\\')
    olen--;
  char *result = malloc(olen + nlen);
  if (!result) return NULL;
  memcpy(result, old_path, olen);
  memcpy(result + olen, new_path, nlen);
  return result;
}

char *SplitKeyValue(char *p) {
  char *equals = strchr(p, '=');
  if (equals == NULL)
    return NULL;
  char *kr = equals;
  while (kr > p && (kr[-1] == ' ' || kr[-1] == '\t'))
    kr--;
  *kr = 0;
  char *v = equals + 1;
  while (v[0] == ' ' || v[0] == '\t')
    v++;
  return v;
}

const char *SkipPrefix(const char *big, const char *little) {
  for (; *little; big++, little++) {
    if (*little != *big)
      return NULL;
  }
  return big;
}

void StrSet(char **rv, const char *s) {
  char *news = strdup(s);
  char *old = *rv;
  *rv = news;
  free(old);
}

char *StrFmt(const char *fmt, ...) {
  char buf[4096];
  va_list va;
  va_start(va, fmt);
  int n = vsnprintf(buf, sizeof(buf), fmt, va);
  if (n < 0 || n >= sizeof(buf)) Die("vsnprintf failed");
  va_end(va);
  return strdup(buf);
}

void ByteArray_Resize(ByteArray *arr, size_t new_size) {
  arr->size = new_size;
  if (new_size > arr->capacity) {
    size_t minsize = arr->capacity + (arr->capacity >> 1) + 8;
    arr->capacity = new_size < minsize ? minsize : new_size;
    void *data = realloc(arr->data, arr->capacity);
    if (!data) Die("memory allocation failed");
    arr->data = data;
  }
}

void ByteArray_Destroy(ByteArray *arr) {
  void *data = arr->data;
  arr->data = NULL;
  free(data);
}

void ByteArray_AppendData(ByteArray *arr, const uint8 *data, size_t data_size) {
  ByteArray_Resize(arr, arr->size + data_size);
  memcpy(arr->data + arr->size - data_size, data, data_size);
}

void ByteArray_AppendByte(ByteArray *arr, uint8 v) {
  ByteArray_Resize(arr, arr->size + 1);
  arr->data[arr->size - 1] = v;
}

// The last word holds the count minus one and selects the offset width.
static bool ReadPackedLayout(MemBlk data, size_t *last, size_t *width, size_t *table, size_t *end) {
  if (!data.ptr || data.size < 2) return false;
  *end = data.size - 2;
  *last = ReadLe16(data.ptr + *end);
  *width = *last < 8192 ? 2 : 4;
  if (*width == 4) *last -= 8192;
  *table = *last * *width;
  return *table <= *end;
}

static size_t PackedOffset(const uint8 *entry, size_t width) {
  return width == 2 ? ReadLe16(entry) : ReadLe32(entry);
}

bool PackedArrayCount(MemBlk data, size_t *count) {
  size_t last, width, table, end;
  if (!ReadPackedLayout(data, &last, &width, &table, &end)) return false;
  size_t previous = 0;
  for (size_t i = 0; i < last; i++) {
    size_t offset = PackedOffset(data.ptr + i * width, width);
    if (offset < previous || offset > end - table) return false;
    previous = offset;
  }
  *count = last + 1;
  return true;
}

MemBlk FindIndexInMemblk(MemBlk data, size_t i) {
  size_t last, width, table, end;
  if (!ReadPackedLayout(data, &last, &width, &table, &end) || i > last)
    return (MemBlk){0};
  size_t left = i == 0 ? 0 : PackedOffset(data.ptr + (i - 1) * width, width);
  size_t right = i == last ? end - table : PackedOffset(data.ptr + i * width, width);
  if (left > right || right > end - table) return (MemBlk){0};
  return (MemBlk){data.ptr + table + left, right - left};
}

static bool BpsDecodeInt(const uint8 **cur, const uint8 *end, uint32 *value) {
  uint64 decoded = 0, scale = 1;
  while (*cur < end && scale <= UINT32_MAX) {
    uint8 byte = *(*cur)++;
    decoded += (byte & 0x7f) * scale;
    if (decoded > UINT32_MAX) return false;
    if (byte & 0x80) {
      *value = (uint32)decoded;
      return true;
    }
    scale <<= 7;
    decoded += scale;
  }
  return false;
}

#define CRC32_POLYNOMIAL 0xEDB88320

static uint32 crc32(const void *data, size_t length) {
  uint32 crc = 0xFFFFFFFF;
  const uint8 *byteData = (const uint8 *)data;
  for (size_t i = 0; i < length; i++) {
    crc ^= byteData[i];
    for (int j = 0; j < 8; j++)
      crc = (crc >> 1) ^ ((crc & 1) * CRC32_POLYNOMIAL);
  }
  return crc ^ 0xFFFFFFFF;
}

uint8 *ApplyBps(const uint8 *src, size_t src_size, const uint8 *bps,
                size_t bps_size, size_t max_output, size_t *length_out) {
  if (bps_size < 16 || memcmp(bps, "BPS1", 4) != 0) return NULL;
  const uint8 *end = bps + bps_size - 12;
  if (crc32(src, src_size) != ReadLe32(end) || crc32(bps, bps_size - 4) != ReadLe32(end + 8))
    return NULL;

  const uint8 *cur = bps + 4;
  uint32 encoded_src_size, dst_size, metadata_size;
  if (!BpsDecodeInt(&cur, end, &encoded_src_size) || encoded_src_size != src_size ||
      !BpsDecodeInt(&cur, end, &dst_size) || dst_size > max_output ||
      !BpsDecodeInt(&cur, end, &metadata_size) || metadata_size > (size_t)(end - cur))
    return NULL;
  cur += metadata_size;

  uint8 *dst = malloc(dst_size ? dst_size : 1);
  if (!dst) return NULL;
  size_t written = 0;
  int64 source_offset = 0, target_offset = 0;
  while (cur < end) {
    uint32 command;
    if (!BpsDecodeInt(&cur, end, &command)) goto FAIL;
    size_t length = (command >> 2) + 1;
    if (length > dst_size - written) goto FAIL;
    switch (command & 3) {
    case 0:
      if (written > src_size || length > src_size - written) goto FAIL;
      memcpy(dst + written, src + written, length);
      break;
    case 1:
      if (length > (size_t)(end - cur)) goto FAIL;
      memcpy(dst + written, cur, length);
      cur += length;
      break;
    case 2:
      if (!BpsDecodeInt(&cur, end, &command)) goto FAIL;
      source_offset += command & 1 ? -(int64)(command >> 1) : (int64)(command >> 1);
      if (source_offset < 0 || (uint64)source_offset > src_size ||
          length > src_size - (size_t)source_offset) goto FAIL;
      memcpy(dst + written, src + (size_t)source_offset, length);
      source_offset += length;
      break;
    case 3:
      if (!BpsDecodeInt(&cur, end, &command)) goto FAIL;
      target_offset += command & 1 ? -(int64)(command >> 1) : (int64)(command >> 1);
      if (target_offset < 0 || (uint64)target_offset >= written) goto FAIL;
      // TargetCopy is allowed to repeat bytes that this command just wrote.
      for (size_t i = 0; i < length; i++)
        dst[written + i] = dst[(size_t)target_offset + i];
      target_offset += length;
      break;
    }
    written += length;
  }
  if (written != dst_size || crc32(dst, written) != ReadLe32(end + 4)) goto FAIL;
  if (length_out) *length_out = written;
  return dst;

FAIL:
  free(dst);
  return NULL;
}

bool AtomicWriteFile(const char *name, bool (*write_file)(FILE *file, void *context), void *context) {
  char *temporary = malloc(strlen(name) + 48);
  if (!temporary) {
    fprintf(stderr, "Could not stage %s: out of memory.\n", name);
    return false;
  }
#ifdef _WIN32
  static LONG next_file;
  sprintf(temporary, "%s.tmp.%lu.%lu.%ld", name, (unsigned long)GetCurrentProcessId(),
          (unsigned long)GetTickCount(), (long)InterlockedIncrement(&next_file));
  int fd = _open(temporary, _O_CREAT | _O_EXCL | _O_BINARY | _O_WRONLY, _S_IREAD | _S_IWRITE);
#else
  sprintf(temporary, "%s.tmp.XXXXXX", name);
  int fd = mkstemp(temporary);
#endif
  if (fd < 0) {
    fprintf(stderr, "Could not stage %s: %s\n", name, strerror(errno));
    free(temporary);
    return false;
  }

  FILE *file = fdopen(fd, "wb");
  bool ok = file && write_file(file, context) && !ferror(file) && fflush(file) == 0;
#ifdef _WIN32
  if (ok) ok = _commit(fd) == 0;
#else
  if (ok) ok = fsync(fd) == 0;
#endif
  if (file) {
    if (fclose(file) != 0) ok = false;
  } else {
#ifdef _WIN32
    _close(fd);
#else
    close(fd);
#endif
  }
#ifdef _WIN32
  if (ok) ok = MoveFileExA(temporary, name, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  if (ok) ok = rename(temporary, name) == 0;
#endif
  if (!ok) {
    fprintf(stderr, "Could not complete write of %s; previous file preserved.\n", name);
    remove(temporary);
  }
  free(temporary);
  return ok;
}

bool WriteFileContents(FILE *to, void *source_file) {
  FILE *from = source_file;
  uint8 buffer[8192];
  size_t length;
  while ((length = fread(buffer, 1, sizeof(buffer), from)) != 0)
    if (fwrite(buffer, 1, length, to) != length) return false;
  return !ferror(from);
}
