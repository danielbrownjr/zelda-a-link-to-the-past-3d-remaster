#include "graphics_report.h"
#include <stdio.h>
#include <unistd.h>

static char driver[256] = "GLES context unavailable";
static char limits[144] = "Capabilities not checked";

void PocketGraphics_Identify(const char *version, const char *vendor, const char *renderer) {
  snprintf(driver, sizeof(driver), "%.80s\n%.64s / %.96s",
           version ? version : "Unknown profile", vendor ? vendor : "Unknown vendor",
           renderer ? renderer : "Unknown renderer");
  snprintf(limits, sizeof(limits), "Capabilities not checked");
}

void PocketGraphics_Limits(bool floating, bool indexed, int attachments, int buffers, int texture) {
  snprintf(limits, sizeof(limits), "Float %s · Indexed %s · Targets %d/%d · Texture %d",
           floating ? "yes" : "no", indexed ? "yes" : "no", attachments, buffers, texture);
}

void PocketGraphics_Result(const char *status, const char *detail) {
  // The UI can read concurrently with a redraw. Publish one complete snapshot.
  const char *stage = "logs/graphics-check.tmp";
  FILE *f = fopen(stage, "w");
  if (!f) return;
  bool ok = fprintf(f, "%s · %.192s\n%s\n%s\n", status, detail, driver, limits) > 0;
  if (fclose(f) != 0 || !ok || rename(stage, "logs/graphics-check.txt") != 0)
    unlink(stage);
}
