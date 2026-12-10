#include "host.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <unistd.h>

namespace fs = std::filesystem;
namespace {
void key(SDL_Keycode code, Uint16 mod = 0) {
  SDL_Event event{};
  event.type = SDL_KEYDOWN;
  event.key.keysym.sym = code;
  event.key.keysym.mod = mod;
  SDL_PushEvent(&event);
}
void type(const char *s) {
  SDL_Event event{};
  event.type = SDL_TEXTINPUT;
  SDL_strlcpy(event.text.text, s, sizeof(event.text.text));
  SDL_PushEvent(&event);
}
Uint32 interact(Uint32 interval, void *) {
  if (!SDL_WasInit(SDL_INIT_VIDEO))
    return interval;
  key(SDLK_RETURN);
  key(SDLK_RETURN);
  key(SDLK_RETURN);
  type("txt");
  key(SDLK_RETURN);
  type("Window input");
  key(SDLK_LEFT);
  key(SDLK_BACKSPACE);
  key(SDLK_s, KMOD_CTRL);
  key(SDLK_RETURN);
  key(SDLK_F12);
  SDL_Event quit{};
  quit.type = SDL_QUIT;
  SDL_PushEvent(&quit);
  return 0;
}
} // namespace
int main() {
  char temp[] = "/tmp/fold-window-XXXXXX";
  if (!mkdtemp(temp))
    return 1;
  fs::path profile(temp);
  fs::create_directory(profile / "nvs");
  fold::openPreferences((profile / "nvs").string());
  fold::Store volume(profile.string());
  fold::DesktopModule module;
  fold::System os(volume, module);
  if (SDL_InitSubSystem(SDL_INIT_TIMER) != 0 ||
      !SDL_AddTimer(200, interact, nullptr))
    return 1;
  fold::window(os, profile);
  std::string saved;
  bool ok = volume.read("/note.txt", saved) && saved == "Window inpt" &&
            fs::file_size(profile / "fold.png") > 24;
  fs::remove_all(profile);
  return ok ? 0 : 1;
}
