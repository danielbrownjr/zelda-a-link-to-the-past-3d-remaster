#ifndef HD2D_GAMEPLAY_STATE_H_
#define HD2D_GAMEPLAY_STATE_H_

#include "src/util.h"

#ifdef __cplusplus
extern "C" {
#endif

void Seamless_SaveGameplay(ByteArray *out);
bool Seamless_LoadGameplay(MemBlk *in, bool apply);
void Hd2dFar_SaveGameplay(ByteArray *out);
bool Hd2dFar_LoadGameplay(MemBlk *in, bool apply);

#ifdef __cplusplus
}
#endif

static inline const uint8 *Gameplay_Take(MemBlk *in, size_t size) {
  if (size > in->size) return NULL;
  const uint8 *result = in->ptr;
  in->ptr += size;
  in->size -= size;
  return result;
}

static inline void Gameplay_Put16(ByteArray *out, uint16 value) {
  uint8 bytes[2];
  WriteLe16(bytes, value);
  ByteArray_AppendData(out, bytes, sizeof(bytes));
}

#endif
