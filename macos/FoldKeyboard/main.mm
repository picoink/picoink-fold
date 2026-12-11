#import "App.h"
int main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    __attribute__((objc_precise_lifetime)) App *delegate = [[App alloc] init];
    NSApp.delegate = delegate;
    [NSApp run];
    (void)delegate;
  }
}
