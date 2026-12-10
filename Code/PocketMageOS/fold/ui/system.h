#pragma once
#include <ctime>
#include <functional>

#include "apps.h"
#include "editor.h"
#include "pinyin.h"
#include "script.h"
namespace fold {
enum class Page {
  Home,
  Text,
  Files,
  USB,
  Comm,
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
    return imeEnabled_;
  }
  const Pinyin& ime() const {
    return pinyin_;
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
  std::string status() const {
    return message_;
  }
  bool dirty = true, refresh = true;

 private:
  using Submit = std::function<void(const std::string&)>;
  Store& volume_;
  Canvas canvas_;
  Apps apps_;
  Pinyin pinyin_;
  bool chinese_ = true, imeEnabled_ = true, composePrompt_ = false;
  bool acceptsPinyin() const;
  std::string label(std::string_view text) const;
  void paintIme();
  Page page_;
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
  std::vector<std::string> items_;
  std::vector<Entry> entries_;
  int selected_ = 0, slot_ = 1, setupStep_ = 0;
  enum class LoaderView { Slots, Actions, Packages } loaderView_ = LoaderView::Slots;
  void go(Page page);
  void ask(std::string label, std::string value, Submit submit, bool secret = false,
           bool compose = false);
  void openFile(const std::string& path, bool create = false);
  void saveFile(bool exitAfter);
  void writeDocument(std::string path, bool exitAfter);
  enum class Encoding { New, Invalid, Plain, Bom };
  Encoding documentEncoding(const std::string& path);
  void files();
  void records();
  void editRecord(bool existing);
  void recordField(size_t index);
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
  void listPaint(int top = 180);
  void info(const std::string& text);
  void heading(std::string_view title);
  void footer(std::string_view hint);
  void menuKey(int key);
};
}
