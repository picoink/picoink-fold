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
    {"enter", PM_ENTER},   {"esc", PM_ESCAPE}, {"escape", PM_ESCAPE},   {"backspace", PM_BACKSPACE},
    {"delete", PM_DELETE}, {"tab", PM_TAB},    {"save", PM_SAVE},       {"refresh", PM_REFRESH},
    {"up", PM_UP},         {"down", PM_DOWN},  {"left", PM_LEFT},       {"right", PM_RIGHT},
    {"home", PM_HOME},     {"end", PM_END},    {"pageup", PM_PAGE_UP},  {"pagedown", PM_PAGE_DOWN},
    {"find", PM_FIND},     {"size", PM_SIZE},  {"outline", PM_OUTLINE}, {"check", PM_CHECK},
    {"mark", PM_MARK}, {"select-all", PM_SELECT_ALL}, {"cut", PM_CUT}, {"copy", PM_COPY},
    {"paste", PM_PASTE}, {"doc-home", PM_DOC_HOME}, {"doc-end", PM_DOC_END},
    {"shift-left", PM_EXTEND | PM_LEFT}, {"shift-right", PM_EXTEND | PM_RIGHT},
    {"shift-up", PM_EXTEND | PM_UP}, {"shift-down", PM_EXTEND | PM_DOWN},
    {"shift-home", PM_EXTEND | PM_HOME}, {"shift-end", PM_EXTEND | PM_END},
    {"shift-pageup", PM_EXTEND | PM_PAGE_UP}, {"shift-pagedown", PM_EXTEND | PM_PAGE_DOWN},
    {"undo", PM_UNDO},     {"redo", PM_REDO},  {"ime", PM_IME_TOGGLE},  {"space", ' '}};
std::string field(const Object &o, const char *name) {
  auto it = o.find(name);
  if (it == o.end() || !it->second.is<std::string>())
    throw std::runtime_error(std::string("Expected string: ") + name);
  return it->second.get<std::string>();
}
Object state(const System &os) {
  picojson::array candidates;
  picojson::array actions;
  for (const auto &action : os.dialogActions()) actions.emplace_back(action);
  const auto &ime = os.ime();
  for (size_t i = ime.first();
       i < std::min(ime.first() + 5, ime.candidateCount()); ++i)
    candidates.emplace_back(std::string(ime.candidate(i)));
  return {{"locale", Json(std::string(os.chinese() ? "zh-CN" : "en"))},
          {"ime", Json(os.imeEnabled())},
          {"wifi_status", Json(os.wifiStatus())},
          {"wifi_ip", Json(os.wifiIp())},
          {"selected", Json(double(os.selection()))},
          {"text_scale", Json(double(os.textScale()))},
          {"preedit", Json(ime.spelling())},
          {"candidate_offset", Json(double(ime.first()))},
          {"candidates", Json(candidates)},
          {"page", Json(std::string(os.pageName()))},
          {"prompt", Json(os.dialog())},
          {"actions", Json(actions)},
          {"focus", Json(double(os.dialogFocus()))},
          {"message", Json(os.status())},
          {"width", Json(double(Width))},
          {"height", Json(double(Height))}};
}
void protocol(System &os, const fs::path &out) {
  uint64_t clock = now();
  SerialInput serial([&](int key) { os.key(key); },
                     [&](std::string_view text) { os.commitText(text); });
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
        if (op == "text")
          os.commitText(text);
        else
          for (unsigned char c : text)
            serial.byte(c, clock);
      } else if (op == "serial_bytes") {
        const auto &bytes = o.at("bytes").get<picojson::array>();
        for (const auto &item : bytes) {
          if (!item.is<double>() || item.get<double>() < 0 ||
              item.get<double>() > 255 ||
              item.get<double>() != int(item.get<double>()))
            throw std::runtime_error("Invalid serial byte");
          serial.byte(static_cast<unsigned char>(item.get<double>()), clock);
        }
      } else if (op == "advance") {
        if (!o.count("ms") || !o.at("ms").is<double>() ||
            o.at("ms").get<double>() < 0 || o.at("ms").get<double>() > 86400000)
          throw std::runtime_error("Invalid ms");
        clock += uint64_t(o.at("ms").get<double>());
        advanceRadio(uint64_t(o.at("ms").get<double>()));
        serial.poll(clock);
      } else if (op == "wifi_drop") {
        simulateDrop();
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
      os.paint(os.refresh);
      os.refresh = false;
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
