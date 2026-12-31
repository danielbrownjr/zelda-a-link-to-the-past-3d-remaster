#pragma once

#include <stdbool.h>

void PocketGraphics_Identify(const char *version, const char *vendor, const char *renderer);
void PocketGraphics_Limits(bool floating, bool indexed, int attachments, int buffers, int texture);
void PocketGraphics_Result(const char *status, const char *detail);
