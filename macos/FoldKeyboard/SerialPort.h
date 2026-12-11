#import <Foundation/Foundation.h>

@interface FoldPort : NSObject
@property(nonatomic, readonly) NSString *path;
@property(nonatomic, copy) void (^disconnected)(NSString *);
@property(nonatomic, copy) void (^received)(NSData *);
+ (NSArray<NSString *> *)availablePorts;
- (BOOL)connect:(NSString *)path error:(NSError **)error;
- (BOOL)send:(NSData *)data;
- (void)close;
@end
