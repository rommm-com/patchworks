#ifndef SMAS_PATCHER_MAC_LISTSERVER_H
#define SMAS_PATCHER_MAC_LISTSERVER_H

#import <Foundation/Foundation.h>
#include <cstdint>
#include <string>
#include <vector>

// Fetches files over the network, one after the other. It keeps nothing: no cache, no cookies.
@interface ListServer : NSObject
// Waits for the answer, so never on the main queue. The meaning of the result is that of patcher::Fetch.
- (int)get:(const std::string&)address most:(uint64_t)most into:(std::vector<uint8_t>&)bytes;
- (void)close;
@end

#endif // SMAS_PATCHER_MAC_LISTSERVER_H
