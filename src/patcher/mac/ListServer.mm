#import "ListServer.h"

#include <utility>
#import "MacKit.h"

namespace {

constexpr NSTimeInterval kSecondsWithoutAnswer = 15;

} // namespace

@interface ListServer () <NSURLSessionDataDelegate>
@end

@implementation ListServer {
    NSURLSession* session_;
    dispatch_semaphore_t answered_;
    std::vector<uint8_t> bytes_;
    uint64_t most_;
    int status_;
    BOOL tooMuch_;
}

- (instancetype)init {
    self = [super init];
    if (self == nil) return nil;
    NSURLSessionConfiguration* setup = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    setup.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
    setup.timeoutIntervalForRequest = kSecondsWithoutAnswer;
    session_ = [NSURLSession sessionWithConfiguration:setup delegate:self delegateQueue:nil];
    answered_ = dispatch_semaphore_create(0);
    return self;
}

- (int)get:(const std::string&)address most:(uint64_t)most into:(std::vector<uint8_t>&)bytes {
    NSURL* url = [NSURL URLWithString:smas::patcher::text(address)];
    if (url == nil) return 0;
    bytes_.clear();
    most_ = most;
    status_ = 0;
    tooMuch_ = NO;
    [[session_ dataTaskWithURL:url] resume];
    dispatch_semaphore_wait(answered_, DISPATCH_TIME_FOREVER);
    bytes = std::exchange(bytes_, {});
    return status_;
}

- (void)close { [session_ invalidateAndCancel]; }

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveResponse:(NSURLResponse*)response completionHandler:(void (^)(NSURLSessionResponseDisposition))decide {
    status_ = [response isKindOfClass:NSHTTPURLResponse.class] ? static_cast<int>(static_cast<NSHTTPURLResponse*>(response).statusCode) : 0;
    decide(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data {
    if (tooMuch_) return;
    if (data.length > most_ - bytes_.size()) {
        tooMuch_ = YES;
        bytes_.clear();
        [task cancel];
        return;
    }
    [data enumerateByteRangesUsingBlock:^(const void* part, NSRange range, BOOL*) {
        const uint8_t* from = static_cast<const uint8_t*>(part);
        self->bytes_.insert(self->bytes_.end(), from, from + range.length);
    }];
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error {
    if (error != nil && !tooMuch_) status_ = 0;
    dispatch_semaphore_signal(answered_);
}
@end
