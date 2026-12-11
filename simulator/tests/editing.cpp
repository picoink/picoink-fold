#include "editor.h"
#include "fold_input.h"
#include "fold_keyboard.h"
#include <cstdio>
#include <stdexcept>

using namespace fold;
static void check(bool ok, const char* why) {
  if (!ok) throw std::runtime_error(why);
}
static void document() {
  Editor e;
  const std::string bom = "\xef\xbb\xbf", todo = "- [x] 发送会议纪要𬺓\r\n";
  e.markdown = true;
  e.open(bom + todo + "尾");
  e.key(PM_EXTEND | PM_DOWN);
  e.key(PM_CUT);
  check(e.fileContent() == bom + "尾", "cut checked task including CRLF");
  e.key(PM_UNDO);
  check(e.fileContent() == bom + todo + "尾", "undo cut");
  e.key(PM_REDO);
  e.open("B\n");
  e.key(PM_DOC_END);
  e.key(PM_PASTE);
  check(e.content() == "B\n" + todo, "cross-document paste");
  e.key(PM_UNDO);
  check(e.content() == "B\n", "one undo removes just the paste");
  e.key(PM_UNDO);
  check(e.content() == "B\n", "prior document history is private");
  e.key(PM_REDO);
  e.key(PM_LEFT); // CRLF is one step
  e.key(PM_MARK);
  e.key(PM_LEFT);
  e.key(PM_COPY);
  e.open("");
  e.key(PM_PASTE);
  check(e.content() == "𬺓", "backward mark copies only the name fragment");
  e.key(PM_EXTEND | PM_LEFT);
  e.key(PM_EXTEND | PM_RIGHT);
  check(!e.selecting(), "shrink selection to empty");
  e.key(PM_CUT);
  check(e.content() == "𬺓", "empty cut");
  e.open(todo);
  e.jump(6);
  e.key(PM_MARK);
  e.key(PM_END);
  e.key(PM_COPY);
  e.open("");
  e.key(PM_PASTE);
  check(e.content() == "发送会议纪要𬺓", "copy task name without Markdown or newline");
  Editor empty;
  empty.open("abc");
  empty.key(PM_SELECT_ALL);
  empty.key(PM_PASTE);
  check(empty.content() == "abc" && !empty.modified && empty.selecting(), "empty clipboard");
  std::string wrapped;
  for (int n = 0; n < 2500; ++n) wrapped += "中𬺓";
  e.open(bom + wrapped + "\r\n尾");
  e.key(PM_MARK);
  e.key(PM_PAGE_DOWN);
  size_t end = e.position();
  check(end > 100 && end < wrapped.size(), "visual page move");
  e.key(PM_COPY);
  e.open("");
  e.key(PM_PASTE);
  check(e.content() == wrapped.substr(0, end), "soft wraps add no bytes");
}
static void budget() {
  Editor e;
  e.open("keep");
  e.key(PM_SELECT_ALL);
  e.key(PM_COPY);
  std::string max(Editor::UndoLimit, 'x');
  e.open(max + "y");
  e.key(PM_DOC_END);
  e.insert("z");
  e.key(PM_SELECT_ALL);
  check(!e.key(PM_CUT) && e.error() && !e.insert("R") && e.selecting(), "oversize rejected");
  check(e.content() == max + "yz", "oversize preserved text");
  e.key(PM_UNDO);
  check(e.content() == max + "y", "prior history retained");
  e.key(PM_PASTE);
  check(e.content() == max + "ykeep", "previous clipboard retained");
  e.open(max);
  e.key(PM_SELECT_ALL);
  check(e.key(PM_CUT) && e.content().empty(), "exact limit");
  for (int i = 0; i < 12; ++i) {
    e.key(PM_PASTE);
    e.key(PM_UNDO);
    check(e.content().empty(), "repeated paste and undo");
    e.key(PM_REDO);
    check(e.content() == max, "repeated redo");
    e.key(PM_SELECT_ALL);
    e.key(PM_CUT);
  }
  std::string full(1024 * 1024 - 4, 'a');
  e.open(full);
  check(!e.key(PM_PASTE) && e.content() == full, "document capacity");
}
static void packets() {
  std::vector<int> keys;
  std::vector<std::string> commits;
  SerialInput input([&](int k) { keys.push_back(k); },
                    [&](std::string_view s) { commits.emplace_back(s); });
  uint64_t stamp = 10;
  auto send = [&](const std::string& frame) {
    for (auto c : frame) input.byte((unsigned char)c, ++stamp);
  };
  send("\x02T41");
  input.poll(stamp += 2100);
  send("42\x03");
  send("\x02Tff\x03");
  send("\x02T7");
  for (auto k : {desktopShortcut(PM_DOWN, false, false, true), desktopShortcut('x', true, false, false),
                 desktopShortcut('v', true, false, false), desktopShortcut('g', false, true, false)})
    send(serialKey(k));
  send(serialText("AI会议𬺓") + serialKey(PM_SAVE));
  send("\x1b[1;2D");
  check(keys == std::vector<int>{PM_EXTEND | PM_DOWN, PM_CUT, PM_PASTE, PM_IME_TOGGLE, PM_SAVE,
                                  PM_EXTEND | PM_LEFT} &&
        commits == std::vector<std::string>{"AI会议𬺓"}, "split, stalled, invalid and adjacent frames");
}
int main() {
  try { document(); budget(); packets(); }
  catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
}
