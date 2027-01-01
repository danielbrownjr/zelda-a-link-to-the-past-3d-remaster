#include <SDL.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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

static int OpenDirectory(int parent, const char *name) {
  return openat(parent, name, O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC);
}

// Reject links (including hard links) before letting relative save, preview,
// replay or settings paths operate on a mutable laboratory tree.
static bool PrivateTree(int parent, int depth) {
  if (!depth) return false;
  int fd = dup(parent);
  if (fd < 0) return false;
  DIR *dir = fdopendir(fd);
  if (!dir) {
    close(fd);
    return false;
  }
  bool ok = true;
  while (ok) {
    errno = 0;
    struct dirent *entry = readdir(dir);
    if (!entry) {
      ok = errno == 0;
      break;
    }
    const char *name = entry->d_name;
    if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
    struct stat st;
    if (fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
      ok = false;
    } else if (S_ISDIR(st.st_mode)) {
      int child = OpenDirectory(parent, name);
      ok = child >= 0 && PrivateTree(child, depth - 1);
      if (child >= 0) close(child);
    } else {
      ok = S_ISREG(st.st_mode) && st.st_nlink == 1;
    }
  }
  closedir(dir);
  return ok;
}

static bool VerifiedLab(int profile, const char *id, const char *digest) {
  if (!PrivateTree(profile, 5)) return false;
  int saves = OpenDirectory(profile, "saves");
  if (saves < 0) return false;
  struct stat st;
  bool ready = fstatat(saves, "sram.dat", &st, AT_SYMLINK_NOFOLLOW) == 0 &&
               S_ISREG(st.st_mode) && st.st_size == 8192;
  close(saves);
  if (!ready) return false;

  // The receipt binds the original import to this directory. The live SRAM
  // changes on save and cannot be required to keep its original hash.
  char expected[192], actual[192];
  int size = snprintf(expected, sizeof(expected),
                      "{\"schemaVersion\":1,\"kind\":\"qa-01\",\"id\":\"%s\",\"sha256\":\"%s\"}\n", id, digest);
  int fd = openat(profile, "adventure.json", O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) return false;
  bool match = size > 0 && size < (int)sizeof(actual) &&
               read(fd, actual, sizeof(actual)) == size && !memcmp(actual, expected, size);
  close(fd);
  return match;
}

static bool EnterAdventure(const char *action) {
  const char *id, *digest = NULL;
  if (!action) {
    id = "vanilla";
  } else if (!strcmp(action, "--qa-field")) {
    id = "qa-field";
    digest = "8c0b24de7b0aca33f798eb179d54c530f46f274a06f0ac4682af916c8417f24d";
  } else if (!strcmp(action, "--qa-routes")) {
    id = "qa-routes";
    digest = "7171c065ea2991ad5b857b3ce831ba2444c3234066a6ea7db97b085903307b46";
  } else {
    return false;
  }
  int root = OpenDirectory(AT_FDCWD, "../adventures");
  if (root < 0) return false;
  int profile = OpenDirectory(root, id);
  close(root);
  if (profile < 0) return false;
  bool ok = (!digest || VerifiedLab(profile, id, digest)) && fchdir(profile) == 0;
  close(profile);
  return ok;
}

int SDL_main(int argc, char **argv) {
  // SDL joins the game thread before the private :engine process exits.
  // Never switch process-wide cwd or reuse engine globals on a second entry.
  static SDL_atomic_t entered;
  if (!SDL_AtomicCAS(&entered, 0, 1)) return 1;
  const char *files = SDL_AndroidGetInternalStoragePath();
  if (!files || chdir(files) != 0 || (mkdir("engine", 0700) != 0 && errno != EEXIST)) return 1;
  int engine = OpenDirectory(AT_FDCWD, "engine");
  if (engine < 0) return 1;
  bool opened = fchdir(engine) == 0;
  close(engine);
  if (!opened) return 1;
  if (mkdir("logs", 0700) == 0 || errno == EEXIST)
    session_log = fopen("logs/last-session.txt", "w");
  PocketHyrule_Log("Native session started");
  int result = 1;
  if (argc == 2 && argv[1] && !strcmp(argv[1], "--graphics-check")) {
    result = PocketHyrule_CheckGraphics();
  } else {
    int first = argc >= 2 && argv[1] && !strcmp(argv[1], "--mute") ? 2 : 1;
    const char *action = argc == first + 1 ? argv[first] : NULL;
    if ((argc == first || action) && EnterAdventure(action)) {
      // Only the existing optional audio switch reaches shared gameplay.
      result = PocketHyrule_RunGame(first, argv);
    } else {
      PocketHyrule_Log("Selected adventure unavailable. Check the profile and app storage.");
    }
  }
  PocketHyrule_Log(result == 0 ? "Native session stopped" : "Native session stopped after an error");
  if (session_log) fclose(session_log);
  session_log = NULL;
  return result;
}
