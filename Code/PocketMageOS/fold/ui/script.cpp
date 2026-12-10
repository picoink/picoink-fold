#include "script.h"

#include <algorithm>
#include <cmath>

#include "fold_utf8.h"
#include "locale_zh.h"
#include "wrench.h"
namespace fold {
namespace {
void print(WRContext*, const WRValue* args, int count, WRValue&, void* user) {
  auto& out = *static_cast<std::string*>(user);
  for (int i = 0; i < count; ++i) {
    char buffer[512] = {};
    out += args[i].asString(buffer, sizeof buffer);
    if (out.size() > 8192)
      out.erase(0, utf8::prev(out, out.size() - 8192 + 1));
  }
  out += '\n';
}
void touch(WRContext*, const WRValue*, int, WRValue& out, void*) {
  wr_makeInt(&out, 0);
}
void key(WRContext*, const WRValue*, int, WRValue& out, void* user) {
  auto& last = *static_cast<int*>(user);
  wr_makeInt(&out, last);
  last = 0;
}
void read(WRContext* ctx, const WRValue* args, int n, WRValue& out, void* user) {
  if (n != 1)
    return;
  char path[200];
  std::string content;
  if (static_cast<Store*>(user)->read(args[0].asString(path, sizeof path), content))
    wr_makeString(ctx, &out, content.data(), content.size());
}
void write(WRContext*, const WRValue* args, int n, WRValue& out, void* user) {
  if (n != 2)
    return;
  char path[200], value[1024];
  wr_makeInt(&out, static_cast<Store*>(user)->write(args[0].asString(path, sizeof path),
                                                    args[1].asString(value, sizeof value)));
}
}
Script::~Script() {
  stop();
}
void Script::stop() {
  finish();
  drawing_.reset();
  visible_.reset();
}
void Script::finish() {
  if (state_)
    wr_destroyState(state_);
  state_ = nullptr;
  context_ = nullptr;
  lastKey = 0;
}
void Script::run(Store& store, const std::string& source, std::string& output, bool chinese) {
  stop();
  unsigned char* bytes = nullptr;
  int length = 0;
  WRstr error;
  if (wr_compile(source.data(), source.size(), &bytes, &length, &error) != WR_ERR_None) {
    output += localized("Script compilation failed", chinese) + "\n";
    output += error.c_str();
    output += '\n';
    return;
  }
  state_ = wr_newState();
  if (!state_) {
    wr_free(bytes);
    output += localized("Not enough memory", chinese) + "\n";
    return;
  }
  wr_loadMathLib(state_);
  wr_loadStringLib(state_);
  wr_setInstructionsPerSlice(state_, 1500);
  wr_registerFunction(state_, "print", print, &output);
  wr_registerFunction(state_, "oledWord", print, &output);
  wr_registerFunction(state_, "sysMessage", print, &output);
  wr_registerFunction(state_, "getTouch", touch);
  wr_registerFunction(state_, "getKey", key, &lastKey);
  wr_registerFunction(state_, "readFile", read, &store);
  wr_registerFunction(state_, "writeFile", write, &store);
  wr_registerFunction(
      state_, "inkBackground",
      [](WRContext*, const WRValue* a, int n, WRValue&, void* u) {
        if (n != 1)
          return;
        auto& canvas = static_cast<Script*>(u)->drawing();
        if (a[0].asInt())
          canvas.rect(0, 0, Width, Height);
        else
          canvas.clear();
      },
      this);
  wr_registerFunction(
      state_, "inkText",
      [](WRContext*, const WRValue* a, int n, WRValue&, void* u) {
        if (n != 5)
          return;
        char text[1024];
        static_cast<Script*>(u)->drawing().text(
            std::clamp(a[0].asInt(), -Width, Width), std::clamp(a[1].asInt(), -Height, Height),
            a[4].asString(text, sizeof text), std::clamp(a[2].asInt(), 1, 3), a[3].asInt() != 0);
      },
      this);
  wr_registerFunction(
      state_, "inkRect",
      [](WRContext*, const WRValue* a, int n, WRValue&, void* u) {
        if (n != 6)
          return;
        auto& canvas = static_cast<Script*>(u)->drawing();
        int x = std::clamp(a[0].asInt(), -Width, Width),
            y = std::clamp(a[1].asInt(), -Height, Height);
        int w = std::clamp(a[2].asInt(), 0, 2 * Width), h = std::clamp(a[3].asInt(), 0, 2 * Height);
        if (!w || !h)
          return;
        if (!a[5].asInt())
          canvas.rect(x, y, w, h);
        else if (!a[4].asInt()) {
          canvas.rect(x, y, w, 1);
          canvas.rect(x, y + h - 1, w, 1);
          canvas.rect(x, y, 1, h);
          canvas.rect(x + w - 1, y, 1, h);
        }
      },
      this);
  wr_registerFunction(
      state_, "inkCircle",
      [](WRContext*, const WRValue* a, int n, WRValue&, void* u) {
        if (n != 5)
          return;
        auto& canvas = static_cast<Script*>(u)->drawing();
        int x = std::clamp(a[0].asInt(), -Width, Width),
            y = std::clamp(a[1].asInt(), -Height, Height);
        int r = std::clamp(a[2].asInt(), 0, Width);
        for (int dy = -r; dy <= r; ++dy) {
          int dx = static_cast<int>(std::sqrt(double(r * r - dy * dy)));
          if (!a[4].asInt())
            canvas.rect(x - dx, y + dy, 2 * dx + 1, 1);
          else if (!a[3].asInt()) {
            canvas.rect(x - dx, y + dy, 1, 1);
            canvas.rect(x + dx, y + dy, 1, 1);
          }
        }
      },
      this);
  wr_registerFunction(
      state_, "updateInk",
      [](WRContext*, const WRValue*, int, WRValue&, void* u) {
        auto& script = *static_cast<Script*>(u);
        script.visible_ = script.drawing();
        ++script.revision;
      },
      this);
  context_ = wr_run(state_, bytes, length, true);
  if (!context_ || !wr_getYieldInfo(context_))
    finish();
}
void Script::tick() {
  if (!context_)
    return;
  wr_continue(context_);
  if (!wr_getYieldInfo(context_))
    finish();
}
}
