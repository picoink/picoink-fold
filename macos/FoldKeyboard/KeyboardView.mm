#import "KeyboardView.h"
#include "fold_keyboard.h"

@implementation KeyboardView {
  BOOL _composing, _dispatching, _clearingMarkedText;
  NSString *_physical;
}
static int logicalKey(NSEvent *event) {
  NSString *characters = event.charactersIgnoringModifiers.lowercaseString;
  if (!characters.length) return 0;
  switch ([characters characterAtIndex:0]) {
    case NSLeftArrowFunctionKey: return PM_LEFT;
    case NSRightArrowFunctionKey: return PM_RIGHT;
    case NSUpArrowFunctionKey: return PM_UP;
    case NSDownArrowFunctionKey: return PM_DOWN;
    case NSPageUpFunctionKey: return PM_PAGE_UP;
    case NSPageDownFunctionKey: return PM_PAGE_DOWN;
    case NSHomeFunctionKey: return PM_HOME;
    case NSEndFunctionKey: return PM_END;
    case NSDeleteFunctionKey: return PM_DELETE;
    case 8: case 127: return PM_BACKSPACE;
    case 27: return PM_ESCAPE;
    case 9: case NSBackTabCharacter: return PM_TAB;
    case 13: case 3: return PM_ENTER;
    default: return [characters characterAtIndex:0];
  }
}
- (void)emitFrame:(const std::string&)frame {
  if (frame.empty()) { if (self.inputError) self.inputError(@"输入过长，请分段提交"); return; }
  if (self.transmit) self.transmit([NSData dataWithBytes:frame.data() length:frame.size()]);
}
- (BOOL)sendShortcut:(NSEvent *)event {
  if (self.hasMarkedText || _composing) return NO;
  auto flags = event.modifierFlags;
  int key = fold::desktopShortcut(logicalKey(event), flags & NSEventModifierFlagCommand,
                                  flags & NSEventModifierFlagControl, flags & NSEventModifierFlagShift);
  if (!key) return NO;
  [self emitFrame:fold::serialKey(key)];
  return YES;
}
// NSTextView also exposes editing actions through its contextual menu.
- (void)cut:(id)sender { if (!_composing) [self emitFrame:fold::serialKey(PM_CUT)]; }
- (void)copy:(id)sender { if (!_composing) [self emitFrame:fold::serialKey(PM_COPY)]; }
- (void)paste:(id)sender { if (!_composing) [self emitFrame:fold::serialKey(PM_PASTE)]; }
- (void)selectAll:(id)sender { if (!_composing) [self emitFrame:fold::serialKey(PM_SELECT_ALL)]; }
- (void)keyDown:(NSEvent *)event {
  if ([self sendShortcut:event]) return;
  if (event.modifierFlags & NSEventModifierFlagCommand) { [super keyDown:event]; return; }
  _physical = event.characters;
  _dispatching = YES;
  [self interpretKeyEvents:@[event]];
  _dispatching = NO;
  _physical = nil;
  if (!self.hasMarkedText) _composing = NO;
}
- (void)setMarkedText:(id)s selectedRange:(NSRange)r replacementRange:(NSRange)replacement {
  _composing = YES;
  [super setMarkedText:s selectedRange:r replacementRange:replacement];
}
- (void)insertText:(id)value replacementRange:(NSRange)range {
  if (_clearingMarkedText) return;
  NSString *s = [value isKindOfClass:NSAttributedString.class] ? [value string] : value;
  NSData *utf = [s dataUsingEncoding:NSUTF8StringEncoding];
  if (utf.length) {
    std::string_view t(static_cast<const char *>(utf.bytes), utf.length);
    if (!_composing && _dispatching && [s isEqualToString:_physical] &&
        t.size() == 1 && t[0] >= 32 && t[0] <= 126)
      [self emitFrame:fold::serialKey(t[0])];
    else
      [self emitFrame:fold::serialText(t)];
  }
  _clearingMarkedText = YES;
  [super unmarkText];
  self.string = @"";
  _composing = _clearingMarkedText = NO;
}
- (void)resetComposition {
  _clearingMarkedText = YES;
  [self.inputContext discardMarkedText];
  [super unmarkText];
  self.string = @"";
  _physical = nil;
  _composing = _clearingMarkedText = NO;
}
- (BOOL)resignFirstResponder { [self resetComposition]; return [super resignFirstResponder]; }
@end
