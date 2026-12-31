#include <SDL.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "lifecycle.h"

int PocketHyrule_RunGame(int argc, char **argv);
int PocketHyrule_CheckGraphics(void);

static FILE *session_log;

void PocketHyrule_Log(const char *message) {
  SDL_Log("%s", message);
  if (session_log && ftell(session_log) < 8192) {
    fprintf(session_log, "%s\n", message);
    fflush(session_log);
  }
}

void PocketHyrule_LogSdlError(const char *message) {
  char line[512];
  snprintf(line, sizeof(line), "%s %s", message, SDL_GetError());
  PocketHyrule_Log(line);
}

static bool OpenPrivateDirectory(const char *path) {
  if (mkdir(path, 0700) != 0 && errno != EEXIST) return false;
  return chdir(path) == 0;
}

int SDL_main(int argc, char **argv) {
  const char *files = SDL_AndroidGetInternalStoragePath();
  if (!files || chdir(files) != 0 || !OpenPrivateDirectory("engine")) {
    PocketHyrule_Log("Unable to open application storage.");
    return 1;
  }
  if (mkdir("logs", 0700) == 0 || errno == EEXIST)
    session_log = fopen("logs/last-session.txt", "w");
  PocketHyrule_Log("Native session started");
  const bool check = argc >= 2 && strcmp(argv[1], "--graphics-check") == 0;
  int result = 1;
  if (check) {
    result = PocketHyrule_CheckGraphics();
  } else if (chdir("../adventures/vanilla") != 0) {
    PocketHyrule_Log("Vanilla adventure unavailable. Check app storage and reopen the launcher.");
  } else {
    // The engine keeps its established relative saves/ and configuration layout.
    result = PocketHyrule_RunGame(argc, argv);
  }
  PocketHyrule_Log(result == 0 ? "Native session stopped" : "Native session stopped after an error");
  if (session_log) fclose(session_log);
  session_log = NULL;
  return result;
}
