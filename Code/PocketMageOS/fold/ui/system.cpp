#include "system.h"
#include "ime_bar.h"
#include "text_caret.h"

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
std::string_view bundledExample(bool note);
namespace {
constexpr const char* Titles[] = {"Home",    "TXT",      "FileWiz",    "Device info",
                                  "Wi-Fi",   "Settings", "Tasks",      "Calendar",
                                  "Journal", "Lexicon",  "Terminal",   "App Loader",
                                  "Welcome", "Locked",   "Application"};
constexpr Page HomeApps[] = {Page::Text,    Page::Files,    Page::Settings,
                             Page::Tasks,   Page::Calendar, Page::Journal,
                             Page::Lexicon, Page::Terminal, Page::Loader};
const unsigned char* const Icons[] = {_homeIcons2,    _homeIcons3,  _homeIcons6,
                                      taskIconTasks0, _homeIcons7,  _homeIcons8,
                                      _homeIcons9,    _homeIcons11, _homeIcons10};
constexpr int HomeCount = sizeof(HomeApps) / sizeof(*HomeApps), HomeColumns = 4;
constexpr int ListBottom = Height - 110;
constexpr const char* TaskLabels[] = {"Task name", "Due date (YYYY-MM-DD)", "Priority (0 to 9)"};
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
void icon(Canvas& canvas, const unsigned char* bits, int x, int y, int scale) {
  for (int row = 0; row < 40; ++row)
    for (int col = 0; col < 40; ++col)
      if (bits[row * 5 + col / 8] & (128 >> (col % 8)))
        canvas.rect(x + col * scale, y + row * scale, scale, scale);
}
std::string shorten(std::string_view line, int width, int scale = 1) {
  int used = 0;
  const int available = width - Canvas::measure("...", scale);
  size_t truncated = 0;
  for (size_t pos = 0; pos < line.size();) {
    uint32_t cp;
    utf8::take(line, pos, cp);
    used += Canvas::advance(cp, scale);
    if (used > width)
      return std::string(line.substr(0, truncated)) + "...";
    if (used <= available)
      truncated = pos;
  }
  return std::string(line);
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
  auto size = preference("textScale");
  editor_.scale = size.empty() ? (preference("largeText") == "0" ? 1 : 2)
                               : std::clamp(atoi(size.c_str()), 1, 3);
  if (!preference("pin").empty())
    lock();
  else
    go(preference("onboarded") == "1" ? Page::Home : Page::Setup);
}
const char* System::pageName() const {
  return Titles[int(page_)];
}
void System::closeDialog() {
  submit_ = {};
  choice_ = {};
  prompt_.clear();
  detail_.clear();
  input_.clear();
  actions_.clear();
  dialogFocus_ = -1;
  fieldSelected_ = false;
  passwordPrompt_ = secret_ = composePrompt_ = false;
  pinyin_.reset();
  dirty = true;
}
void System::ask(std::string title, std::string value, Submit submit, bool secret, bool compose,
                 std::string action) {
  closeDialog();
  message_.clear();
  composePrompt_ = compose;
  prompt_ = std::move(title);
  input_ = std::move(value);
  caret_ = input_.size();
  submit_ = std::move(submit);
  secret_ = secret;
  actions_ = {std::move(action)};
  if (!locked_)
    actions_.push_back("Cancel");
}
void System::choose(std::string title, std::string detail, std::vector<std::string> actions,
                    int cancelIndex, Choice choice) {
  closeDialog();
  message_.clear();
  prompt_ = std::move(title);
  detail_ = std::move(detail);
  actions_ = std::move(actions);
  choice_ = std::move(choice);
  cancelIndex_ = cancelIndex;
  dialogFocus_ = 0;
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
  if (!path_.empty() && page_ == Page::Text && !editor_.modified && editor_.markdown)
    setPreference(positionKey().c_str(), std::to_string(editor_.position()));
  browsingOutline_ = false;
  headings_.clear();
  taskField_ = -1;
  commandIme_ = false;
  auto app = [](Page p) { return p == Page::USB || p == Page::Wifi ? Page::Settings : p; };
  if (page == Page::Home)
    appRefresh = false;
  else if (app(page) != app(page_))
    appRefresh = true;
  page_ = page;
  selected_ = 0;
  items_.clear();
  entries_.clear();
  closeDialog();
  command_.clear();
  message_.clear();
  dirty = true;
  switch (page) {
    case Page::Setup:
      setupStep_ = 0;
      setup();
      break;
    case Page::Text:
      editor_.markdown = true;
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
    case Page::Wifi:
      selectedNetwork_.clear();
      wifi_.scan();
      wifiMenu();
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
void System::wifiMenu() {
  items_.clear();
  if (selectedNetwork_.empty()) {
    items_.push_back(label(wifi_.connecting ? "Cancel connection" : "Scan networks"));
    networks_ = wifi_.choices();
    for (const auto& ap : networks_)
      items_.push_back(ap.name + (wifi_.known(ap.name) ? "   " + label("Saved network") : ""));
  } else {
    items_ = {label("Connect")};
    if (wifi_.known(selectedNetwork_)) {
      items_.push_back(label("Change password"));
      items_.push_back(label("Forget network"));
    }
  }
  selected_ = std::clamp(selected_, 0, int(items_.size()) - 1);
}
void System::wifiActivate() {
  if (selectedNetwork_.empty()) {
    if (!selected_) {
      if (wifi_.connecting)
        wifi_.cancel();
      else
        wifi_.scan();
    } else
      selectedNetwork_ = networks_[selected_ - 1].name;
    selected_ = 0;
    wifiMenu();
    return;
  }
  auto name = selectedNetwork_;
  bool locked = true;
  for (const auto& ap : networks_)
    if (ap.name == name)
      locked = ap.locked;
  if (selected_ == 2) {
    choose("Forget this network?", name, {"Cancel", "Forget network"}, 0, [this, name](int action) {
      if (!action)
        return;
      wifi_.forget(name);
      selectedNetwork_.clear();
      selected_ = 0;
      wifiMenu();
    });
    return;
  }
  if (!selected_ && wifi_.known(name))
    wifi_.reconnect(name);
  else if (!locked)
    wifi_.connect(name, "");
  else {
    ask(
        "Network password", "",
        [this, name](const std::string& password) {
          wifi_.connect(name, password);
          selectedNetwork_.clear();
          selected_ = 0;
          wifiMenu();
        },
        true, false, "Connect");
    passwordPrompt_ = true;
    return;
  }
  selectedNetwork_.clear();
  selected_ = 0;
  wifiMenu();
}
void System::settings() {
  items_ = {label("Text size") + "     " + std::to_string(editor_.scale * 24) + " px",
            "Set date and time",
            preference("pin").empty() ? "Set PIN" : "Change PIN",
            "Lock now",
            "Remove PIN",
            "First-time setup",
            "Device info",
            "Wi-Fi",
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
void System::changeSize() {
  int next = editor_.scale % 3 + 1;
  if (setPreference("textScale", std::to_string(next)))
    editor_.scale = next;
  else
    info("Could not save text size");
}
std::string System::positionKey() const {
  return "at" + sha256(path_).substr(0, 12);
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
  editor_.markdown = suffix(lower(path), ".md") || suffix(lower(path), ".markdown");
  editor_.open(std::move(text));
  if (editor_.markdown)
    editor_.jump(strtoul(preference(positionKey().c_str()).c_str(), nullptr, 10));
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
  if (encoding == Encoding::Invalid) {
    auto reason = message_;
    nameDocument(exitAfter, path);
    info(reason);
    return;
  }
  auto content = editor_.fileContent();
  if (encoding == Encoding::Bom && content.compare(0, 3, "\xef\xbb\xbf") != 0)
    content.insert(0, "\xef\xbb\xbf");
  if (content.size() > 1024 * 1024 || !volume_.write(path, content)) {
    nameDocument(exitAfter, path);
    info("Could not save " + path);
    return;
  }
  editor_.modified = false;
  path_ = path;
  editor_.markdown = suffix(lower(path), ".md") || suffix(lower(path), ".markdown");
  if (editor_.markdown)
    setPreference(positionKey().c_str(), std::to_string(editor_.position()));
  if (exitAfter)
    go(Page::Home);
  info("Saved " + path);
}
void System::saveFile(bool exitAfter) {
  if (!path_.empty()) {
    writeDocument(path_, exitAfter);
    return;
  }
  std::string name = "/note.md";
  // Stop on any stat error. A storage failure must still let the user edit the name.
  struct stat st;
  for (unsigned n = 2; stat(volume_.resolve(name).c_str(), &st) == 0; ++n)
    name = "/note-" + std::to_string(n) + ".md";
  nameDocument(exitAfter, name);
}
void System::nameDocument(bool exitAfter, std::string name) {
  ask(
      "Save document as", std::move(name),
      [this, exitAfter](const std::string& value) {
        auto path = value.empty() || value.front() == '/' ? value : "/" + value;
        auto leaf = path.substr(path.rfind('/') + 1);
        if (leaf.empty() || leaf.back() == '.' || leaf.back() == ' ' ||
            path.find_first_of("<>\"|?*") != path.npos || volume_.resolve(path).empty()) {
          nameDocument(exitAfter, value);
          info("Enter a valid file name");
          return;
        }
        if (leaf.find('.') == leaf.npos && missing(volume_, path))
          path += ".md";
        auto encoding = documentEncoding(path);
        if (encoding == Encoding::Invalid) {
          auto reason = message_;
          nameDocument(exitAfter, value);
          info(reason);
        } else if (encoding == Encoding::New) {
          writeDocument(path, exitAfter);
        } else {
          choose("Replace existing document?", path, {"Change name", "Replace"}, 0,
                 [this, path, exitAfter](int action) {
                   if (action == 1)
                     writeDocument(path, exitAfter);
                   else
                     nameDocument(exitAfter, path);
                 });
        }
      },
      false, true, "Save");
  fieldSelected_ = !input_.empty();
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
  if (task)
    selectTaskField(0);
  else
    recordField(0);
}
void System::selectTaskField(int index) {
  taskField_ = index;
  ask(
      TaskLabels[index], recordFields_[index],
      [this, index](const std::string& value) {
        recordFields_[index] = value;
        if (index == 2)
          saveTask();
        else
          selectTaskField(index + 1);
      },
      false, index == 0, "Save");
}
void System::saveTask() {
  time_t date;
  const auto& name = recordFields_[0];
  const auto& priority = recordFields_[2];
  int invalid = -1;
  if (name.empty() || name.find('|') != name.npos)
    invalid = 0;
  else if (!validDate(recordFields_[1], date))
    invalid = 1;
  else if (priority.size() != 1 || priority[0] < '0' || priority[0] > '9')
    invalid = 2;
  if (invalid >= 0) {
    selectTaskField(invalid);
    info("Check the value and try again");
    return;
  }
  taskField_ = -1;
  closeDialog();
  writeRecord();
}
void System::recordField(size_t index) {
  static const char* const eventLabels[] = {"Event name",
                                            "Start date (YYYY-MM-DD)",
                                            "Start time (HH:MM)",
                                            "Duration in minutes",
                                            "Repeat (NO, DAILY, WEEKLY, MONTHLY or YEARLY rule)",
                                            "Event notes"};
  if (index < 6) {
    ask(
        eventLabels[index], recordFields_[index],
        [this, index](const auto& value) {
          time_t date;
          int hour = 0, minute = 0;
          bool valid = value.find('|') == value.npos && (index != 0 || !value.empty());
          if (index == 1)
            valid = valid && validDate(value, date);
          if (index == 2)
            valid = value.size() == 5 && value[2] == ':' &&
                    value.find_first_not_of("0123456789:") == value.npos &&
                    sscanf(value.c_str(), "%2d:%2d", &hour, &minute) == 2 && hour < 24 &&
                    minute < 60;
          if (index == 3)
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
        false, index == 0 || index == 5, index == 5 ? "Save" : "Next");
    return;
  }
  writeRecord();
}
void System::writeRecord() {
  const bool task = page_ == Page::Tasks;
  auto failed = [&](const char* reason) {
    if (task)
      selectTaskField(0);
    else
      recordField(5);
    info(reason);
  };
  std::string record;
  for (size_t i = 0; i < recordFields_.size(); ++i) {
    if (i)
      record += '|';
    record += i == 1 ? compactDate(recordFields_[i]) : recordFields_[i];
  }
  auto file = task ? "/sys/tasks.txt" : "/sys/events.txt";
  std::string data;
  if (!volume_.read(file, data) && !missing(volume_, file)) {
    failed("Could not read entries");
    return;
  }
  auto rows = split(data, '\n');
  auto match = std::find(rows.begin(), rows.end(), originalRecord_);
  if (originalRecord_.empty())
    rows.push_back(record);
  else if (match != rows.end())
    *match = record;
  else {
    failed("Entry has changed");
    return;
  }
  if (!volume_.write(file, join(rows))) {
    failed("Could not save entry");
    return;
  }
  info("Entry saved");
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
    items_.push_back(label("Example: Hello"));
    items_.push_back(label("Example: Chinese note"));
  }
  selected_ = 0;
}
void System::launch(int slot) {
  if (apps_.launch(slot, message_)) {
    appRefresh = true;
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
      {"chat", Page::USB},      {"4", Page::USB},         {"wifi", Page::Wifi},
      {"set", Page::Settings},  {"5", Page::Settings},    {"task", Page::Tasks},
      {"6", Page::Tasks},       {"cal", Page::Calendar},  {"7", Page::Calendar},
      {"journ", Page::Journal}, {"8", Page::Journal},     {"dict", Page::Lexicon},
      {"9", Page::Lexicon},     {"term", Page::Terminal}, {"ssh", Page::Terminal},
      {"0", Page::Terminal},    {"app", Page::Loader},    {"loader", Page::Loader},
      {"home", Page::Home},     {"setup", Page::Setup}};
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
      if (selected_ < HomeCount)
        go(HomeApps[selected_]);
      else
        launch(selected_ - HomeCount + 1);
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
      if (selected_ == 0) {
        auto stem = "/journal/" + formatDate(clockNow(), "%Y%m%d");
        openFile(stem + (missing(volume_, stem + ".txt") ? ".md" : ".txt"), true);
      } else if (!entries_[selected_ - 1].directory)
        openFile(child(directory_, entries_[selected_ - 1].name));
      break;
    case Page::Wifi:
      wifiActivate();
      break;
    case Page::Settings:
      switch (selected_) {
        case 0: {
          changeSize();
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
          go(Page::USB);
          break;
        case 7:
          go(Page::Wifi);
          break;
        case 8:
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
          choose("Remove installed app?", apps_.name(slot_), {"Cancel", "Remove"}, 0,
                 [this](int action) {
                   if (!action)
                     return;
                   info(apps_.uninstall(slot_) ? "App removed" : "Slot is empty");
                   loaderView_ = LoaderView::Slots;
                   loader();
                 });
      } else {
        if (selected_ >= int(items_.size()) - 2)
          apps_.installBytes(slot_, bundledExample(selected_ == int(items_.size()) - 1), message_);
        else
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
  int count = page_ == Page::Home ? HomeCount + 4
                                  : int(browsingOutline_ ? headings_.size() : items_.size());
  if (!count)
    return;
  int step = 1;
  if (k == PM_PAGE_UP || k == PM_PAGE_DOWN)
    step = visibleItems();
  if (page_ == Page::Home && (k == PM_UP || k == PM_DOWN))
    step = HomeColumns;
  if (k == PM_UP || k == PM_LEFT || k == PM_PAGE_UP)
    selected_ = std::max(0, selected_ - step);
  if (k == PM_DOWN || k == PM_RIGHT || k == PM_PAGE_DOWN)
    selected_ = std::min(count - 1, selected_ + step);
  if (k == PM_HOME)
    selected_ = 0;
  if (k == PM_END)
    selected_ = count - 1;
}
bool System::commandFocus() const {
  return !choice_ && !submit_ && !script_.running() &&
         (page_ == Page::Home || page_ == Page::Terminal);
}
bool System::acceptsPinyin() const {
  if (choice_)
    return false;
  if (submit_)
    return dialogFocus_ < 0 && composePrompt_;
  if (browsingOutline_)
    return false;
  return commandFocus() || page_ == Page::Text || (page_ == Page::External && apps_.textFocused());
}
void System::commitText(std::string_view text) {
  lastInputMs_ = radioMillis();
  if (choice_ || (submit_ && dialogFocus_ >= 0) || browsingOutline_ || text.empty() ||
      !utf8::valid(text))
    return;
  dirty = true;
  pinyin_.reset();
  if (submit_) {
    if (secret_ && !passwordPrompt_ && text.find_first_not_of("0123456789") != text.npos)
      return;
    size_t limit = passwordPrompt_ ? 64 : secret_ ? 8 : 512;
    if (text.find_first_of("\r\n") != text.npos)
      return;
    if ((fieldSelected_ ? 0 : input_.size()) + text.size() > limit) {
      info("Input is too long");
      return;
    }
    if (fieldSelected_) {
      input_.clear();
      caret_ = 0;
      fieldSelected_ = false;
    }
    input_.insert(caret_, text);
    caret_ += text.size();
  } else if (page_ == Page::External) {
    if (apps_.textFocused() && !apps_.event(PM_FOLD_TEXT, 0, text))
      go(Page::Home);
  } else if (page_ == Page::Text) {
    if (!editor_.insert(text) && editor_.error())
      info(editor_.error());
    else
      message_.clear();
  } else if (page_ == Page::Home || page_ == Page::Terminal) {
    if (command_.size() + text.size() <= 256)
      command_.append(text);
  }
}
// A field is focus -1. Its primary action is also available directly with Enter.
bool System::dialogNavigation(int key) {
  if (!choice_ && !submit_)
    return false;
  if (key == PM_TAB || key == PM_DOWN || key == PM_UP ||
      (dialogFocus_ >= 0 && (key == PM_LEFT || key == PM_RIGHT))) {
    // Field stops precede the buttons. Tasks keep all three fields on the same page.
    int fields = choice_ ? 0 : taskField_ >= 0 ? 3 : 1;
    int stop = dialogFocus_ >= 0 ? fields + dialogFocus_ : std::max(0, taskField_);
    int count = fields + int(actions_.size());
    int step = key == PM_UP || key == PM_LEFT ? -1 : 1;
    stop = (stop + step + count) % count;
    if (taskField_ >= 0) {
      recordFields_[taskField_] = input_;
      if (stop < fields)
        selectTaskField(stop);
    }
    dialogFocus_ = stop < fields ? -1 : stop - fields;
    return true;
  }
  if (choice_) {
    if (key == PM_ENTER || key == PM_ESCAPE) {
      int index = key == PM_ESCAPE ? cancelIndex_ : dialogFocus_;
      auto action = std::move(choice_);
      closeDialog();
      action(index);
    }
    return true;
  }
  if (taskField_ >= 0 && (key == PM_SAVE || (key == PM_ENTER && dialogFocus_ == 0))) {
    recordFields_[taskField_] = input_;
    saveTask();
    return true;
  }
  if ((key == PM_ENTER && dialogFocus_ == 1) || (key == PM_ESCAPE && !locked_)) {
    taskField_ = -1;
    closeDialog();
    message_.clear();
    return true;
  }
  return dialogFocus_ >= 0 && key != PM_ENTER && key != PM_SAVE;
}
void System::key(int k) {
  lastInputMs_ = radioMillis();
  if (!k)
    return;
  dirty = true;
  if (k == PM_REFRESH) {
    refresh = true;
    return;
  }
  if (browsingOutline_) {
    if (k == PM_ENTER && selected_ < int(headings_.size()))
      editor_.jump(headings_[selected_]);
    if (k == PM_ENTER || k == PM_ESCAPE || k == PM_OUTLINE) {
      browsingOutline_ = false;
      retainedEditor_ = false;
    } else
      menuKey(k);
    return;
  }
  const bool saveAction = submit_ ? actions_.front() == "Save" : page_ == Page::Text;
  if (!pinyin_.spelling().empty() && ((saveAction && k == PM_SAVE) || (submit_ && k == PM_TAB))) {
    auto word = pinyin_.candidate(pinyin_.first());
    size_t bytes = word.empty() ? pinyin_.spelling().size() : word.size();
    if (submit_ && (fieldSelected_ ? 0 : input_.size()) + bytes > 512) {
      info("Input is too long");
      return;
    }
    std::string pending;
    pinyin_.key(word.empty() ? int(PM_ENTER) : int(' '), pending);
    commitText(pending);
    if (!submit_ && editor_.error())
      return;
  }
  if (pinyin_.spelling().empty() && dialogNavigation(k))
    return;
  if (acceptsPinyin()) {
    if (k == PM_IME_TOGGLE) {
      pinyin_.reset();
      if (commandFocus())
        commandIme_ = !commandIme_;
      else {
        imeEnabled_ = !imeEnabled_;
        setPreference("inputMode", imeEnabled_ ? "zh" : "en");
      }
      return;
    }
    std::string commit;
    if (imeEnabled() && pinyin_.key(k, commit)) {
      if (!commit.empty())
        commitText(commit);
      return;
    }
    if (!pinyin_.spelling().empty())
      return;
    if (k >= 32 && k <= 126) {
      if (imeEnabled() && !commandFocus() && !submit_ &&
          !(page_ == Page::Text && editor_.markdown)) {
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
    if (k == PM_ENTER || (k == PM_SAVE && saveAction)) {
      if (passwordPrompt_ &&
          (input_.size() < 8 ||
           (input_.size() == 64 &&
            input_.find_first_not_of("0123456789abcdefABCDEF") != input_.npos))) {
        dialogFocus_ = -1;
        info("Invalid network password");
        return;
      }
      auto fn = std::move(submit_);
      auto value = std::move(input_);
      closeDialog();
      message_.clear();
      fn(value);
      return;
    }
    if (k == PM_SELECT_ALL) {
      fieldSelected_ = !input_.empty();
      return;
    }
    if (fieldSelected_ && (k == PM_DELETE || k == PM_BACKSPACE || k == PM_LEFT || k == PM_RIGHT)) {
      if (k == PM_DELETE || k == PM_BACKSPACE)
        input_.clear();
      caret_ = k == PM_RIGHT ? input_.size() : 0;
      fieldSelected_ = false;
      return;
    }
    if (k == PM_HOME || k == PM_END)
      fieldSelected_ = false;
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
    else if (k >= 32 && k <= 126 && input_.size() < (passwordPrompt_ ? 64u : secret_ ? 8u : 512u))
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
  if (page_ == Page::Text && k == PM_ESCAPE && editor_.selecting()) {
    editor_.key(k);
    message_.clear();
    return;
  }
  if (k == PM_ESCAPE) {
    if (page_ == Page::Setup && preference("onboarded") != "1")
      return;
    if (page_ == Page::Text && editor_.modified) {
      choose("Save changes?", path_.empty() ? label("Untitled") : path_,
             {"Save & close", "Keep editing", "Discard"}, 1, [this](int action) {
               if (action == 0)
                 saveFile(true);
               if (action == 2)
                 go(Page::Home);
             });
      return;
    }
    if (page_ == Page::Loader && loaderView_ != LoaderView::Slots) {
      loaderView_ = loaderView_ == LoaderView::Packages ? LoaderView::Actions : LoaderView::Slots;
      loader();
      return;
    }
    if (page_ == Page::Wifi && !selectedNetwork_.empty()) {
      selectedNetwork_.clear();
      selected_ = 0;
      wifiMenu();
      return;
    }
    if (page_ == Page::USB || page_ == Page::Wifi) {
      bool wifi = page_ == Page::Wifi;
      go(Page::Settings);
      selected_ = wifi ? 7 : 6;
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
    if (k == PM_SIZE)
      changeSize();
    else if (k == PM_FIND)
      ask(
          "Find text", "",
          [this](const std::string& s) {
            if (!editor_.find(s))
              info("No matches");
          },
          false, true);
    else if (k == PM_OUTLINE) {
      headings_ = editor_.outline();
      if (headings_.empty()) {
        info("No headings");
        return;
      }
      selected_ = 0;
      items_.clear();
      browsingOutline_ = true;
    } else if (k == PM_SAVE)
      saveFile(false);
    else if (!editor_.key(k) && editor_.error())
      info(editor_.error());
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
      choose("Delete selected file?", file, {"Cancel", "Delete"}, 0, [this, file](int action) {
        if (!action)
          return;
        if (!volume_.remove(file))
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
      auto modify = [this, entry, file, k](int action) {
        if (!action)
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
        choose("Delete selected entry?", entry.substr(0, entry.find('|')), {"Cancel", "Delete"}, 0,
               modify);
      else
        modify(1);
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
  auto date = label(formatDate(clockNow(), "%a")) + formatDate(clockNow(), "  %Y-%m-%d   %H:%M");
  int dateX = Width - 56 - Canvas::measure(date, PM_FONT_UI32);
  canvas_.text(56, 92, shorten(label(title), dateX - 80, 2), 2);
  canvas_.text(dateX, 88, date, PM_FONT_UI32);
  canvas_.rect(56, 120, Width - 112, 3);
}
std::string System::inputModeTag() const {
  return "Ctrl-G  " + label(imeEnabled() ? "Pinyin" : "Latin");
}
int System::footerTextWidth() const {
  return Width - 112 - (acceptsPinyin() ? Canvas::measure(inputModeTag(), PM_FONT_UI32) + 24 : 0);
}
void System::footer(std::string_view hint) {
  canvas_.rect(56, ImeBar::StatusTop, Width - 112, 2);
  canvas_.text(56, Height - 22,
               shorten(message_.empty() ? label(hint) : label(message_), footerTextWidth(), PM_FONT_UI32),
               PM_FONT_UI32);
}
int System::listTop() const {
  if (page_ == Page::Calendar)
    return 660;
  if (page_ == Page::Setup)
    return 326;
  if (page_ == Page::Files || page_ == Page::Wifi)
    return 252;
  return 208;
}
int System::listPitch() const {
  if (page_ == Page::Tasks)
    return editor_.scale >= 2 ? 126 : 80;
  return editor_.scale >= 2 ? 80 : 56;
}
int System::visibleItems() const {
  return std::max(1, (ListBottom - listTop()) / listPitch());
}
void System::listPaint() {
  int top = listTop(), pitch = listPitch(), scale = std::min(2, editor_.scale);
  int count = visibleItems();
  int start = selected_ / count * count;
  int total = browsingOutline_ ? int(headings_.size()) : int(items_.size());
  for (int i = start; i < total && i < start + count; ++i) {
    int y = top + (i - start) * pitch;
    if (selected_ == i)
      canvas_.rect(52, y - 22 * scale, 6, 26 * scale);
    if (browsingOutline_) {
      auto pos = headings_[i];
      unsigned level;
      auto title = editor_.headingTitle(pos, level);
      int inset = (level - 1) * 18;
      canvas_.text(76 + inset, y, shorten(title, (Width - 160 - inset) / scale), scale);
      continue;
    }
    if (page_ == Page::Tasks) {
      const auto fields = split(entries_[i].name, '|');
      if (fields.size() < 4)
        continue;
      canvas_.rect(76, y - 24, 26, 26);
      canvas_.rect(79, y - 21, 20, 20, false);
      if (fields[3] == "1")
        canvas_.rect(84, y - 16, 10, 10);
      auto date = fields[1];
      if (date.size() == 8)
        date.insert(6, "-").insert(4, "-");
      int right = Width - 76 - Canvas::measure(date, PM_FONT_UI32);
      canvas_.text(right, y, date, PM_FONT_UI32);
      std::string_view name = fields[0];
      size_t used = 0;
      int width = 0;
      while (used < name.size()) {
        size_t next = used;
        uint32_t cp;
        utf8::take(name, next, cp);
        width += Canvas::advance(cp, scale);
        if (width > right - 148)
          break;
        used = next;
      }
      canvas_.text(120, y, name.substr(0, used), scale);
      if (used < name.size())
        canvas_.text(120, y + 32 * scale,
                     shorten(std::string(name.substr(used)), (Width - 220) / scale), scale);
      continue;
    }
    canvas_.text(76, y,
                 shorten((page_ == Page::Settings || page_ == Page::Setup ||
                          (page_ == Page::Loader && loaderView_ == LoaderView::Actions))
                             ? label(items_[i])
                             : items_[i],
                         (Width - 160) / scale),
                 scale);
  }
}
static int paragraph(Canvas& canvas, int x, int y, int width, std::string_view s,
                     int scale = PM_FONT_UI32) {
  int used = 0;
  size_t first = 0, pos = 0;
  while (pos < s.size()) {
    auto start = pos;
    uint32_t cp;
    utf8::take(s, pos, cp);
    int advance = Canvas::advance(cp, scale);
    if (used + advance > width) {
      canvas.text(x, y, s.substr(first, start - first), scale);
      y += scale == 2 ? 62 : 46;
      first = start;
      used = 0;
    }
    used += advance;
  }
  canvas.text(x, y, s.substr(first), scale);
  return y;
}
static void outlineBox(Canvas& c, int x, int y, int w, int h, int stroke) {
  c.rect(x, y, w, stroke);
  c.rect(x, y + h - stroke, w, stroke);
  c.rect(x, y, stroke, h);
  c.rect(x + w - stroke, y, stroke, h);
}
void System::paintDialog(int bottom) {
  constexpr int width = 1096, left = (Width - width) / 2, inset = 50;
  constexpr int x = left + inset, inner = width - 2 * inset;
  const auto title = label(prompt_);
  const int height = (submit_ ? 326 : 298) + (Canvas::measure(title, 2) > inner ? 62 : 0);
  const int top = std::min((132 + ImeBar::StatusTop - height) / 2, bottom - height - 14);
  canvas_.rect(left - 8, top - 8, width + 16, height + 16, false);
  outlineBox(canvas_, left, top, width, height, 3);
  int y = paragraph(canvas_, x, top + 78, inner, title, 2);
  if (submit_) {
    std::string value = input_;
    size_t caret = caret_;
    if (secret_) {
      value.clear();
      caret = 0;
      for (size_t pos = 0; pos < input_.size(); pos = utf8::next(input_, pos)) {
        value.push_back('*');
        if (pos < caret_)
          ++caret;
      }
    }
    int fieldY = y + 24;
    outlineBox(canvas_, x, fieldY, inner, 82, dialogFocus_ < 0 ? 3 : 1);
    if (dialogFocus_ < 0 && !fieldSelected_) {
      paintCaretText(canvas_, x + 18, fieldY + 58, value, caret, 2, inner - 36);
    } else {
      auto visible = shorten(value, inner - 36, 2);
      bool selected = fieldSelected_ && dialogFocus_ < 0;
      if (selected)
        canvas_.rect(x + 14, fieldY + 10, Canvas::measure(visible, 2) + 8, 62);
      canvas_.text(x + 18, fieldY + 58, visible, 2, !selected);
    }
  } else {
    canvas_.text(x, y + 64, shorten(detail_, inner, PM_FONT_UI32), PM_FONT_UI32);
  }
  paintActions(x, top + height - 112, inner);
}
void System::paintActions(int x, int buttonY, int inner) {
  const int count = int(actions_.size());
  const int gap = 18;
  const int buttonWidth = (inner - gap * (count - 1)) / count;
  for (int i = 0; i < count; ++i) {
    int bx = x + i * (buttonWidth + gap);
    bool focused = dialogFocus_ == i;
    if (focused)
      canvas_.rect(bx, buttonY, buttonWidth, 78);
    else
      outlineBox(canvas_, bx, buttonY, buttonWidth, 78, 2);
    auto name = label(actions_[i]);
    int scale = Canvas::measure(name, 2) <= buttonWidth - 24 ? 2 : PM_FONT_UI32;
    int tx = bx + (buttonWidth - Canvas::measure(name, scale)) / 2;
    canvas_.text(tx, buttonY + (scale == 2 ? 56 : 51), name, scale, !focused);
  }
}
void System::paintTaskForm(int bottom) {
  const int pitch = std::min(214, (bottom - 213 - 232) / 2);
  canvas_.rect(0, 132, Width, Height - 270, false);
  for (int i = 0; i < 3; ++i) {
    const int y = 213 + pitch * i;
    bool focus = taskField_ == i && dialogFocus_ < 0;
    canvas_.text(78, y, label(TaskLabels[i]), PM_FONT_UI32);
    const auto& value = taskField_ == i ? input_ : recordFields_[i];
    if (focus) {
      canvas_.rect(52, y - 28, 6, 144);
      if (fieldSelected_) {
        auto visible = shorten(value, Width - 160, 2);
        canvas_.rect(76, y + 32, Canvas::measure(visible, 2) + 6, 62);
        canvas_.text(78, y + 83, visible, 2, false);
      } else {
        paintCaretText(canvas_, 78, y + 83, value, caret_, 2, Width - 160);
      }
    } else {
      canvas_.text(78, y + 83, shorten(value, (Width - 160) / 2), 2);
    }
    canvas_.rect(76, y + 112, Width - 152, focus ? 3 : 1);
  }
  paintActions(76, bottom - 94, Width - 152);
}
void System::paint(bool force) {
  if (!dirty && !force)
    return;
  dirty = false;
  appRefresh = false;
  const bool editorPage =
      page_ == Page::Text && !browsingOutline_ && !submit_ && !choice_ && !script_.frame();
  const bool reuse = editorPage && retainedEditor_ && !force;
  retainedEditor_ = editorPage;
  changedRows_.fill(!reuse);
  if (!reuse)
    canvas_.clear();
  const ImeBar bar(pinyin_, editor_.scale);
  const bool changedBar = paintedBarTop_ != bar.top();
  if (reuse && changedBar) {
    int from = std::min(paintedBarTop_, bar.top());
    canvas_.rect(0, from, Width, ImeBar::StatusTop - from, false);
    std::fill(changedRows_.begin() + from, changedRows_.begin() + ImeBar::StatusTop, true);
  }
  paintedBarTop_ = bar.top();
  if (page_ == Page::External) {
    if (!apps_.event(PM_FOLD_PAINT)) {
      go(Page::Home);
      paint();
    } else if (apps_.textFocused()) {
      paintInputMode();
      if (!pinyin_.spelling().empty())
        bar.paint(canvas_, chinese_);
    } else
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
    heading(browsingOutline_                          ? "Outline"
            : page_ == Page::Home                     ? "PocketMage"
            : page_ == Page::Text && editor_.markdown ? "Markdown"
                                                      : pageName());
    paintedMinute_ = minute;
  }
  std::string hint = "Arrows to navigate   /   Enter to select   /   Esc for Home";
  const int commandY = std::min(Height - 162, bar.top() - 14);
  switch (page_) {
    case Page::Home: {
      int pitch = (Width - 112) / HomeColumns;
      for (int i = 0; i < HomeCount + 4; ++i) {
        int x = 56 + i % HomeColumns * pitch, y = 154 + (i / HomeColumns) * ((Height - 328) / 4);
        if (commandY < Height - 162 && y + 162 > commandY - 30) continue;
        auto name = i < HomeCount ? label(Titles[int(HomeApps[i])]) : apps_.name(i - HomeCount + 1);
        if (name.empty())
          name = label("Slot") + " " + char('A' + i - HomeCount);
        if (selected_ == i)
          canvas_.rect(x, y + 12, 6, 148);
        if (i < HomeCount)
          icon(canvas_, Icons[i], x + 26, y + 25, 2);
        else {
          auto data = apps_.icon(i - HomeCount + 1);
          if (data.size() == 200)
            icon(canvas_, (const unsigned char*)data.data(), x + 26, y + 25, 2);
          else
            canvas_.text(x + 26, y + 90, std::string(1, char('A' + i - HomeCount)), 2);
        }
        canvas_.text(x + 18, y + 150, shorten(name, (pitch - 32) / 2), 2);
      }
      canvas_.text(56, commandY, ">", 2);
      paintCaretText(canvas_, 104, commandY, command_, command_.size(), 2, Width - 160);
      hint = "Type a command or choose an application";
      break;
    }
    case Page::Text:
      if (browsingOutline_) {
        listPaint();
        break;
      }
      editor_.paint(canvas_, reuse ? &changedRows_ : nullptr, editorPage ? bar.top() : ImeBar::IdleTop,
                    editorPage);
      if (editor_.marking()) {
        hint = label("Mark set: move to select");
      } else {
        auto tools =
            label("Esc close  /  Ctrl-S save  /  Ctrl-L size  /  Ctrl-O outline  /  Ctrl-F find");
        auto suffix = std::string(editor_.modified ? " *     " : "     ") + tools;
        auto name = path_.empty() ? label("Untitled") : path_.substr(path_.rfind('/') + 1);
        hint = shorten(name, footerTextWidth() - Canvas::measure(suffix, PM_FONT_UI32), PM_FONT_UI32) + suffix;
      }
      break;
    case Page::Setup:
      if (setupStep_ == 0)
        canvas_.text(56, 200, "PocketMage Fold     /     " FOLD_PANEL_NAME, 2);
      if (setupStep_ == 1)
        canvas_.text(56, 200, label("Clock") + "     " + formatDate(clockNow(), "%Y-%m-%d %H:%M"), PM_FONT_UI32);
      if (setupStep_ == 2)
        paragraph(canvas_, 56, 200, Width - 112,
                  label("Use the arrow keys to move, Enter to choose and Esc to go back."));
      listPaint();
      break;
    case Page::Files:
      canvas_.text(56, 175, shorten(directory_, Width - 112, PM_FONT_UI32), PM_FONT_UI32);
      listPaint();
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
          canvas_.text(70 + i * ((Width - 148) / 7), 260, label(days[i]), PM_FONT_UI32);
        for (int d = 1; d <= 31; ++d) {
          time_t date = first + (d - 1) * 86400;
          struct tm q {};
          gmtime_r(&date, &q);
          if (q.tm_mon != month)
            break;
          int cell = t.tm_wday + d - 1, x = 70 + cell % 7 * ((Width - 148) / 7), y = 320 + cell / 7 * 50;
          if (d == day)
            canvas_.rect(x - 12, y - 31, 70, 43);
          canvas_.text(x, y, std::to_string(d), PM_FONT_UI32, d != day);
        }
      }
      listPaint();
      hint = "Left/right day   /   G date   /   N new event   /   Enter edit   /   Delete remove";
      break;
    }
    case Page::Wifi: {
      const auto status = wifi_.scanning ? label("Scanning") : label(wifi_.status);
      canvas_.text(56, 173,
                   shorten(selectedNetwork_.empty() ? status + "  " + wifi_.target + "  " + wifi_.ip
                                                    : selectedNetwork_,
                           Width - 112, PM_FONT_UI32), PM_FONT_UI32);
      listPaint();
      hint = "Esc for Settings";
      break;
    }
    case Page::USB:
      paragraph(canvas_, 56, 210, Width - 112,
                label("USB mass storage is unavailable on this board. The USB connector provides "
                      "serial keyboard input."));
      paragraph(canvas_, 56, 310, Width - 112,
                label("Mesh radio is unavailable. No peers connected."));
      hint = "Esc for Settings";
      break;
    case Page::Lock:
      break;
    case Page::Terminal: {
      auto rows = split(termOutput_, '\n');
      int y = 176;
      const auto visible = size_t((commandY - y - 62) / 48 + 1);
      size_t first = rows.size() > visible ? rows.size() - visible : 0;
      for (size_t i = first; i < rows.size(); ++i) {
        canvas_.text(56, y, shorten(rows[i], Width - 112, PM_FONT_UI32), PM_FONT_UI32);
        y += 48;
      }
      canvas_.text(56, commandY, ">", 2);
      paintCaretText(canvas_, 104, commandY, command_, command_.size(), 2, Width - 160);
      hint = "Type help for commands   /   Esc for Home";
      break;
    }
    case Page::Loader:
      listPaint();
      hint = "Enter to select   /   Esc back";
      break;
    case Page::Lexicon:
      if (readingDefinition_) {
        definition_.paint(canvas_, nullptr, ImeBar::IdleTop, false);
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
  if (taskField_ >= 0) {
    paintTaskForm(bar.top());
    hint = "Tab / arrows: field     Ctrl-S: save     Esc: cancel";
  } else if (submit_ || choice_) {
    paintDialog(pinyin_.spelling().empty() ? ImeBar::StatusTop : bar.top());
    hint = choice_   ? "Arrows choose   /   Enter confirm   /   Esc back"
           : locked_ ? "Enter to unlock"
                     : "Tab select   /   Enter confirm   /   Esc back";
  }
  const std::string& footerText = message_.empty() ? hint : message_;
  if (!reuse || paintedFooter_ != footerText || paintedImeEnabled_ != imeEnabled()) {
    if (reuse) {
      canvas_.rect(0, ImeBar::StatusTop, Width, Height - ImeBar::StatusTop, false);
      std::fill(changedRows_.begin() + ImeBar::StatusTop, changedRows_.end(), true);
    }
    footer(hint);
    if (acceptsPinyin())
      paintInputMode();
  }
  if (!pinyin_.spelling().empty() && acceptsPinyin() &&
      (!reuse || changedBar || paintedImeRevision_ != pinyin_.revision())) {
    bar.paint(canvas_, chinese_);
    if (reuse)
      std::fill(changedRows_.begin() + bar.top(), changedRows_.begin() + ImeBar::StatusTop, true);
  }
  if (editorPage) {
    paintedFooter_ = footerText;
    paintedImeEnabled_ = imeEnabled();
    paintedImeRevision_ = pinyin_.revision();
  }
}
void System::paintInputMode() {
  auto tag = inputModeTag();
  int x = Width - 56 - Canvas::measure(tag, PM_FONT_UI32);
  canvas_.rect(x - 10, Height - 70, Width - x, 62, false);
  canvas_.text(x, Height - 22, tag, PM_FONT_UI32);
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
  const auto now = radioMillis();
  pinyin_.serviceLearning(now, now - lastInputMs_ >= 750);
  unsigned revision = wifi_.revision;
  wifi_.tick();
  if (wifi_.revision != revision && page_ == Page::Wifi) {
    wifiMenu();
    dirty = true;
  }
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
    if (!acceptsPinyin() && !submit_)
      dirty = true;
  }
}
}
