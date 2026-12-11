#import "SerialPort.h"
#import <IOKit/IOKitLib.h>
#import <IOKit/serial/IOSerialKeys.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

@implementation FoldPort {
  int _fd;
  NSTimer *_timer;
  NSMutableData *_pending;
  NSString *_path;
}
- (instancetype)init {
  if ((self = [super init])) { _fd = -1; _pending = [NSMutableData data]; }
  return self;
}
- (NSString *)path { return _path; }
+ (NSArray<NSString *> *)availablePorts {
  io_iterator_t it = 0;
  if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(kIOSerialBSDServiceValue), &it) != KERN_SUCCESS)
    return @[];
  NSMutableArray *paths = [NSMutableArray array];
  io_object_t service;
  while ((service = IOIteratorNext(it))) {
    NSString *p = CFBridgingRelease(IORegistryEntryCreateCFProperty(service, CFSTR(kIOCalloutDeviceKey), nullptr, 0));
    if ([p hasPrefix:@"/dev/cu.usb"] || [p hasPrefix:@"/dev/cu.wch"] || [p hasPrefix:@"/dev/cu.SLAB"])
      [paths addObject:p];
    IOObjectRelease(service);
  }
  IOObjectRelease(it);
  return [paths sortedArrayUsingSelector:@selector(compare:)];
}
// TIOCEXCL prevents subsequent opens. Also check existing holders, including
// the second device node exposed by the CH34x driver on the original V7.
static BOOL alreadyOpen(NSString *path) {
  NSMutableArray *names = [NSMutableArray arrayWithObject:path];
  for (NSString *prefix in @[@"/dev/cu.usbserial-", @"/dev/cu.wchusbserial"]) {
    if ([path hasPrefix:prefix]) {
      NSString *suffix = [path substringFromIndex:prefix.length];
      for (NSString *alias in @[@"/dev/cu.usbserial-", @"/dev/cu.wchusbserial"]) {
        NSString *p = [alias stringByAppendingString:suffix];
        if ([NSFileManager.defaultManager fileExistsAtPath:p] && ![names containsObject:p])
          [names addObject:p];
      }
    }
  }
  for (NSString *p in [names copy]) {
    NSString *tty = [p stringByReplacingOccurrencesOfString:@"/dev/cu." withString:@"/dev/tty."];
    if (![tty isEqualToString:p] && [NSFileManager.defaultManager fileExistsAtPath:tty])
      [names addObject:tty];
  }
  NSTask *task = [[NSTask alloc] init];
  task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/lsof"];
  task.arguments = [@[@"-n", @"-t"] arrayByAddingObjectsFromArray:names];
  NSPipe *output = [NSPipe pipe];
  task.standardOutput = output;
  task.standardError = NSFileHandle.fileHandleWithNullDevice;
  if (![task launchAndReturnError:nullptr]) return YES;
  NSData *holders = [output.fileHandleForReading readDataToEndOfFile];
  [task waitUntilExit];
  return holders.length != 0;
}
- (BOOL)connect:(NSString *)path error:(NSError **)error {
  [self close];
  if (alreadyOpen(path)) {
    if (error) *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:EBUSY userInfo:nil];
    return NO;
  }
  int fd = open(path.fileSystemRepresentation, O_RDWR | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
  struct termios t{};
  if (fd >= 0 && ioctl(fd, TIOCEXCL) == 0 && tcgetattr(fd, &t) == 0) {
    cfmakeraw(&t);
    t.c_cflag &= ~(HUPCL | CRTSCTS | PARENB | CSTOPB | CSIZE);
    t.c_cflag |= CLOCAL | CREAD | CS8;
    cfsetspeed(&t, B115200);
    if (tcsetattr(fd, TCSANOW, &t) == 0) {
      _fd = fd;
      _path = [path copy];
      __weak FoldPort *weakSelf = self;
      _timer = [NSTimer scheduledTimerWithTimeInterval:.025 repeats:YES block:^(NSTimer *timer) {
        [weakSelf service];
      }];
      return YES;
    }
  }
  int code = errno;
  if (fd >= 0) close(fd);
  if (error) *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:code userInfo:nil];
  return NO;
}
- (void)close {
  [_timer invalidate]; _timer = nil;
  if (_fd >= 0) {
    tcflush(_fd, TCOFLUSH);
    close(_fd);
    _fd = -1;
  }
  _pending.length = 0;
  _path = nil;
}
- (void)lost:(NSString *)reason {
  [self close];
  if (self.disconnected) self.disconnected(reason);
}
- (void)service {
  if (_fd < 0) return;
  struct pollfd p{_fd, short(POLLIN | (_pending.length ? POLLOUT : 0)), 0};
  int result = poll(&p, 1, 0);
  if ((result < 0 && errno != EINTR) || (p.revents & (POLLERR | POLLHUP | POLLNVAL))) {
    [self lost:@"设备已断开"]; return;
  }
  if (p.revents & POLLIN) {
    uint8_t buffer[2048];
    ssize_t n = read(_fd, buffer, sizeof buffer);
    if (n > 0 && self.received) self.received([NSData dataWithBytes:buffer length:n]);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
      [self lost:@"设备已断开"]; return;
    }
  }
  if ((p.revents & POLLOUT) && _pending.length) {
    ssize_t n = write(_fd, _pending.bytes, _pending.length);
    if (n > 0) [_pending replaceBytesInRange:NSMakeRange(0, n) withBytes:nullptr length:0];
    else if (n < 0 && errno != EAGAIN && errno != EINTR) [self lost:@"串口写入失败"];
  }
}
- (BOOL)send:(NSData *)data {
  if (_fd < 0 || !data.length) return NO;
  if (_pending.length + data.length > 32768) {
    [self lost:@"串口未响应，已断开"]; return NO;
  }
  [_pending appendData:data];
  [self service];
  return _fd >= 0;
}
- (void)dealloc { if (_fd >= 0) close(_fd); }
@end
