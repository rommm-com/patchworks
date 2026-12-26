#ifndef SMAS_PATCHER_MAC_PATCHLISTVIEW_H
#define SMAS_PATCHER_MAC_PATCHLISTVIEW_H

// The list of patches beside the job: a heading with two symbols, a line for messages, and one card for each patch.

#import <Cocoa/Cocoa.h>
#include <string>
#include "../PatchList.h"

// From the top of the pane to its first card; the first card of the job stands level with it.
constexpr CGFloat kListHeadHeight = 40;

@interface PatchListView : NSView
@property(nonatomic, copy) void (^onChoose)(const smas::patcher::ListedPatch& patch);
@property(nonatomic, copy) void (^onReload)(void);
@property(nonatomic, copy) void (^onAddress)(void);
- (void)clear;
- (void)add:(const smas::patcher::ListedPatch&)patch;
- (void)say:(const std::string&)message bad:(BOOL)bad;
- (void)choose:(NSUInteger)index;
- (void)unchoose;
@property(nonatomic, readonly) NSUInteger count;
@end

#endif // SMAS_PATCHER_MAC_PATCHLISTVIEW_H
