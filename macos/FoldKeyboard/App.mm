#import "App.h"
#import "KeyboardView.h"
#import "SerialPort.h"

@interface KeyboardWindow : NSWindow
@end
@implementation KeyboardWindow
- (BOOL)performKeyEquivalent:(NSEvent *)event {
  if (self.keyWindow && [self.firstResponder isKindOfClass:KeyboardView.class] &&
      [(KeyboardView *)self.firstResponder sendShortcut:event]) return YES;
  return [super performKeyEquivalent:event];
}
@end

@implementation App {
  NSWindow *_window;
  FoldPort *_serial;
  NSPopUpButton *_ports;
  NSButton *_connect, *_refresh;
  NSTextField *_status;
  KeyboardView *_keyboard;
}
- (void)reload:(id)sender {
  NSString *previous = _ports.titleOfSelectedItem;
  [_ports removeAllItems];
  [_ports addItemsWithTitles:FoldPort.availablePorts];
  if (previous) [_ports selectItemWithTitle:previous];
  _connect.enabled = _ports.numberOfItems != 0;
  _status.stringValue = _connect.enabled ? @"选择 Fold 的 USB 串口后连接。" : @"未发现 USB 串口。接入 Fold 后点“刷新”。";
}
- (void)offline:(NSString *)reason {
  [_keyboard resetComposition];
  _keyboard.editable = NO;
  _keyboard.selectable = NO;
  _connect.title = @"连接";
  _ports.enabled = _refresh.enabled = YES;
  [self reload:nil];
  _status.stringValue = reason;
}
- (void)toggle:(id)sender {
  if (_serial.path) {
    [_serial close]; [self offline:@"已断开"]; return;
  }
  NSError *err;
  if (![_serial connect:_ports.titleOfSelectedItem error:&err]) {
    _status.stringValue = err.code == EBUSY ? @"端口已被占用，请先关闭串口终端。" : err.localizedDescription;
    return;
  }
  _ports.enabled = _refresh.enabled = NO;
  _connect.title = @"断开";
  _keyboard.selectable = _keyboard.editable = YES;
  [_window makeFirstResponder:_keyboard];
  _status.stringValue = @"已连接 · 在此窗口打字，文字显示在 Fold 上。";
}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
  _serial = [[FoldPort alloc] init];
  _window = [[KeyboardWindow alloc] initWithContentRect:NSMakeRect(0, 0, 530, 235)
      styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
      backing:NSBackingStoreBuffered defer:NO];
  _window.title = @"Fold Keyboard";
  _window.delegate = self;
  _window.releasedWhenClosed = NO;
  _ports = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(18, 185, 324, 30) pullsDown:NO];
  _ports.accessibilityLabel = @"USB 串口";
  _refresh = [NSButton buttonWithTitle:@"刷新" target:self action:@selector(reload:)];
  _connect = [NSButton buttonWithTitle:@"连接" target:self action:@selector(toggle:)];
  _refresh.frame = NSMakeRect(350, 185, 76, 30);
  _connect.frame = NSMakeRect(433, 185, 78, 30);
  _status = [NSTextField labelWithString:@""];
  _status.frame = NSMakeRect(22, 148, 490, 25);
  _keyboard = [[KeyboardView alloc] initWithFrame:NSMakeRect(22, 65, 486, 76)];
  _keyboard.richText = NO;
  _keyboard.editable = _keyboard.selectable = NO;
  _keyboard.accessibilityLabel = @"发送按键到 Fold";
  _keyboard.font = [NSFont systemFontOfSize:19];
  _keyboard.textContainerInset = NSMakeSize(8, 9);
  _keyboard.automaticQuoteSubstitutionEnabled = NO;
  _keyboard.automaticDashSubstitutionEnabled = NO;
  _keyboard.automaticTextReplacementEnabled = NO;
  _keyboard.automaticSpellingCorrectionEnabled = NO;
  NSTextField *help = [NSTextField wrappingLabelWithString:
      @"Shift + 方向键 扩选　⌘⇧B 标记起点　⌘X / C / V 剪切、复制、粘贴\n⌘Z 撤销　⌘⇧Z 重做　⌘S 保存　Ctrl-G 切换 Fold 拼音"];
  help.frame = NSMakeRect(22, 10, 490, 47);
  help.textColor = NSColor.secondaryLabelColor;
  for (NSView *view in @[_ports, _refresh, _connect, _status, _keyboard, help])
    [_window.contentView addSubview:view];
  __weak App *weak = self;
  _serial.disconnected = ^(NSString *message) { [weak offline:message]; };
  _keyboard.transmit = ^(NSData *data) {
    App *app = weak;
    if (app && NSApp.active && app->_window.keyWindow && app->_window.firstResponder == app->_keyboard)
      [app->_serial send:data];
  };
  _keyboard.inputError = ^(NSString *message) { App *app = weak; if (app) app->_status.stringValue = message; };
  NSMenu *bar = [[NSMenu alloc] init];
  NSMenuItem *item = [bar addItemWithTitle:@"Fold Keyboard" action:nil keyEquivalent:@""];
  NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Fold Keyboard"];
  [menu addItemWithTitle:@"退出 Fold Keyboard" action:@selector(terminate:) keyEquivalent:@"q"];
  item.submenu = menu;
  NSApp.mainMenu = bar;
  [self reload:nil];
  [_window center]; [_window makeKeyAndOrderFront:nil];
  [NSApp activateIgnoringOtherApps:YES];
}
- (void)windowDidResignKey:(NSNotification *)note { [_keyboard resetComposition]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }
- (void)applicationWillTerminate:(NSNotification *)note { [_serial close]; }
@end
