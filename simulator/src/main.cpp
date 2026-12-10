#include "fold_input.h"
#include "host.h"
#include "picojson.h"

#include <chrono>
#include <iostream>
#include <map>

#include <stdexcept>
using namespace fold;
namespace fs = std::filesystem;
namespace {
using Json = picojson::value;
using Object = picojson::object;
uint64_t now() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
const std::map<std::string, int> keys = {
    {"enter", PM_ENTER},    {"esc", PM_ESCAPE},
    {"escape", PM_ESCAPE},  {"backspace", PM_BACKSPACE},
    {"delete", PM_DELETE},  {"tab", PM_TAB},
    {"save", PM_SAVE},      {"refresh", PM_REFRESH},
    {"up", PM_UP},          {"down", PM_DOWN},
    {"left", PM_LEFT},      {"right", PM_RIGHT},
    {"home", PM_HOME},      {"end", PM_END},
    {"pageup", PM_PAGE_UP}, {"pagedown", PM_PAGE_DOWN},
    {"space", ' '}};
std::string field(const Object &o, const char *name) {
  auto it = o.find(name);
  if (it == o.end() || !it->second.is<std::string>())
    throw std::runtime_error(std::string("Expected string: ") + name);
  return it->second.get<std::string>();
}
Object state(const System &os) {
  return {{"page", Json(std::string(os.pageName()))},
          {"prompt", Json(os.dialog())},
          {"message", Json(os.status())},
          {"width", Json(double(Width))},
          {"height", Json(double(Height))}};
}
void protocol(System &os, const fs::path &out) {
  uint64_t clock = now();
  SerialInput serial([&](int key) { os.key(key); });
  for (std::string line; std::getline(std::cin, line);) {
    Object reply;
    bool quit = false;
    try {
      Json request;
      std::string error = picojson::parse(request, line);
      if (!error.empty() || !request.is<Object>())
        throw std::runtime_error("Expected a JSON command");
      auto &o = request.get<Object>();
      if (o.count("id"))
        reply["id"] = o.at("id");
      auto op = field(o, "op");
      if (op == "key") {
        auto key = field(o, "key");
        if (key.size() == 1 && key[0] >= 32 && key[0] <= 126)
          os.key(key[0]);
        else if (keys.count(key))
          os.key(keys.at(key));
        else
          throw std::runtime_error("Unknown key: " + key);
      } else if (op == "text" || op == "serial") {
        auto text = field(o, "text");
        for (unsigned char c : text) {
          if (op == "serial")
            serial.byte(c, clock);
          else if (c >= 32 && c <= 126)
            os.key(c);
          else if (c == '\n')
            os.key(PM_ENTER);
          else
            throw std::runtime_error("Fold text input accepts ASCII");
        }
      } else if (op == "advance") {
        if (!o.count("ms") || !o.at("ms").is<double>() ||
            o.at("ms").get<double>() < 0 || o.at("ms").get<double>() > 86400000)
          throw std::runtime_error("Invalid ms");
        clock += uint64_t(o.at("ms").get<double>());
        serial.poll(clock);
      } else if (op == "screenshot") {
        fs::path name = field(o, "path");
        if (name.empty() || name.has_parent_path())
          throw std::runtime_error("Expected a screenshot filename");
        os.paint();
        fs::create_directories(out);
        screenshot(os.screen(), out / name);
      } else if (op == "quit")
        quit = true;
      else if (op != "state")
        throw std::runtime_error("Unknown op: " + op);
      os.tick();
      os.paint();
      reply["ok"] = Json(true);
      reply["state"] = Json(state(os));
    } catch (const std::exception &e) {
      reply["ok"] = Json(false);
      reply["error"] = Json(std::string(e.what()));
    }
    std::cout << Json(reply).serialize() << std::endl;
    if (quit)
      return;
  }
}
} // namespace
int main(int argc, char **argv) {
  try {
    fs::path root, out = ".";
    bool headless = false;
    for (int i = 1; i < argc; ++i) {
      std::string arg = argv[i];
      if (arg == "--sd-root" && i + 1 < argc)
        root = argv[++i];
      else if (arg == "--output" && i + 1 < argc)
        out = argv[++i];
      else if (arg == "--headless")
        headless = true;
      else
        throw std::runtime_error("Unknown or incomplete option: " + arg);
    }
    if (root.empty())
      throw std::runtime_error("--sd-root is required");
    setenv("TZ", "UTC", 1);
    tzset();
    fs::create_directories(root / "flash");
    fs::create_directories(root / "nvs");
    openPreferences((root / "nvs").string());
    Store store((root / "flash").string());
    DesktopModule module;
    System os(store, module);
    if (headless)
      protocol(os, out);
    else
      window(os, out);
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
