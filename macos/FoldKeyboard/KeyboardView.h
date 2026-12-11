#import <AppKit/AppKit.h>
@interface KeyboardView : NSTextView
@property(nonatomic, copy) void (^transmit)(NSData *);
@property(nonatomic, copy) void (^inputError)(NSString *);
- (BOOL)sendShortcut:(NSEvent *)event;
- (void)resetComposition;
@end
