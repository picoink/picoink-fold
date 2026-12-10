#include "system.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

#include "assets.h"
#include "calendar_recurrence.h"
#include "fold_utf8.h"
#include "locale_zh.h"
#include "pm_fold.h"

namespace fold {
namespace {
constexpr const char* Titles[] = {"Home",    "TXT",      "FileWiz",    "USB Transfer",
                                  "COMM",    "Settings", "Tasks",      "Calendar",
                                  "Journal", "Lexicon",  "Terminal",   "App Loader",
                                  "Welcome", "Locked",   "Application"};
constexpr Page HomeApps[] = {Page::Text,     Page::Files,    Page::USB,      Page::Comm,
                             Page::Settings, Page::Tasks,    Page::Calendar, Page::Journal,
                             Page::Lexicon,  Page::Terminal, Page::Loader};
const unsigned char* const Icons[] = {_homeIcons2, _homeIcons3,    _homeIcons4, _homeIcons5,
                                      _homeIcons6, taskIconTasks0, _homeIcons7, _homeIcons8,
                                      _homeIcons9, _homeIcons11,   _homeIcons10};
constexpr int ListPitch = 54, ListBottom = Height - 110;
std::string child(const std::string& dir, const std::string& name) {
  return (dir == "/" ? "" : dir) + "/" + name;
}
std::string parent(const std::string& p) {
  auto n = p.rfind('/');
  return n == 0 ? "/" : p.substr(0, n);
}
std::string lower(std::string s) {
  for (auto& c : s)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string formatDate(time_t t, const char* format) {
  struct tm tm {};
  gmtime_r(&t, &tm);
  char result[48]{};
  strftime(result, sizeof result, format, &tm);
  return result;
}
std::string compactDate(std::string s) {
  s.erase(std::remove(s.begin(), s.end(), '-'), s.end());
  return s;
}
bool missing(const Store& volume, const std::string& path) {
  auto physical = volume.resolve(path);
  struct stat info;
  return !physical.empty() && stat(physical.c_str(), &info) < 0 && errno == ENOENT;
}
bool validDate(const std::string& date, time_t& out) {
  struct tm tm {};
  int year, month, day;
  if (date.size() != 10 || sscanf(date.c_str(), "%d-%d-%d", &year, &month, &day) != 3 ||
      year < 1970 || year > 2099)
    return false;
  tm.tm_year = year - 1900;
  tm.tm_mon = month - 1;
  tm.tm_mday = day;
  out = mktime(&tm);
  return formatDate(out, "%Y-%m-%d") == date;
}
std::vector<std::string> split(const std::string& s, char delim) {
  std::istringstream stream(s);
  std::vector<std::string> result;
  for (std::string line; std::getline(stream, line, delim);)
    result.push_back(line);
  return result;
}
std::string join(const std::vector<std::string>& rows) {
  std::string s;
  for (const auto& row : rows)
    s += row + "\n";
  return s;
}
void icon(Canvas& canvas, const unsigned char* bits, int x, int y, int scale, bool ink) {
  for (int row = 0; row < 40; ++row)
    for (int col = 0; col < 40; ++col)
      if (bits[row * 5 + col / 8] & (128 >> (col % 8)))
        canvas.rect(x + col * scale, y + row * scale, scale, scale, ink);
}
std::string shorten(std::string line, int width) {
  if (Canvas::measure(line) <= width)
    return line;
  int n = 0;
  size_t end = 0;
  while (end < line.size()) {
    auto next = end;
    uint32_t cp;
    utf8::take(line, next, cp);
    n += Canvas::advance(cp);
    if (n > width - Canvas::measure("..."))
      break;
    end = next;
  }
  return line.substr(0, end) + "...";
}
bool suffix(const std::string& s, const std::string& end) {
  return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}
}

System::System(Store& volume, Module& module)
    : volume_(volume), apps_(volume, module, canvas_), pinyin_(volume) {
  chinese_ = preference("language") != "en";
  imeEnabled_ = preference("inputMode") != "en";
  for (auto dir : {"/apps", "/sys", "/journal"})
    volume_.mkdir(dir);
  clockOffset_ = strtoll(preference("clockOffset").c_str(), nullptr, 10);
  editor_.scale = preference("largeText") == "1" ? 2 : 1;
  if (!preference("pin").empty())
    lock();
  else
    go(preference("onboarded") == "1" ? Page::Home : Page::Setup);
}
const char* System::pageName() const {
  return Titles[int(page_)];
}
void System::ask(std::string label, std::string value, Submit submit, bool secret, bool compose) {
  pinyin_.reset();
  composePrompt_ = compose;
  prompt_ = std::move(label);
  input_ = std::move(value);
  caret_ = input_.size();
  submit_ = std::move(submit);
  secret_ = secret;
  dirty = true;
}
void System::info(const std::string& text) {
  message_ = text;
  dirty = true;
}
void System::go(Page page) {
  retainedEditor_ = false;
  pinyin_.reset();
  script_.stop();
  apps_.stop();
  readingDefinition_ = false;
  definition_.open("");
  page_ = page;
  selected_ = 0;
  items_.clear();
  entries_.clear();
  submit_ = {};
  prompt_.clear();
  input_.clear();
  command_.clear();
  message_.clear();
  dirty = true;
  switch (page) {
    case Page::Setup:
      setupStep_ = 0;
      setup();
      break;
    case Page::Text:
      editor_.open("");
      path_.clear();
      break;
    case Page::Files:
      directory_ = "/";
      files();
      break;
    case Page::Tasks:
      records();
      break;
    case Page::Calendar:
      clockDate_ = formatDate(clockNow(), "%Y-%m-%d");
      records();
      break;
    case Page::Journal:
      journal();
      break;
    case Page::Settings:
      settings();
      break;
    case Page::Loader:
      loaderView_ = LoaderView::Slots;
      loader();
      break;
    case Page::Lexicon:
      ask("Look up a word", "", [this](const auto& s) { query(s); });
      break;
    case Page::Terminal:
      termOutput_.clear();
      break;
    default:
      break;
  }
}
void System::setup() {
  if (!setupStep_)
    items_ = {"Continue"};
  else if (setupStep_ == 1)
    items_ = {"Use displayed date and time", "Set date and time"};
  else
    items_ = {"Open Home"};
  selected_ = 0;
}
void System::lock() {
  go(Page::Lock);
  locked_ = true;
  ask(
      "Enter PIN", "",
      [this](const std::string& pin) {
        const std::string saved = preference("pin");
        if (saved.size() == 96 && sha256(saved.substr(0, 32) + pin) == saved.substr(32)) {
          locked_ = false;
          go(preference("onboarded") == "1" ? Page::Home : Page::Setup);
        } else {
          lock();
          info("Incorrect PIN");
        }
      },
      true);
}
void System::settings() {
  items_ = {std::string("Editor text size     ") + (editor_.scale == 1 ? "Standard" : "Large"),
            "Set date and time",
            preference("pin").empty() ? "Set PIN" : "Change PIN",
            "Lock now",
            "Remove PIN",
            "First-time setup",
            chinese_ ? "语言 / Language     简体中文" : "Language / 语言     English"};
}
void System::dateTime() {
  ask("Date and time (YYYY-MM-DD HH:MM)", formatDate(clockNow(), "%Y-%m-%d %H:%M"),
      [this](const std::string& s) {
        time_t date;
        int h, m;
        if (s.size() != 16 || !validDate(s.substr(0, 10), date) ||
            sscanf(s.c_str() + 11, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59 ||
            formatDate(date + h * 3600 + m * 60, "%Y-%m-%d %H:%M") != s) {
          info("Invalid date or time");
          return;
        }
        auto offset = date + h * 3600 + m * 60 - time(nullptr);
        bool ok = setPreference("clockOffset", std::to_string(offset));
        if (ok)
          clockOffset_ = offset;
        info(ok ? "Clock updated" : "Could not save clock");
        if (ok && page_ == Page::Setup) {
          ++setupStep_;
          setup();
        }
      });
}
void System::openFile(const std::string& path, bool create) {
  std::string text;
  if (!volume_.read(path, text) &&
      (!create || !missing(volume_, path) || !volume_.write(path, ""))) {
    info("Could not open " + path);
    return;
  }
  if (!utf8::valid(text)) {
    info("Invalid UTF-8. File preserved.");
    return;
  }
  go(Page::Text);
  path_ = path;
  editor_.open(std::move(text));
}
System::Encoding System::documentEncoding(const std::string& path) {
  std::string existing;
  if (volume_.read(path, existing) && utf8::valid(existing))
    return existing.compare(0, 3, "\xef\xbb\xbf") == 0 ? Encoding::Bom : Encoding::Plain;
  if (missing(volume_, path))
    return Encoding::New;
  info("Cannot replace unreadable or invalid UTF-8 file");
  return Encoding::Invalid;
}
void System::writeDocument(std::string path, bool exitAfter) {
  auto encoding = documentEncoding(path);
  if (encoding == Encoding::Invalid)
    return;
  auto content = editor_.fileContent();
  if (encoding == Encoding::Bom && content.compare(0, 3, "\xef\xbb\xbf") != 0)
    content.insert(0, "\xef\xbb\xbf");
  if (content.size() > 1024 * 1024 || !volume_.write(path, content)) {
    info("Could not save " + path);
    return;
  }
  editor_.modified = false;
  path_ = path;
  if (exitAfter)
    go(Page::Home);
  info("Saved " + path);
}
void System::saveFile(bool exitAfter) {
  if (!path_.empty()) {
    writeDocument(path_, exitAfter);
    return;
  }
  ask(
      "Save document as", "/note.txt",
      [this, exitAfter](const std::string& p) {
        if (p.empty())
          return;
        auto path = p.front() == '/' ? p : "/" + p;
        auto encoding = documentEncoding(path);
        if (encoding == Encoding::Invalid)
          return;
        if (encoding == Encoding::New) {
          writeDocument(path, exitAfter);
          return;
        }
        ask("Replace existing file? Type YES", "", [this, path, exitAfter](const auto& answer) {
          if (answer == "YES")
            writeDocument(path, exitAfter);
        });
      },
      false, true);
}
void System::files() {
  items_.clear();
  entries_.clear();
  if (!volume_.list(directory_, entries_))
    info("Cannot read folder");
  for (const auto& e : entries_)
    items_.push_back(e.name + (e.directory ? "/" : ""));
  selected_ = std::clamp(selected_, 0, std::max(0, int(items_.size()) - 1));
}
void System::changeFile() {
  if (entries_.empty())
    return;
  auto from = child(directory_, entries_[selected_].name);
  ask(
      "Rename to", entries_[selected_].name,
      [this, from](const std::string& s) {
        if (s.empty() || s.find('/') != s.npos) {
          info("Enter a file name");
          return;
        }
        auto dest = volume_.resolve(child(directory_, s)), src = volume_.resolve(from);
        struct stat st;
        if (dest.empty() || src.empty() || stat(dest.c_str(), &st) == 0 ||
            rename(src.c_str(), dest.c_str()))
          info("Rename failed");
        files();
      },
      false, true);
}
void System::journal() {
  directory_ = "/journal";
  files();
  items_.insert(items_.begin(), label("Today's entry"));
}
void System::records() {
  bool task = page_ == Page::Tasks;
  std::string data;
  time_t selectedDate = 0;
  struct tm selected {};
  if (!task && validDate(clockDate_, selectedDate))
    gmtime_r(&selectedDate, &selected);
  volume_.read(task ? "/sys/tasks.txt" : "/sys/events.txt", data);
  entries_.clear();
  items_.clear();
  for (const auto& line : split(data, '\n')) {
    auto parts = split(line, '|');
    if (parts.size() < (task ? 4u : 5u))
      continue;
    if (!task && !calendarOccursOn(compactDate(parts[1]), parts[4], compactDate(clockDate_),
                                   selected.tm_mon + 1, selected.tm_mday, selected.tm_wday))
      continue;
    entries_.push_back({line, false});
    items_.push_back(task ? ((parts[3] == "1" ? "[x]  " : "[ ]  ") + parts[0] + "     " + parts[1])
                          : parts[2] + "     " + parts[0]);
  }
  selected_ = std::clamp(selected_, 0, std::max(0, int(items_.size()) - 1));
}
void System::editRecord(bool existing) {
  const bool task = page_ == Page::Tasks;
  if (existing && entries_.empty())
    return;
  originalRecord_ = existing ? entries_[selected_].name : "";
  if (existing) {
    recordFields_ = split(originalRecord_, '|');
    recordFields_.resize(task ? 4 : 6);
    auto& date = recordFields_[1];
    if (date.size() == 8)
      date = date.substr(0, 4) + "-" + date.substr(4, 2) + "-" + date.substr(6);
  } else if (task)
    recordFields_ = {"", formatDate(clockNow(), "%Y-%m-%d"), "0", "0"};
  else
    recordFields_ = {"", clockDate_, "09:00", "60", "NO", ""};
  recordField(0);
}
void System::recordField(size_t index) {
  const bool task = page_ == Page::Tasks;
  static const char* const taskLabels[] = {"Task name", "Due date (YYYY-MM-DD)",
                                           "Priority (0 to 9)"};
  static const char* const eventLabels[] = {"Event name",
                                            "Start date (YYYY-MM-DD)",
                                            "Start time (HH:MM)",
                                            "Duration in minutes",
                                            "Repeat (NO, DAILY, WEEKLY, MONTHLY or YEARLY rule)",
                                            "Event notes"};
  if (index < (task ? 3u : 6u)) {
    ask(
        task ? taskLabels[index] : eventLabels[index], recordFields_[index],
        [this, index, task](const auto& value) {
          time_t date;
          int hour = 0, minute = 0;
          bool valid = value.find('|') == value.npos && (index != 0 || !value.empty());
          if (index == 1)
            valid = valid && validDate(value, date);
          if (index == 2 && task)
            valid = value.size() == 1 && value[0] >= '0' && value[0] <= '9';
          if (index == 2 && !task)
            valid = value.size() == 5 && value[2] == ':' &&
                    value.find_first_not_of("0123456789:") == value.npos &&
                    sscanf(value.c_str(), "%2d:%2d", &hour, &minute) == 2 && hour < 24 &&
                    minute < 60;
          if (index == 3 && !task)
            valid = !value.empty() && value.size() <= 5 &&
                    value.find_first_not_of("0123456789") == value.npos;
          recordFields_[index] = value;
          if (!valid) {
            recordField(index);
            info("Check the value and try again");
            return;
          }
          recordField(index + 1);
        },
        false, index == 0 || (!task && index == 5));
    return;
  }
  recordFields_[1] = compactDate(recordFields_[1]);
  std::string record;
  for (size_t i = 0; i < recordFields_.size(); ++i) {
    if (i)
      record += '|';
    record += recordFields_[i];
  }
  auto file = task ? "/sys/tasks.txt" : "/sys/events.txt";
  std::string data;
  if (!volume_.read(file, data) && !missing(volume_, file)) {
    info("Could not read entries");
    return;
  }
  auto rows = split(data, '\n');
  auto match = std::find(rows.begin(), rows.end(), originalRecord_);
  if (originalRecord_.empty())
    rows.push_back(record);
  else if (match != rows.end())
    *match = record;
  else {
    info("Entry has changed");
    return;
  }
  info(volume_.write(file, join(rows)) ? "Entry saved" : "Could not save entry");
  records();
}
void System::calendar(int delta) {
  time_t t = 0;
  if (validDate(clockDate_, t))
    clockDate_ = formatDate(t + delta * 86400, "%Y-%m-%d");
  selected_ = 0;
  records();
  dirty = true;
}
void System::query(const std::string& word) {
  auto q = lower(word);
  items_.clear();
  selected_ = 0;
  command_ = word;
  if (q.empty() || q[0] < 'a' || q[0] > 'z') {
    info("Enter a dictionary word");
    return;
  }
  auto file = volume_.resolve(std::string("/dict/") + char(std::toupper(q[0])) + ".txt");
  FILE* f = file.empty() ? nullptr : fopen(file.c_str(), "r");
  if (!f) {
    info("Install the OPTED letter files in /dict");
    return;
  }
  char buffer[512];
  std::string line;
  while (fgets(buffer, sizeof buffer, f)) {
    // Keep one displayable definition and a bounded page of prefix matches in PSRAM.
    std::string_view chunk(buffer);
    if (line.size() < 8192)
      line.append(chunk.substr(0, 8192 - line.size()));
    if (chunk.find('\n') == chunk.npos && !feof(f))
      continue;
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
      line.pop_back();
    if (lower(line.substr(0, q.size())) == q) {
      items_.push_back(line);
      if (items_.size() == 100)
        break;
    } else if (!items_.empty())
      break;
    line.clear();
  }
  fclose(f);
  info(items_.empty() ? "No matching entries" : "Enter to read definition");
}
void System::loader() {
  items_.clear();
  if (loaderView_ == LoaderView::Slots) {
    for (int i = 1; i <= 4; ++i) {
      auto name = apps_.name(i);
      items_.push_back(std::string(1, char('A' + i - 1)) + "    " +
                       (name.empty() ? label("Empty slot") : name));
    }
  } else if (loaderView_ == LoaderView::Actions)
    items_ = {"Launch", "Install package", "Remove installed app"};
  else {
    std::vector<Entry> entries;
    volume_.list("/apps", entries);
    for (auto& e : entries)
      if (!e.directory && suffix(lower(e.name), ".tar"))
        items_.push_back(e.name);
    if (items_.empty())
      info("Place an application .tar in /apps");
  }
  selected_ = 0;
}
void System::launch(int slot) {
  if (apps_.launch(slot, message_)) {
    page_ = Page::External;
    message_.clear();
  }
  dirty = true;
}
void System::homeCommand(std::string command) {
  auto cmd = lower(command);
  command_.clear();
  message_.clear();
  if (cmd.size() == 1 && cmd[0] >= 'a' && cmd[0] <= 'd') {
    launch(cmd[0] - 'a' + 1);
    return;
  }
  if (!cmd.empty() && cmd.front() == '/') {
    openFile(command);
    return;
  }
  if (cmd == "lock" || cmd == "lock on") {
    if (preference("pin").empty()) {
      go(Page::Settings);
      selected_ = 2;
      activate();
    } else
      lock();
    return;
  }
  if (cmd == "date" || cmd == "time") {
    dateTime();
    return;
  }
  static const std::pair<const char*, Page> aliases[] = {
      {"note", Page::Text},     {"text", Page::Text},     {"write", Page::Text},
      {"notebook", Page::Text}, {"notepad", Page::Text},  {"1", Page::Text},
      {"file", Page::Files},    {"wiz", Page::Files},     {"file wizard", Page::Files},
      {"2", Page::Files},       {"usb", Page::USB},       {"3", Page::USB},
      {"chat", Page::Comm},     {"4", Page::Comm},        {"set", Page::Settings},
      {"5", Page::Settings},    {"task", Page::Tasks},    {"6", Page::Tasks},
      {"cal", Page::Calendar},  {"7", Page::Calendar},    {"journ", Page::Journal},
      {"8", Page::Journal},     {"dict", Page::Lexicon},  {"9", Page::Lexicon},
      {"term", Page::Terminal}, {"ssh", Page::Terminal},  {"0", Page::Terminal},
      {"app", Page::Loader},    {"loader", Page::Loader}, {"home", Page::Home},
      {"setup", Page::Setup}};
  for (auto p : HomeApps)
    if (cmd == lower(Titles[int(p)]) || command == localized(Titles[int(p)], true)) {
      go(p);
      return;
    }
  for (auto alias : aliases)
    if (cmd == alias.first) {
      go(alias.second);
      if (cmd == "ssh")
        terminal(cmd);
      return;
    }
  if (cmd.rfind("roll d", 0) == 0) {
    int sides = atoi(cmd.c_str() + 6);
    info(sides > 0 ? std::to_string(1 + rand() % sides) : "Enter a positive die size");
    return;
  }
  info("Unknown command: " + command);
}

void System::activate() {
  dirty = true;
  switch (page_) {
    case Page::Home:
      if (!command_.empty()) {
        homeCommand(command_);
        return;
      }
      if (selected_ < 11)
        go(HomeApps[selected_]);
      else
        launch(selected_ - 10);
      break;
    case Page::Setup:
      if (setupStep_ == 1 && selected_ == 1) {
        dateTime();
        break;
      }
      if (setupStep_ < 2) {
        ++setupStep_;
        setup();
      } else if (setPreference("onboarded", "1"))
        go(Page::Home);
      else
        info("Could not save setup");
      break;
    case Page::Files:
      if (!entries_.empty()) {
        auto e = entries_[selected_];
        auto target = child(directory_, e.name);
        if (e.directory) {
          directory_ = target;
          selected_ = 0;
          files();
        } else
          openFile(target);
      }
      break;
    case Page::Journal:
      if (selected_ == 0)
        openFile("/journal/" + formatDate(clockNow(), "%Y%m%d") + ".txt", true);
      else if (!entries_[selected_ - 1].directory)
        openFile(child(directory_, entries_[selected_ - 1].name));
      break;
    case Page::Settings:
      switch (selected_) {
        case 0: {
          int scale = editor_.scale == 1 ? 2 : 1;
          if (setPreference("largeText", scale == 2 ? "1" : "0"))
            editor_.scale = scale;
          else
            info("Could not save text size");
          settings();
          break;
        }
        case 1:
          dateTime();
          break;
        case 2:
          ask(
              "New PIN (4 to 8 digits)", "",
              [this](const std::string& pin) {
                if (pin.size() < 4 || pin.size() > 8 ||
                    pin.find_first_not_of("0123456789") != pin.npos) {
                  info("Use 4 to 8 digits");
                  return;
                }
                ask(
                    "Confirm new PIN", "",
                    [this, pin](const std::string& confirm) {
                      if (pin != confirm) {
                        info("PINs do not match");
                        return;
                      }
                      auto salt = newSalt();
                      auto digest = sha256(salt + pin);
                      if (salt.size() != 32 || digest.size() != 64 ||
                          !setPreference("pin", salt + digest)) {
                        info("Could not save PIN");
                        return;
                      }
                      settings();
                      info("PIN saved");
                    },
                    true);
              },
              true);
          break;
        case 3:
          if (preference("pin").empty())
            info("Set a PIN first");
          else
            lock();
          break;
        case 4:
          ask(
              "Enter current PIN to remove lock", "",
              [this](const std::string& s) {
                auto saved = preference("pin");
                if (saved.size() == 96 && saved.substr(32) == sha256(saved.substr(0, 32) + s) &&
                    setPreference("pin", "")) {
                  settings();
                  info("PIN removed");
                } else
                  info("Incorrect PIN");
              },
              true);
          break;
        case 6:
          if (setPreference("language", chinese_ ? "en" : "zh-CN"))
            chinese_ = !chinese_;
          else
            info("Could not save language");
          settings();
          break;
        case 5:
          go(Page::Setup);
          break;
      }
      break;
    case Page::Tasks:
    case Page::Calendar:
      editRecord(!entries_.empty());
      break;
    case Page::Lexicon:
      if (items_.empty())
        ask("Look up a word", "", [this](const auto& s) { query(s); });
      else {
        definition_.open(items_[selected_]);
        readingDefinition_ = true;
      }
      break;
    case Page::Loader:
      if (items_.empty())
        break;
      if (loaderView_ == LoaderView::Slots) {
        slot_ = selected_ + 1;
        loaderView_ = LoaderView::Actions;
        loader();
      } else if (loaderView_ == LoaderView::Actions) {
        if (selected_ == 0)
          launch(slot_);
        else if (selected_ == 1) {
          loaderView_ = LoaderView::Packages;
          loader();
        } else
          ask("Remove the app in this slot? Type YES", "", [this](const std::string& s) {
            if (s == "YES")
              info(apps_.uninstall(slot_) ? "App removed" : "Slot is empty");
            loaderView_ = LoaderView::Slots;
            loader();
          });
      } else {
        apps_.install(slot_, "/apps/" + items_[selected_], message_);
        loaderView_ = LoaderView::Slots;
        loader();
      }
      break;
    default:
      break;
  }
}
void System::menuKey(int k) {
  int count = page_ == Page::Home ? 15 : int(items_.size());
  if (!count)
    return;
  int step = 1;
  if (k == PM_PAGE_UP || k == PM_PAGE_DOWN)
    step = (ListBottom - 180) / ListPitch;
  if (page_ == Page::Home && (k == PM_UP || k == PM_DOWN))
    step = 5;
  if (k == PM_UP || k == PM_LEFT || k == PM_PAGE_UP)
    selected_ = std::max(0, selected_ - step);
  if (k == PM_DOWN || k == PM_RIGHT || k == PM_PAGE_DOWN)
    selected_ = std::min(count - 1, selected_ + step);
  if (k == PM_HOME)
    selected_ = 0;
  if (k == PM_END)
    selected_ = count - 1;
}
bool System::acceptsPinyin() const {
  if (submit_)
    return composePrompt_;
  return page_ == Page::Text || (page_ == Page::External && apps_.textFocused());
}
void System::commitText(std::string_view text) {
  if (text.empty() || !utf8::valid(text))
    return;
  dirty = true;
  pinyin_.reset();
  if (submit_) {
    if (secret_ && text.find_first_not_of("0123456789") != text.npos)
      return;
    if (text.find_first_of("\r\n") != text.npos ||
        input_.size() + text.size() > (secret_ ? 8u : 512u))
      return;
    input_.insert(caret_, text);
    caret_ += text.size();
  } else if (page_ == Page::External) {
    if (apps_.textFocused()) {
      if (!apps_.event(PM_FOLD_TEXT, 0, text))
        go(Page::Home);
    } else {
      for (unsigned char c : text) {
        if (c >= 32 && c <= 126 && !apps_.event(PM_FOLD_KEY, c)) {
          go(Page::Home);
          break;
        }
      }
    }
  } else if (page_ == Page::Text) {
    if (!editor_.insert(text))
      info("Document is full");
  } else if (page_ == Page::Home || page_ == Page::Terminal) {
    if (command_.size() + text.size() <= 256)
      command_.append(text);
  }
}
void System::key(int k) {
  if (!k)
    return;
  dirty = true;
  if (k == PM_REFRESH) {
    refresh = true;
    return;
  }
  if (acceptsPinyin()) {
    if (k == PM_IME_TOGGLE) {
      pinyin_.reset();
      imeEnabled_ = !imeEnabled_;
      setPreference("inputMode", imeEnabled_ ? "zh" : "en");
      return;
    }
    std::string commit;
    if (imeEnabled_ && pinyin_.key(k, commit)) {
      if (!commit.empty())
        commitText(commit);
      return;
    }
    if (!pinyin_.spelling().empty())
      return;
    if (k >= 32 && k <= 126) {
      if (imeEnabled_ && !submit_) {
        const std::string_view ascii = ",.!?:;";
        const char* punctuation[] = {"，", "。", "！", "？", "：", "；"};
        auto n = ascii.find(char(k));
        if (n != ascii.npos) {
          commitText(punctuation[n]);
          return;
        }
      }
      char c = char(k);
      commitText(std::string_view(&c, 1));
      return;
    }
  }
  if (k == PM_IME_TOGGLE)
    return;
  if (submit_) {
    if (k == PM_ESCAPE) {
      if (!locked_) {
        submit_ = {};
        prompt_.clear();
        input_.clear();
        secret_ = false;
      }
      return;
    }
    if (k == PM_ENTER) {
      auto fn = std::move(submit_);
      submit_ = {};
      auto value = std::move(input_);
      input_.clear();
      prompt_.clear();
      secret_ = false;
      message_.clear();
      fn(value);
      return;
    }
    if (k == PM_LEFT && caret_)
      caret_ = utf8::prev(input_, caret_);
    else if (k == PM_RIGHT && caret_ < input_.size())
      caret_ = utf8::next(input_, caret_);
    else if (k == PM_HOME)
      caret_ = 0;
    else if (k == PM_END)
      caret_ = input_.size();
    else if (k == PM_BACKSPACE && caret_) {
      auto start = utf8::prev(input_, caret_);
      input_.erase(start, caret_ - start);
      caret_ = start;
    } else if (k == PM_DELETE && caret_ < input_.size())
      input_.erase(caret_, utf8::next(input_, caret_) - caret_);
    else if (k >= 32 && k <= 126 && input_.size() < (secret_ ? 8u : 512u))
      commitText(std::string(1, char(k)));
    return;
  }
  if (page_ == Page::External) {
    if (k == PM_ESCAPE || !apps_.event(PM_FOLD_KEY, k))
      go(Page::Home);
    return;
  }
  if (script_.frame() && (k == PM_ESCAPE || !script_.running())) {
    script_.stop();
    return;
  }
  if (readingDefinition_) {
    if (k == PM_ESCAPE || k == PM_ENTER)
      readingDefinition_ = false;
    else if (k == PM_UP || k == PM_DOWN || k == PM_PAGE_UP || k == PM_PAGE_DOWN)
      definition_.key(k);
    return;
  }
  if (k == PM_ESCAPE) {
    if (page_ == Page::Setup && preference("onboarded") != "1")
      return;
    if (page_ == Page::Text && editor_.modified) {
      ask("Unsaved changes: S to save, D to discard, Esc to continue", "", [this](const auto& s) {
        if (lower(s) == "s")
          saveFile(true);
        else if (lower(s) == "d")
          go(Page::Home);
      });
      return;
    }
    if (page_ == Page::Loader && loaderView_ != LoaderView::Slots) {
      loaderView_ = loaderView_ == LoaderView::Packages ? LoaderView::Actions : LoaderView::Slots;
      loader();
      return;
    }
    if (page_ == Page::Files && directory_ != "/") {
      directory_ = parent(directory_);
      selected_ = 0;
      files();
      return;
    }
    go(Page::Home);
    return;
  }
  message_.clear();
  if (script_.running()) {
    script_.lastKey = k;
    return;
  }
  if (page_ == Page::Text) {
    if (k == PM_SAVE)
      saveFile(false);
    else
      editor_.key(k);
    return;
  }
  if (page_ == Page::Home || page_ == Page::Terminal) {
    if (k >= 32 && k <= 126 && command_.size() < 256) {
      command_ += char(k);
      return;
    }
    if (k == PM_BACKSPACE && !command_.empty()) {
      command_.erase(utf8::prev(command_, command_.size()));
      return;
    }
    if (page_ == Page::Terminal && k == PM_ENTER) {
      auto s = command_;
      command_.clear();
      terminal(s);
      return;
    }
  }
  if (page_ == Page::Files) {
    if (k == 'n') {
      ask(
          "New file name", "", [this](const auto& s) { openFile(child(directory_, s), true); },
          false, true);
      return;
    }
    if (k == 'r') {
      changeFile();
      return;
    }
    if (k == 'm') {
      ask(
          "New folder name", "",
          [this](const auto& s) {
            if (!volume_.mkdir(child(directory_, s)))
              info("Could not create folder");
            files();
          },
          false, true);
      return;
    }
    if (k == PM_DELETE && !entries_.empty()) {
      auto file = child(directory_, entries_[selected_].name);
      ask("Delete " + file + "? Type YES", "", [this, file](const auto& s) {
        if (s == "YES" && !volume_.remove(file))
          info("Could not delete file");
        files();
      });
      return;
    }
  }
  if (page_ == Page::Tasks || page_ == Page::Calendar) {
    if (k == 'n') {
      editRecord(false);
      return;
    }
    if (page_ == Page::Calendar && (k == PM_LEFT || k == PM_RIGHT)) {
      calendar(k == PM_LEFT ? -1 : 1);
      return;
    }
    if (page_ == Page::Calendar && k == 'g') {
      ask("Go to date (YYYY-MM-DD)", clockDate_, [this](const auto& s) {
        time_t t;
        if (validDate(s, t)) {
          clockDate_ = s;
          records();
        } else
          info("Invalid date");
      });
      return;
    }
    if (!entries_.empty() && (k == PM_DELETE || (k == ' ' && page_ == Page::Tasks))) {
      auto entry = entries_[selected_].name;
      auto file = page_ == Page::Tasks ? "/sys/tasks.txt" : "/sys/events.txt";
      auto modify = [this, entry, file, k](const std::string& s) {
        if (k == PM_DELETE && s != "YES")
          return;
        std::string data;
        if (!volume_.read(file, data)) {
          info("Could not read entries");
          return;
        }
        auto rows = split(data, '\n');
        auto it = std::find(rows.begin(), rows.end(), entry);
        if (it == rows.end())
          return;
        if (k == PM_DELETE)
          rows.erase(it);
        else {
          auto pos = it->rfind('|');
          if (pos != it->npos)
            *it = it->substr(0, pos + 1) + (it->substr(pos + 1) == "1" ? "0" : "1");
        }
        if (!volume_.write(file, join(rows)))
          info("Could not save entries");
        records();
      };
      if (k == PM_DELETE)
        ask("Delete selected entry? Type YES", "", modify);
      else
        modify("");
      return;
    }
  }
  if (page_ == Page::Lexicon && k == '/') {
    ask("Look up a word", "", [this](const auto& s) { query(s); });
    return;
  }
  if (k == PM_ENTER)
    activate();
  else
    menuKey(k);
}
std::string System::label(std::string_view text) const {
  return localized(text, chinese_);
}
void System::heading(std::string_view title) {
  canvas_.text(56, 92, label(title), 2);
  canvas_.rect(56, 120, Width - 112, 3);
  auto date = label(formatDate(clockNow(), "%a")) + formatDate(clockNow(), "  %Y-%m-%d   %H:%M");
  canvas_.text(Width - 56 - Canvas::measure(date), 86, date);
}
void System::footer(std::string_view hint) {
  canvas_.rect(56, Height - 74, Width - 112, 2);
  canvas_.text(56, Height - 30,
               shorten(message_.empty() ? label(hint) : label(message_), Width - 112));
}
void System::listPaint(int top) {
  int count = std::max(1, (ListBottom - top) / ListPitch);
  int start = selected_ / count * count;
  for (int i = start; i < int(items_.size()) && i < start + count; ++i) {
    int y = top + (i - start) * ListPitch;
    if (selected_ == i)
      canvas_.rect(52, y - 32, Width - 104, 48);
    canvas_.text(76, y,
                 shorten((page_ == Page::Settings || page_ == Page::Setup ||
                          (page_ == Page::Loader && loaderView_ == LoaderView::Actions))
                             ? label(items_[i])
                             : items_[i],
                         Width - 160),
                 1, i != selected_);
  }
}
static void paragraph(Canvas& canvas, int x, int y, int width, const std::string& s) {
  int used = 0;
  size_t first = 0, pos = 0;
  while (pos < s.size()) {
    auto start = pos;
    uint32_t cp;
    utf8::take(s, pos, cp);
    int advance = Canvas::advance(cp);
    if (used + advance > width) {
      canvas.text(x, y, std::string_view(s).substr(first, start - first));
      y += 36;
      first = start;
      used = 0;
    }
    used += advance;
  }
  canvas.text(x, y, std::string_view(s).substr(first));
}
void System::paint(bool force) {
  if (!dirty && !force)
    return;
  dirty = false;
  const bool editorPage = page_ == Page::Text && !submit_ && !script_.frame();
  const bool reuse = editorPage && retainedEditor_ && !force;
  retainedEditor_ = editorPage;
  changedRows_.fill(!reuse);
  if (!reuse)
    canvas_.clear();
  if (page_ == Page::External) {
    if (!apps_.event(PM_FOLD_PAINT)) {
      go(Page::Home);
      paint();
    } else if (apps_.textFocused())
      paintIme();
    else
      pinyin_.reset();
    return;
  }
  if (auto* frame = script_.frame()) {
    canvas_ = *frame;
    return;
  }
  auto minute = clockNow() / 60;
  if (!reuse || minute != paintedMinute_) {
    if (reuse) {
      canvas_.rect(0, 0, Width, 132, false);
      std::fill_n(changedRows_.begin(), 132, true);
    }
    heading(page_ == Page::Home ? "PocketMage" : pageName());
    paintedMinute_ = minute;
  }
  std::string hint = "Arrows to navigate   /   Enter to select   /   Esc for Home";
  switch (page_) {
    case Page::Home: {
      int pitch = (Width - 112) / 5;
      for (int i = 0; i < 15; ++i) {
        int x = 56 + i % 5 * pitch, y = 166 + (i / 5) * 220;
        auto name = i < 11 ? label(Titles[int(HomeApps[i])]) : apps_.name(i - 10);
        if (name.empty())
          name = label("Slot") + " " + char('A' + i - 11);
        bool ink = selected_ != i;
        if (!ink)
          canvas_.rect(x, y, pitch - 12, 194);
        if (i < 11)
          icon(canvas_, Icons[i], x + 26, y + 25, 2, ink);
        else {
          auto data = apps_.icon(i - 10);
          if (data.size() == 200)
            icon(canvas_, (const unsigned char*)data.data(), x + 26, y + 25, 2, ink);
          else
            canvas_.text(x + 26, y + 90, std::string(1, char('A' + i - 11)), 2, ink);
        }
        canvas_.text(x + 26, y + 156, shorten(name, pitch - 50), 1, ink);
      }
      canvas_.text(56, 915, "> " + command_);
      hint = "Type a command or choose an application";
      break;
    }
    case Page::Text:
      editor_.paint(canvas_, reuse ? &changedRows_ : nullptr);
      hint = (path_.empty() ? label("Untitled") : path_) + (editor_.modified ? " *" : "") +
             "     " + label("Ctrl-S save   /   Esc close");
      break;
    case Page::Setup:
      if (setupStep_ == 0)
        canvas_.text(56, 200, "PocketMage Fold     /     ED060KD1");
      if (setupStep_ == 1)
        canvas_.text(56, 200, label("Clock") + "     " + formatDate(clockNow(), "%Y-%m-%d %H:%M"));
      if (setupStep_ == 2)
        canvas_.text(56, 200,
                     label("Use the arrow keys to move, Enter to choose and Esc to go back."));
      listPaint(326);
      break;
    case Page::Files:
      canvas_.text(56, 175, directory_);
      listPaint(252);
      hint = "Enter open   /   N new file   /   M new folder   /   R rename   /   Delete remove   "
             "/   Esc back";
      break;
    case Page::Tasks:
      listPaint();
      hint = "N new task   /   Enter edit   /   Space mark complete   /   Delete remove   /   Esc "
             "back";
      break;
    case Page::Calendar: {
      canvas_.text(56, 192, clockDate_, 2);
      time_t selected;
      if (validDate(clockDate_, selected)) {
        struct tm t {};
        gmtime_r(&selected, &t);
        int day = t.tm_mday;
        t.tm_mday = 1;
        auto first = mktime(&t);
        auto month = t.tm_mon;
        const char* days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        for (int i = 0; i < 7; ++i)
          canvas_.text(70 + i * 185, 260, label(days[i]));
        for (int d = 1; d <= 31; ++d) {
          time_t date = first + (d - 1) * 86400;
          struct tm q {};
          gmtime_r(&date, &q);
          if (q.tm_mon != month)
            break;
          int cell = t.tm_wday + d - 1, x = 70 + cell % 7 * 185, y = 320 + cell / 7 * 50;
          if (d == day)
            canvas_.rect(x - 12, y - 31, 70, 43);
          canvas_.text(x, y, std::to_string(d), 1, d != day);
        }
      }
      listPaint(680);
      hint = "Left/right day   /   G date   /   N new event   /   Enter edit   /   Delete remove";
      break;
    }
    case Page::USB:
    case Page::Comm:
      paragraph(canvas_, 56, 210, Width - 112,
                label(page_ == Page::USB ? "USB mass storage is unavailable on this board. The USB "
                                           "connector provides serial keyboard input."
                                         : "Mesh radio is unavailable. No peers connected."));
      hint = "Esc for Home";
      break;
    case Page::Lock:
      break;
    case Page::Terminal: {
      auto rows = split(termOutput_, '\n');
      int y = 176;
      size_t first = rows.size() > 19 ? rows.size() - 19 : 0;
      for (size_t i = first; i < rows.size(); ++i) {
        canvas_.text(56, y, shorten(rows[i], Width - 112));
        y += 40;
      }
      canvas_.text(56, 950, "> " + command_);
      hint = "Type help for commands   /   Esc for Home";
      break;
    }
    case Page::Loader:
      listPaint();
      hint = "Enter to select   /   Esc back";
      break;
    case Page::Lexicon:
      if (readingDefinition_) {
        definition_.paint(canvas_);
        hint = "Arrows/Page Up/Page Down to read   /   Esc back";
      } else {
        listPaint();
        hint = "/ search   /   Enter read definition   /   Esc back";
      }
      break;
    default:
      listPaint();
      break;
  }
  if (submit_) {
    int top = 330;
    canvas_.rect(100, top, Width - 200, 425);
    canvas_.rect(104, top + 4, Width - 208, 417, false);
    paragraph(canvas_, 150, top + 76, Width - 300, label(prompt_));
    std::string visible = secret_ ? std::string(input_.size(), '*') : input_;
    size_t from = 0;
    while (from < caret_ &&
           Canvas::measure(std::string_view(visible).substr(from, caret_ - from)) > Width - 340)
      from = utf8::next(visible, from);
    auto shown = visible.substr(from);
    canvas_.text(150, top + 300, shorten(shown, Width - 300));
    int x = 150 + Canvas::measure(std::string_view(visible).substr(from, caret_ - from));
    canvas_.rect(x, top + 274, 2, 34);
    canvas_.rect(150, top + 322, Width - 300, 2);
    hint = locked_ ? "Enter to unlock" : "Enter to confirm   /   Esc to cancel";
  }
  const std::string& footerText = message_.empty() ? hint : message_;
  if (!reuse || paintedFooter_ != footerText || paintedImeEnabled_ != imeEnabled_ ||
      paintedImeRevision_ != pinyin_.revision()) {
    if (reuse) {
      if (pinyin_.spelling().empty())
        canvas_.rect(0, Height - 136, Width, 136, false);
      std::fill_n(changedRows_.end() - 136, 136, true);
    }
    if (!acceptsPinyin() || pinyin_.spelling().empty())
      footer(hint);
    if (acceptsPinyin())
      paintIme();
    if (editorPage) {
      paintedFooter_ = footerText;
      paintedImeEnabled_ = imeEnabled_;
      paintedImeRevision_ = pinyin_.revision();
    }
  }
}
void System::paintIme() {
  auto& words = pinyin_.candidates();
  if (pinyin_.spelling().empty()) {
    auto mode = label(imeEnabled_ ? "Pinyin" : "Latin");
    auto tag = "Ctrl-G  " + mode;
    int x = Width - 56 - Canvas::measure(tag);
    canvas_.rect(x - 10, Height - 70, Width - x, 62, false);
    canvas_.text(x, Height - 30, tag);
    return;
  }
  canvas_.rect(0, Height - 136, Width, 136, false);
  canvas_.rect(56, Height - 135, Width - 112, 2);
  canvas_.text(56, Height - 92, pinyin_.spelling());
  auto page = std::to_string(pinyin_.first() / 5 + 1) + "/" +
              std::to_string(std::max(size_t(1), (words.size() + 4) / 5)) + "  -/=";
  canvas_.text(Width - 56 - Canvas::measure(page), Height - 92, page);
  int pitch = (Width - 112) / 5;
  for (size_t i = pinyin_.first(); i < std::min(words.size(), pinyin_.first() + 5); ++i) {
    auto cell = i - pinyin_.first();
    canvas_.text(56 + cell * pitch, Height - 36,
                 shorten(std::to_string(cell + 1) + " " + words[i], pitch - 12));
  }
}
void System::terminal(std::string command) {
  termOutput_ += "> " + command + "\n";
  auto space = command.find(' ');
  auto op = lower(command.substr(0, space));
  auto arg = space == command.npos ? "" : command.substr(space + 1);
  if (op == "help")
    termOutput_ +=
        label("ls [folder], cat <file>, edit <file>, run <script>, brew <code>, clear, ssh, home") +
        "\n";
  else if (op == "clear")
    termOutput_.clear();
  else if (op == "home" || op == "exit")
    go(Page::Home);
  else if (op == "ssh")
    termOutput_ += label("SSH unavailable: network transport is offline.") + "\n";
  else if (op == "ls") {
    std::vector<Entry> rows;
    if (!volume_.list(arg.empty() ? "/" : arg, rows))
      termOutput_ += label("Cannot read folder") + "\n";
    for (const auto& r : rows)
      termOutput_ += r.name + (r.directory ? "/\n" : "\n");
  } else if (op == "edit")
    openFile(arg, true);
  else if (op == "cat" || op == "run" || op == "brew") {
    std::string value;
    if (op == "brew")
      script_.run(volume_, arg, termOutput_, chinese_);
    else if (!volume_.read(arg, value))
      termOutput_ += label("Cannot read file") + "\n";
    else if (op == "cat")
      termOutput_ += value + "\n";
    else
      script_.run(volume_, value, termOutput_, chinese_);
  } else if (!op.empty())
    termOutput_ += label("Unknown command") + "\n";
  if (termOutput_.size() > 8192)
    termOutput_.erase(0, utf8::prev(termOutput_, termOutput_.size() - 8192 + 1));
}
void System::tick() {
  if (script_.running()) {
    auto revision = script_.revision;
    auto size = termOutput_.size();
    script_.tick();
    if (script_.revision != revision || termOutput_.size() != size || !script_.running())
      dirty = true;
  }
  auto minute = clockNow() / 60;
  if (minute != lastMinute_) {
    lastMinute_ = minute;
    // While typing, update the clock along with the next edit. Idle text
    // and composition must not initiate a physical panel scan.
    if (!acceptsPinyin())
      dirty = true;
  }
}
}
