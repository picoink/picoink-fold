#pragma once
#include <ctime>
#include <functional>

#include "apps.h"
#include "editor.h"
#include "pinyin.h"
#include "script.h"
#include "wifi.h"
namespace fold {
enum class Page {
  Home,
  Text,
  Files,
  USB,
  Wifi,
  Settings,
  Tasks,
  Calendar,
  Journal,
  Lexicon,
  Terminal,
  Loader,
  Setup,
  Lock,
  External
};
class System {
 public:
  System(Store& volume, Module& module);
  void key(int key);
  void commitText(std::string_view text);
  bool chinese() const {
    return chinese_;
  }
  bool imeEnabled() const {
    return commandFocus() ? commandIme_ : imeEnabled_;
  }
  const std::string& wifiStatus() const {
    return wifi_.status;
  }
  const std::string& wifiIp() const {
    return wifi_.ip;
  }
  int selection() const {
    return selected_;
  }
  int textScale() const {
    return editor_.scale;
  }
  const Pinyin& ime() const {
    return pinyin_;
  }
  bool writingSurface() const {
    return (acceptsPinyin() && !commandFocus()) || !pinyin_.spelling().empty();
  }
  void paint(bool force = false);
  const ScreenRows& changedRows() const {
    return changedRows_;
  }
  void tick();
  const Canvas& screen() const {
    return canvas_;
  }
  const char* pageName() const;
  std::string dialog() const {
    return prompt_;
  }
  int dialogFocus() const {
    return dialogFocus_;
  }
  const std::vector<std::string>& dialogActions() const {
    return actions_;
  }
  std::string status() const {
    return message_;
  }
  bool dirty = true, refresh = true, appRefresh = false;

 private:
  using Submit = std::function<void(const std::string&)>;
  Store& volume_;
  Canvas canvas_;
  Apps apps_;
  Pinyin pinyin_;
  uint64_t lastInputMs_ = 0;
  bool chinese_ = true, imeEnabled_ = true, composePrompt_ = false;
  bool acceptsPinyin() const;
  bool commandFocus() const;
  Wifi wifi_;
  bool passwordPrompt_ = false;
  std::vector<AccessPoint> networks_;
  std::string selectedNetwork_;
  void wifiMenu();
  void wifiActivate();
  bool commandIme_ = false;
  int taskField_ = -1;
  void selectTaskField(int index);
  void saveTask();
  void paintTaskForm(int bottom);
  int listTop() const;
  int listPitch() const;
  int visibleItems() const;
  bool browsingOutline_ = false;
  std::vector<uint32_t> headings_;
  void changeSize();
  std::string positionKey() const;
  std::string label(std::string_view text) const;
  std::string inputModeTag() const;
  int footerTextWidth() const;
  void paintInputMode();
  int paintedBarTop_ = Height;
  Page page_ = Page::Home;
  Editor editor_;
  ScreenRows changedRows_{};
  bool retainedEditor_ = false, paintedImeEnabled_ = false;
  unsigned paintedImeRevision_ = 0;
  time_t paintedMinute_ = -1;
  std::string paintedFooter_;
  Script script_;
  std::string directory_ = "/", path_, input_, prompt_, message_, clockDate_, command_, termOutput_;
  bool secret_ = false, locked_ = false;
  size_t caret_ = 0;
  Submit submit_;
  using Choice = std::function<void(int)>;
  Choice choice_;
  std::vector<std::string> actions_;
  std::string detail_;
  int dialogFocus_ = -1, cancelIndex_ = 0;
  bool fieldSelected_ = false;
  void closeDialog();
  void choose(std::string title, std::string detail, std::vector<std::string> actions,
              int cancelIndex, Choice choice);
  void paintDialog(int bottom);
  void paintActions(int x, int y, int width);
  bool dialogNavigation(int key);
  std::vector<std::string> items_;
  std::vector<Entry> entries_;
  int selected_ = 0, slot_ = 1, setupStep_ = 0;
  enum class LoaderView { Slots, Actions, Packages } loaderView_ = LoaderView::Slots;
  void go(Page page);
  void ask(std::string label, std::string value, Submit submit, bool secret = false,
           bool compose = false, std::string action = "Confirm");
  void openFile(const std::string& path, bool create = false);
  void saveFile(bool exitAfter);
  void nameDocument(bool exitAfter, std::string name);
  void writeDocument(std::string path, bool exitAfter);
  enum class Encoding { New, Invalid, Plain, Bom };
  Encoding documentEncoding(const std::string& path);
  void files();
  void records();
  void editRecord(bool existing);
  void recordField(size_t index);
  void writeRecord();
  std::vector<std::string> recordFields_;
  std::string originalRecord_;
  bool readingDefinition_ = false;
  Editor definition_;
  void query(const std::string& word);
  void activate();
  void homeCommand(std::string command);
  void terminal(std::string command);
  void setup();
  void lock();
  void settings();
  void loader();
  void launch(int slot);
  time_t clockOffset_ = 0, lastMinute_ = -1;
  time_t clockNow() const {
    return time(nullptr) + clockOffset_;
  }
  void dateTime();
  void calendar(int delta);
  void journal();
  void changeFile();
  void listPaint();
  void info(const std::string& text);
  void heading(std::string_view title);
  void footer(std::string_view hint);
  void menuKey(int key);
};
}
