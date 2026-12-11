#import "App.h"
#import "KeyboardView.h"
#import "SerialPort.h"
#include "fold_keyboard.h"
#include <fcntl.h>
#include <unistd.h>
#include <util.h>
#include <cstdio>

// Exercise only the events created by this test, even on a shared GUI session.
constexpr int64_t TestEvent = 0x464f4c44;
static bool injecting;
@interface KeyboardTestApplication : NSApplication
@end
@implementation KeyboardTestApplication
- (void)sendEvent:(NSEvent *)event {
  if ((event.type == NSEventTypeKeyDown || event.type == NSEventTypeKeyUp) &&
      !injecting && (!event.CGEvent ||
          CGEventGetIntegerValueField(event.CGEvent, kCGEventSourceUserData) != TestEvent)) return;
  [super sendEvent:event];
}
@end
static void check(bool condition, const char* msg) {
  if (!condition) { std::fprintf(stderr, "FAIL %s\n", msg); exit(1); }
}
static void spin(double seconds) {
  NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
  while (end.timeIntervalSinceNow > 0) {
    NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny
        untilDate:[NSDate dateWithTimeIntervalSinceNow:MIN(.02, end.timeIntervalSinceNow)]
        inMode:NSDefaultRunLoopMode dequeue:YES];
    if (e) [NSApp sendEvent:e];
    [NSApp updateWindows];
  }
}
static NSEvent *event(NSWindow *window, unichar c, NSEventModifierFlags flags, BOOL repeat = NO) {
  NSString *s = [NSString stringWithCharacters:&c length:1];
  return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags
      timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber
      context:nil characters:s charactersIgnoringModifiers:s isARepeat:repeat keyCode:0];
}
static void stroke(NSWindow *window, unichar c, NSEventModifierFlags flags = 0, BOOL repeat = NO) {
  injecting = true;
  [NSApp sendEvent:event(window, c, flags, repeat)];
  injecting = false;
}
static std::string readBytes(int master) {
  spin(.1);
  std::string bytes;
  char buffer[4096];
  ssize_t n;
  while ((n = read(master, buffer, sizeof buffer)) > 0) bytes.append(buffer, n);
  return bytes;
}
static void waitLog(NSMutableData *log, const char* expected) {
  NSDate *end = [NSDate dateWithTimeIntervalSinceNow:18];
  do {
    spin(.1);
    std::string_view s(static_cast<const char*>(log.bytes), log.length);
    check(s.find("ESP-ROM:") == s.npos && s.find("Guru Meditation") == s.npos, "board reset or crash");
    if (s.find(expected) != s.npos) return;
  } while (end.timeIntervalSinceNow > 0);
  std::fprintf(stderr, "Missing %s, log: %.*s\n", expected, int(log.length), (const char*)log.bytes);
  exit(1);
}
int main(int argc, char** argv) {
  @autoreleasepool {
    [KeyboardTestApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    __attribute__((objc_precise_lifetime)) App *delegate = [App new];
    NSApp.delegate = delegate;
    [NSApp finishLaunching];
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:6];
    do { spin(.1); } while ((!NSApp.active || !NSApp.keyWindow) && deadline.timeIntervalSinceNow > 0);
    NSWindow *window = NSApp.keyWindow;
    KeyboardView *keyboard = [delegate valueForKey:@"keyboard"];
    NSPopUpButton *ports = [delegate valueForKey:@"ports"];
    NSButton *button = [delegate valueForKey:@"connect"];
    FoldPort *serial = [delegate valueForKey:@"serial"];
    check(window && NSApp.active && keyboard, "frontmost AppKit window");
    int master = -1, slave = -1;
    NSString *path;
    char name[128];
    bool board = argc == 2 || argc == 3;
    std::string_view phase = argc == 3 ? argv[2] : "";
    if (board) {
      path = [NSString stringWithUTF8String:argv[1]];
      check([ports.itemTitles containsObject:path], "V7 enumerated");
    } else {
      check(openpty(&master, &slave, name, nullptr, nullptr) == 0, "pty");
      fcntl(master, F_SETFL, O_NONBLOCK);
      path = [NSString stringWithUTF8String:name];
      [ports addItemWithTitle:path];
    }
    [ports selectItemWithTitle:path];
    button.enabled = YES;
    if (slave >= 0) {
      [button performClick:nil];
      check(!serial.path && [[delegate valueForKey:@"status"] stringValue] &&
            [[[delegate valueForKey:@"status"] stringValue] containsString:@"占用"], "busy port feedback");
      close(slave);
    }
    NSMutableData *log = [NSMutableData data];
    serial.received = ^(NSData *data) { [log appendData:data]; };
    auto connect = [&] {
      [ports selectItemWithTitle:path];
      [button performClick:nil];
      check([serial.path isEqualToString:path] && window.firstResponder == keyboard, "connected and focused");
    };
    connect();
    if (board) {
      if (phase != "resume") {
        // This fixture lives only in the untitled editor's RAM.
        [keyboard insertText:@"txt" replacementRange:NSMakeRange(NSNotFound, 0)];
        stroke(window, 13);
        waitLog(log, "Page TXT,");
        NSRange none = NSMakeRange(NSNotFound, 0);
        [keyboard insertText:@"周三\n待办" replacementRange:none];
        stroke(window, NSUpArrowFunctionKey, NSEventModifierFlagCommand);
        stroke(window, NSDownArrowFunctionKey, NSEventModifierFlagShift);
        stroke(window, 'x', NSEventModifierFlagCommand);
        stroke(window, 'v', NSEventModifierFlagCommand);
        stroke(window, 'g', NSEventModifierFlagControl);
        stroke(window, 'g', NSEventModifierFlagControl);
        [keyboard setMarkedText:@"hui" selectedRange:NSMakeRange(3, 0) replacementRange:none];
        [keyboard insertText:@"AI会议𬺓" replacementRange:none];
        spin(4.2);
        std::string_view activity(static_cast<const char*>(log.bytes), log.length);
        check(activity.find("A2 pass=0 ") != activity.npos && activity.find("A2 pass=1 ") == activity.npos &&
              activity.find("full cleanup") == activity.npos && activity.find(" err=") == activity.npos,
              "selection, text and idle stay differential");
        [button performClick:nil];
        check(!serial.path, "disconnected");
        [keyboard insertText:@"tasks" replacementRange:NSMakeRange(NSNotFound, 0)];
        spin(.3);
        connect();
        if (phase == "open") {
          // Close only the test client's live tty. An EOF on its poll descriptor
          // takes the same loss path as a removed adapter with V7 still powered.
          int fd = [[serial valueForKey:@"fd"] intValue];
          char device[PATH_MAX];
          check(fcntl(fd, F_GETPATH, device) == 0 && [path isEqualToString:
                [NSString stringWithUTF8String:device]], "test client owns selected tty");
          int ends[2];
          check(pipe(ends) == 0, "disconnect fixture");
          close(ends[1]);
          check(dup2(ends[0], fd) == fd, "interrupt live tty connection");
          close(ends[0]);
          spin(.25);
          check(!serial.path, "native app detected transport loss");
          [keyboard insertText:@"offline" replacementRange:none];
          connect();
          spin(.5);
          fwrite(log.bytes, 1, log.length, stdout);
          puts("PASS disconnect/reconnect; quitting Mac client with V7 document unsaved");
          fflush(stdout);
          [NSApp terminate:nil];
          return 0;
        }
      }
      spin(1.5);
      std::string_view before(static_cast<const char*>(log.bytes), log.length);
      check(before.find("Page Home,") == before.npos, "unsaved editor survived reconnect");
      stroke(window, 27);
      spin(.5);
      [keyboard insertText:@"d" replacementRange:NSMakeRange(NSNotFound, 0)];
      stroke(window, 13);
      waitLog(log, "Page Home,");
      fwrite(log.bytes, 1, log.length, stdout);
      [button performClick:nil];
      puts("PASS V7 window opened an unsaved document and returned Home after disconnect/reconnect");
      return 0;
    }
    using namespace fold;
    NSTextInputContext *context = keyboard.inputContext;
    NSString *originalSource = context.selectedKeyboardInputSource;
    for (NSString *us in @[@"com.apple.keylayout.US", @"com.apple.keylayout.ABC"]) {
      if ([context.keyboardInputSources containsObject:us]) { context.selectedKeyboardInputSource = us; break; }
    }
    [keyboard resetComposition];
    spin(.4);
    NSInteger pasteboardVersion = NSPasteboard.generalPasteboard.changeCount;
    const auto cmd = NSEventModifierFlagCommand, shift = NSEventModifierFlagShift;
    std::string expected;
    auto key = [&](unichar c, NSEventModifierFlags mod, int logical) {
      stroke(window, c, mod);
      expected += serialKey(logical);
    };
    key(NSDownArrowFunctionKey, shift, PM_EXTEND | PM_DOWN);
    key('a', cmd, PM_SELECT_ALL); key('x', cmd, PM_CUT); key('c', cmd, PM_COPY); key('v', cmd, PM_PASTE);
    key('z', cmd, PM_UNDO); key('z', cmd | shift, PM_REDO); key('s', cmd, PM_SAVE); key('f', cmd, PM_FIND);
    key('b', cmd | shift, PM_MARK); key(NSLeftArrowFunctionKey, cmd, PM_HOME);
    key(NSRightArrowFunctionKey, cmd | shift, PM_EXTEND | PM_END);
    key(NSUpArrowFunctionKey, cmd, PM_DOC_HOME); key(NSDownArrowFunctionKey, cmd, PM_DOC_END);
    key(NSPageDownFunctionKey, shift, PM_EXTEND | PM_PAGE_DOWN);
    key('g', NSEventModifierFlagControl, PM_IME_TOGGLE);
    key('n', 0, 'n'); stroke(window, 'n', 0, YES); expected += serialKey('n');
    NSRange none = NSMakeRange(NSNotFound, 0);
    [keyboard setMarkedText:@"hu" selectedRange:NSMakeRange(2, 0) replacementRange:none];
    [keyboard insertText:@"AI会议𬺓" replacementRange:none];
    expected += serialText("AI会议𬺓");
    auto bytes = readBytes(master);
    if (bytes != expected) {
      std::fprintf(stderr, "Received %zu expected %zu\n", bytes.size(), expected.size());
      check(false, "native keyboard event sequence");
    }
    NSString *pinyin = @"com.apple.inputmethod.SCIM.ITABC";
    if ([context.keyboardInputSources containsObject:pinyin] && CGPreflightPostEventAccess()) {
      NSString *saved = context.selectedKeyboardInputSource;
      context.selectedKeyboardInputSource = pinyin;
      spin(.8);
      auto press = [&](unsigned short code) {
        for (bool down : {true, false}) {
          CGEventRef ev = CGEventCreateKeyboardEvent(nullptr, code, down);
          CGEventSetFlags(ev, 0);
          CGEventSetIntegerValueField(ev, kCGEventSourceUserData, TestEvent);
          CGEventPostToPid(getpid(), ev);
          CFRelease(ev);
        }
        spin(.08);
      };
      unsigned short codes[] = {6, 4, 31, 32, 13, 32};
      for (auto code : codes) press(code);
      NSDate *ready = [NSDate dateWithTimeIntervalSinceNow:2];
      while (!keyboard.hasMarkedText && ready.timeIntervalSinceNow > 0) spin(.05);
      auto preedit = readBytes(master);
      bool marked = keyboard.hasMarkedText && preedit.empty();
      press(49);
      auto committed = readBytes(master);
      ready = [NSDate dateWithTimeIntervalSinceNow:2];
      while (committed.empty() && ready.timeIntervalSinceNow > 0) committed += readBytes(master);
      if (!marked || committed != serialText("周五"))
        std::fprintf(stderr, "Pinyin test marked=%d preedit bytes=%zu commit bytes=%zu\n",
                     int(marked), preedit.size(), committed.size());
      context.selectedKeyboardInputSource = saved;
      spin(.15);
      check(marked && committed == serialText("周五"), "Apple Pinyin preedit and one 周五 commit");
      puts("PASS macOS Simplified Pinyin selected 周五");
    } else {
      puts("SKIP system Pinyin keystrokes: input source or local event-posting access unavailable");
    }
    check(NSPasteboard.generalPasteboard.changeCount == pasteboardVersion, "system clipboard unchanged");
    [window makeFirstResponder:ports];
    [keyboard insertText:@"ignored" replacementRange:none];
    check(readBytes(master).empty(), "unfocused input suppressed");
    [window makeFirstResponder:keyboard];
    NSRunningApplication *other = [NSRunningApplication
        runningApplicationsWithBundleIdentifier:@"com.apple.finder"].firstObject;
    [other activateWithOptions:NSApplicationActivateIgnoringOtherApps];
    spin(.6);
    [keyboard insertText:@"ignored" replacementRange:none];
    check(!NSApp.active && readBytes(master).empty(), "background input suppressed");
    [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil]; spin(.2);
    auto backlog = serialText(std::string(MaxSerialText, 'n'));
    NSData *block = [NSData dataWithBytes:backlog.data() length:backlog.size()];
    for (unsigned i = 0; i < 3; ++i) check([serial send:block], "queue before disconnect");
    close(master); spin(.3);
    check(!serial.path, "device removal releases port");
    [keyboard insertText:@"offline" replacementRange:none];
    check(openpty(&master, &slave, name, nullptr, nullptr) == 0, "new pty");
    close(slave); fcntl(master, F_SETFL, O_NONBLOCK);
    path = [NSString stringWithUTF8String:name];
    [ports addItemWithTitle:path]; button.enabled = YES;
    connect();
    stroke(window, 'g');
    check(readBytes(master) == serialKey('g'), "reconnect sends only fresh input");
    context.selectedKeyboardInputSource = originalSource;
    [button performClick:nil]; close(master);
    puts("PASS native shortcuts, focus, composition, repeat, busy port and reconnect");
  }
}
