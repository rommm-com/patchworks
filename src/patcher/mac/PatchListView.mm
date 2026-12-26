#import "PatchListView.h"

#include <algorithm>
#include <vector>
#include "../../i18n/I18n.h"
#include "../PatchJob.h"
#import "MacKit.h"

using namespace smas;
using i18n::tr;
using patcher::Scheme;
using patcher::kGap;
using patcher::makeLabel;
using patcher::palette;
using patcher::symbol;
using patcher::text;

namespace {

constexpr CGFloat kCardHeight = 76;
constexpr CGFloat kBetweenCards = 8;
constexpr CGFloat kRowHeight = kCardHeight + kBetweenCards;
constexpr CGFloat kThumbWidth = 80;
constexpr CGFloat kThumbHeight = 60;
constexpr CGFloat kThumbRadius = 6;
constexpr CGFloat kThumbMargin = 8;
constexpr CGFloat kButtonSide = kListHeadHeight - kGap;
constexpr NSUInteger kRowsInView = 5;       // the window grows to show this many without scrolling
constexpr NSInteger kNameLines = 2;

// The picture of a patch, cut to the size of the card, or the sign of a patch without one.
NSImage* thumbnail(const std::vector<uint8_t>& png) {
    NSImage* picture = png.empty() ? nil : [[NSImage alloc] initWithData:[NSData dataWithBytes:png.data() length:png.size()]];
    const NSSize size = NSMakeSize(kThumbWidth, kThumbHeight);
    return [NSImage imageWithSize:size flipped:NO drawingHandler:^BOOL(NSRect box) {
        [[NSBezierPath bezierPathWithRoundedRect:box xRadius:kThumbRadius yRadius:kThumbRadius] addClip];
        [palette(&Scheme::background) setFill];
        NSRectFill(box);
        NSImage* shown = picture;
        CGFloat scale = 0;
        if (picture != nil) {
            scale = std::max(size.width / picture.size.width, size.height / picture.size.height);
        } else {
            NSImageSymbolConfiguration* large = [NSImageSymbolConfiguration configurationWithPointSize:patcher::kIconSize weight:NSFontWeightRegular];
            NSImage* sign = [symbol(@"puzzlepiece") imageWithSymbolConfiguration:large];
            shown = [NSImage imageWithSize:sign.size flipped:NO drawingHandler:^BOOL(NSRect whole) {
                [sign drawInRect:whole];
                [palette(&Scheme::textQuiet) setFill];
                NSRectFillUsingOperation(whole, NSCompositingOperationSourceIn);
                return YES;
            }];
            scale = 1;
        }
        const NSSize drawn = NSMakeSize(shown.size.width * scale, shown.size.height * scale);
        [shown drawInRect:NSMakeRect((size.width - drawn.width) / 2, (size.height - drawn.height) / 2, drawn.width, drawn.height)];
        return YES;
    }];
}

NSButton* symbolButton(NSString* name, const char* meaning, id target, SEL action) {
    NSButton* button = [NSButton buttonWithImage:symbol(name) target:target action:action];
    button.bordered = NO;
    button.contentTintColor = palette(&Scheme::textQuiet);
    button.toolTip = @(meaning);
    button.accessibilityLabel = @(meaning);
    [button.widthAnchor constraintEqualToConstant:kButtonSide].active = YES;
    [button.heightAnchor constraintEqualToConstant:kButtonSide].active = YES;
    return button;
}

} // namespace

// --- one patch: picture, name, version and original ------------------------------------------

@interface PatchCell : NSTableCellView
- (instancetype)initWithPatch:(const patcher::ListedPatch&)patch;
- (void)showChosen:(BOOL)chosen;
@end

@implementation PatchCell {
    NSTextField* name_;
    NSTextField* line_;
    BOOL open_;
}
- (instancetype)initWithPatch:(const patcher::ListedPatch&)patch {
    self = [super initWithFrame:NSZeroRect];
    if (self == nil) return nil;
    open_ = patch.mark != patcher::Mark::Bad;
    NSImageView* picture = [NSImageView imageViewWithImage:thumbnail(patch.info.package.preview)];
    name_ = makeLabel(15, NSFontWeightSemibold, &Scheme::text);
    name_.maximumNumberOfLines = kNameLines;
    name_.cell.truncatesLastVisibleLine = YES;
    name_.stringValue = text(patch.title());
    line_ = makeLabel(13, NSFontWeightRegular, &Scheme::textQuiet);
    line_.maximumNumberOfLines = 1;
    line_.lineBreakMode = NSLineBreakByTruncatingTail;
    line_.stringValue = text(patch.line());
    NSStackView* texts = [NSStackView stackViewWithViews:@[name_, line_]];
    texts.orientation = NSUserInterfaceLayoutOrientationVertical;
    texts.alignment = NSLayoutAttributeLeading;
    texts.spacing = 2;
    for (NSView* view in @[picture, texts]) {
        view.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:view];
        [view.centerYAnchor constraintEqualToAnchor:self.centerYAnchor constant:-kBetweenCards / 2].active = YES;
    }
    [NSLayoutConstraint activateConstraints:@[
        [picture.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:kThumbMargin],
        [picture.widthAnchor constraintEqualToConstant:kThumbWidth],
        [picture.heightAnchor constraintEqualToConstant:kThumbHeight],
        [texts.leadingAnchor constraintEqualToAnchor:picture.trailingAnchor constant:kGap],
        [texts.trailingAnchor constraintLessThanOrEqualToAnchor:self.trailingAnchor constant:-kThumbMargin],
    ]];
    [name_ setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
    [line_ setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
    [self showChosen:NO];
    return self;
}
- (void)showChosen:(BOOL)chosen {
    name_.textColor = palette(chosen ? &Scheme::accentText : open_ ? &Scheme::text : &Scheme::textQuiet);
    line_.textColor = palette(chosen ? &Scheme::accentText : open_ ? &Scheme::textQuiet : &Scheme::bad);
}
@end

// --- its card: surface, border, and the accent when it is the chosen one -----------------------

@interface PatchRow : NSTableRowView
@property(nonatomic) BOOL open;
@end

@implementation PatchRow {
    BOOL hovered_;
}
- (void)drawBackgroundInRect:(NSRect)dirty {
    NSRect card = NSInsetRect(NSMakeRect(0, 0, self.bounds.size.width, kCardHeight), 0.5, 0.5);
    if (!self.isFlipped) card.origin.y += kBetweenCards;
    NSBezierPath* path = [NSBezierPath bezierPathWithRoundedRect:card xRadius:patcher::kCardRadius yRadius:patcher::kCardRadius];
    [palette(self.selected ? &Scheme::accent : self.open ? &Scheme::surface : &Scheme::background) setFill];
    [path fill];
    [palette(self.selected || (hovered_ && self.open) ? &Scheme::accent : &Scheme::border) setStroke];
    [path stroke];
}
- (void)drawSelectionInRect:(NSRect)dirty {}
- (void)setSelected:(BOOL)selected {
    [super setSelected:selected];
    if (self.numberOfColumns > 0) [static_cast<PatchCell*>([self viewAtColumn:0]) showChosen:selected];
    self.needsDisplay = YES;
}
- (NSBackgroundStyle)interiorBackgroundStyle { return NSBackgroundStyleNormal; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    for (NSTrackingArea* area in self.trackingAreas) [self removeTrackingArea:area];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect owner:self userInfo:nil]];
}
- (void)mouseEntered:(NSEvent*)event { hovered_ = YES; self.needsDisplay = YES; }
- (void)mouseExited:(NSEvent*)event { hovered_ = NO; self.needsDisplay = YES; }
@end

// --- the pane -----------------------------------------------------------------------------------

@interface PatchListView () <NSTableViewDataSource, NSTableViewDelegate>
@end

@implementation PatchListView {
    std::vector<patcher::ListedPatch> patches_;
    NSTableView* table_;
    NSTextField* message_;
    NSLayoutConstraint* leastHeight_;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (self == nil) return nil;
    NSTextField* title = makeLabel(15, NSFontWeightSemibold, &Scheme::text);
    title.stringValue = text(patcher::label(patcher::Label::Patches));
    [title setContentHuggingPriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
    NSStackView* head = [NSStackView stackViewWithViews:@[title, symbolButton(@"arrow.clockwise", tr("Neu laden"), self, @selector(reload:)), symbolButton(@"link", tr("Adresse"), self, @selector(address:))]];
    head.spacing = 4;
    head.distribution = NSStackViewDistributionFill;
    message_ = makeLabel(13, NSFontWeightMedium, &Scheme::text);
    message_.hidden = YES;

    table_ = [[NSTableView alloc] initWithFrame:NSZeroRect];
    [table_ addTableColumn:[[NSTableColumn alloc] initWithIdentifier:@"patch"]];
    table_.headerView = nil;
    table_.style = NSTableViewStylePlain;
    table_.backgroundColor = NSColor.clearColor;
    table_.rowHeight = kRowHeight;
    table_.intercellSpacing = NSZeroSize;
    table_.focusRingType = NSFocusRingTypeNone;
    table_.dataSource = self;
    table_.delegate = self;
    table_.accessibilityLabel = title.stringValue;
    NSScrollView* scroll = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    scroll.documentView = table_;
    scroll.drawsBackground = NO;
    scroll.hasVerticalScroller = YES;
    scroll.autohidesScrollers = YES;

    NSStackView* column = [NSStackView stackViewWithViews:@[head, message_, scroll]];
    column.orientation = NSUserInterfaceLayoutOrientationVertical;
    column.alignment = NSLayoutAttributeLeading;
    column.spacing = kGap;
    column.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:column];
    leastHeight_ = [scroll.heightAnchor constraintGreaterThanOrEqualToConstant:0];
    [NSLayoutConstraint activateConstraints:@[
        [column.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
        [column.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
        [column.topAnchor constraintEqualToAnchor:self.topAnchor],
        [column.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
        [head.widthAnchor constraintEqualToAnchor:column.widthAnchor],
        [scroll.widthAnchor constraintEqualToAnchor:column.widthAnchor],
        leastHeight_,
    ]];
    return self;
}

- (NSUInteger)count { return patches_.size(); }

- (void)clear {
    patches_.clear();
    [table_ reloadData];
    leastHeight_.constant = 0;
}

- (void)add:(const patcher::ListedPatch&)patch {
    patches_.push_back(patch);
    [table_ insertRowsAtIndexes:[NSIndexSet indexSetWithIndex:patches_.size() - 1] withAnimation:NSTableViewAnimationEffectNone];
    leastHeight_.constant = std::min<NSUInteger>(patches_.size(), kRowsInView) * kRowHeight;
}

- (void)say:(const std::string&)message bad:(BOOL)bad {
    message_.stringValue = text(message);
    message_.textColor = palette(bad ? &Scheme::bad : &Scheme::textQuiet);
    message_.hidden = message.empty();
}

- (void)choose:(NSUInteger)index {
    if (index < patches_.size() && patches_[index].mark != patcher::Mark::Bad) [table_ selectRowIndexes:[NSIndexSet indexSetWithIndex:index] byExtendingSelection:NO];
}

- (void)unchoose { [table_ deselectAll:nil]; }
- (void)reload:(id)sender { if (self.onReload) self.onReload(); }
- (void)address:(id)sender { if (self.onAddress) self.onAddress(); }

- (NSInteger)numberOfRowsInTableView:(NSTableView*)table { return static_cast<NSInteger>(patches_.size()); }
- (NSView*)tableView:(NSTableView*)table viewForTableColumn:(NSTableColumn*)column row:(NSInteger)row {
    return [[PatchCell alloc] initWithPatch:patches_[static_cast<size_t>(row)]];
}
- (NSTableRowView*)tableView:(NSTableView*)table rowViewForRow:(NSInteger)row {
    PatchRow* view = [[PatchRow alloc] initWithFrame:NSZeroRect];
    view.open = patches_[static_cast<size_t>(row)].mark != patcher::Mark::Bad;
    return view;
}
- (BOOL)tableView:(NSTableView*)table shouldSelectRow:(NSInteger)row { return patches_[static_cast<size_t>(row)].mark != patcher::Mark::Bad; }
- (void)tableViewSelectionDidChange:(NSNotification*)note {
    if (table_.selectedRow >= 0 && self.onChoose) self.onChoose(patches_[static_cast<size_t>(table_.selectedRow)]);
}
@end
