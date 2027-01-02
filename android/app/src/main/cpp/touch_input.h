#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { kTouchMaxPointers = 10, kTouchMaxTargets = 16 };
enum {
  kTouchDown = 0, kTouchUp = 1, kTouchMove = 2, kTouchCancel = 3,
  kTouchPointerDown = 5, kTouchPointerUp = 6,
  kTouchPointerAbort = 7,  // canceled pointer up, distinct from a successful release
};

typedef struct {
  int id;
  float x, y;
} TouchPoint;

// Immutable surface-local snapshot, including the departing pointer on up.
// The transport checks session, generation, ordering and clock before delivery.
typedef struct {
  uint32_t session, generation, sequence, ticks;
  int device, action, changed, count;
  int width, height;
  TouchPoint points[kTouchMaxPointers];
} TouchPacket;

// Coordinates are centers and full extents in layout units, independent of art.
enum { kTouchMovement = -1, kTouchQD = -2 };
typedef struct {
  int control;  // kTouchMovement, kTouchQD or kKeys_Controls offset 4 through 11
  float x, y, width, height;
} TouchTarget;

typedef struct {
  int width, height, count;
  TouchTarget targets[kTouchMaxTargets];
} TouchLayout;
extern const TouchLayout kTouchTestLayout;

typedef struct {
  int id, target;  // negative target blocks slide-in until lift
} TouchContact;

typedef struct {
  int device, width, height, count;
  TouchContact contacts[kTouchMaxPointers];
  uint8_t owners[12], sector, movement;
  uint16_t held, sampled, taps;
} TouchStream;

// Game thread only. A zero-initialized instance is disabled.
typedef struct {
  TouchLayout layout;
  float density;  // layout units per dp, fixed for this generation
  TouchStream stream;
} TouchInput;

// Copies valid geometry. NULL disables. Invalid geometry also fails closed.
bool TouchInput_Configure(TouchInput *input, const TouchLayout *layout);
void TouchInput_Cancel(TouchInput *input);
bool TouchInput_Event(TouchInput *input, const TouchPacket *packet);
uint16_t TouchInput_Peek(const TouchInput *input);
// Consume short action taps once, at the live simulation boundary only.
int TouchInput_Sample(TouchInput *input, int physical);
