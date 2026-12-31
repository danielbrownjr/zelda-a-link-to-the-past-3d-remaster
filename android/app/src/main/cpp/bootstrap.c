#include <SDL.h>
#include <unistd.h>

int PocketHyrule_RunGame(int argc, char **argv);

int SDL_main(int argc, char **argv) {
  const char *files = SDL_AndroidGetInternalStoragePath();
  if (!files || chdir(files) != 0) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to open application storage");
    return 1;
  }
  return PocketHyrule_RunGame(argc, argv);
}
