#include "host.h"
#include <SDL.h>
#include <algorithm>
#include <png.h>
#include <stdexcept>

namespace fold {
namespace fs = std::filesystem;
void screenshot(const Canvas &frame, const fs::path &path) {
  std::vector<uint8_t> pixels(Width * Height);
  for (int i = 0; i < Width * Height; ++i)
    pixels[i] = frame.data()[i / 8] & (128 >> (i % 8)) ? 0 : 255;
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  image.width = Width;
  image.height = Height;
  image.format = PNG_FORMAT_GRAY;
  if (!png_image_write_to_file(&image, path.c_str(), 0, pixels.data(), 0,
                               nullptr))
    throw std::runtime_error(image.message);
}
static int desktopKey(SDL_Keysym key) {
  switch (key.sym) {
  case SDLK_RETURN:
  case SDLK_KP_ENTER:
    return PM_ENTER;
  case SDLK_ESCAPE:
    return PM_ESCAPE;
  case SDLK_BACKSPACE:
    return PM_BACKSPACE;
  case SDLK_DELETE:
    return PM_DELETE;
  case SDLK_UP:
    return PM_UP;
  case SDLK_DOWN:
    return PM_DOWN;
  case SDLK_LEFT:
    return PM_LEFT;
  case SDLK_RIGHT:
    return PM_RIGHT;
  case SDLK_HOME:
    return PM_HOME;
  case SDLK_END:
    return PM_END;
  case SDLK_PAGEUP:
    return PM_PAGE_UP;
  case SDLK_PAGEDOWN:
    return PM_PAGE_DOWN;
  case SDLK_TAB:
    return PM_TAB;
  case SDLK_l:
    return (key.mod & KMOD_CTRL) ? PM_SIZE : 0;
  case SDLK_f:
    return (key.mod & KMOD_CTRL) ? PM_FIND : 0;
  case SDLK_o:
    return (key.mod & KMOD_CTRL) ? PM_OUTLINE : 0;
  case SDLK_t:
    return (key.mod & KMOD_CTRL) ? PM_CHECK : 0;
  case SDLK_y:
    return (key.mod & KMOD_CTRL) ? PM_REDO : 0;
  case SDLK_z:
    return (key.mod & KMOD_CTRL) ? PM_UNDO : 0;
  case SDLK_g:
    return (key.mod & KMOD_CTRL) ? PM_IME_TOGGLE : 0;
  case SDLK_s:
    return (key.mod & (KMOD_CTRL | KMOD_GUI)) ? PM_SAVE : 0;
  case SDLK_r:
    return (key.mod & (KMOD_CTRL | KMOD_GUI)) ? PM_REFRESH : 0;
  default:
    return 0;
  }
}
void window(System &os, const fs::path &out) {
  if (SDL_Init(SDL_INIT_VIDEO) < 0)
    throw std::runtime_error(SDL_GetError());
  auto *w = SDL_CreateWindow("PocketMage Fold", SDL_WINDOWPOS_CENTERED,
                             SDL_WINDOWPOS_CENTERED, Width / 2, Height / 2,
                             SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE);
  auto *renderer = w ? SDL_CreateRenderer(w, -1, 0) : nullptr;
  auto *texture =
      renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                   SDL_TEXTUREACCESS_STREAMING, Width, Height)
               : nullptr;
  if (!texture)
    throw std::runtime_error(SDL_GetError());
  SDL_RenderSetLogicalSize(renderer, Width, Height);
  SDL_StartTextInput();
  std::vector<uint32_t> pixels(Width * Height);
  bool running = true, repaint = true, nativeComposition = false;
  while (running) {
    SDL_Event e;
    if (SDL_WaitEventTimeout(&e, 24))
      do {
        if (e.type == SDL_QUIT)
          running = false;
        else if (e.type == SDL_KEYDOWN) {
          if (e.key.keysym.sym == SDLK_F12) {
            os.paint();
            repaint = true;
            fs::create_directories(out);
            screenshot(os.screen(), out / "fold.png");
          } else if (!nativeComposition)
            os.key(desktopKey(e.key.keysym));
        } else if (e.type == SDL_TEXTEDITING) {
          nativeComposition = e.edit.text[0] != 0;
        } else if (e.type == SDL_TEXTINPUT &&
                   !(SDL_GetModState() & (KMOD_CTRL | KMOD_GUI))) {
          std::string_view text(e.text.text);
          if (nativeComposition ||
              std::any_of(text.begin(), text.end(),
                          [](unsigned char c) { return c >= 128; }))
            os.commitText(text);
          else
            for (char c : text)
              os.key(c);
          nativeComposition = false;
        } else if (e.type == SDL_WINDOWEVENT)
          repaint = true;
      } while (SDL_PollEvent(&e));
    os.tick();
    if (!os.dirty && !repaint)
      continue;
    repaint |= os.refresh;
    os.paint(os.refresh);
    os.refresh = false;
    const auto &rows = os.changedRows();
    for (int y = 0; y < Height;) {
      if (!repaint && !rows[y]) {
        ++y;
        continue;
      }
      int start = y++;
      while (y < Height && (repaint || rows[y]))
        ++y;
      for (int i = start * Width; i < y * Width; ++i)
        pixels[i] = os.screen().data()[i / 8] & (128 >> (i % 8)) ? 0xff101010
                                                                 : 0xfffafafa;
      SDL_Rect band{0, start, Width, y - start};
      if (SDL_UpdateTexture(texture, &band, pixels.data() + start * Width,
                            Width * 4) < 0)
        throw std::runtime_error(SDL_GetError());
    }
    repaint = false;
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, nullptr, nullptr);
    SDL_RenderPresent(renderer);
  }
  SDL_StopTextInput();
  SDL_DestroyTexture(texture);
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(w);
  SDL_Quit();
}
} // namespace fold
