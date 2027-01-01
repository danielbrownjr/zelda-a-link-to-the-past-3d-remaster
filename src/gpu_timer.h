#pragma once

#include <stdbool.h>
#include <stdint.h>

// The renderer thread owns the queries and their context.
bool GpuTimer_Init(bool gles, int major, int minor);
void GpuTimer_Release(bool current);
void GpuTimer_Begin(unsigned epoch, uint64_t time_ms);
void GpuTimer_End(bool submitted);
