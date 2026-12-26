// Patchworks for macOS: a thin AppKit window around the patcher core.
//
// Start options for checks: --shot <out.png> [--appearance light|dark] [--rom <file>] [--patch <file>]
//                           [--list <folder|address>] [--pick <number>] [--language xx] [--apply <target>]
//                           [-withPicture NO] leaves the picture of the patch away
// The texts on the picture go into <out.png>.txt.

#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "../../i18n/I18n.h"
#include "../PatchFiles.h"
#include "../Palette.h"
#import "ListServer.h"
#import "MacKit.h"
#import "PatchListView.h"

using namespace smas;
using i18n::tr;
using patcher::fileName;
using patcher::kCardRadius;
using patcher::kGap;
using patcher::kIconSize;
using patcher::makeLabel;
using patcher::palette;
using patcher::symbol;
using patcher::text;
using patcher::utf8;

namespace {

constexpr CGFloat kMargin = 20;
constexpr CGFloat kJobWidth = 480;
constexpr CGFloat kListWidth = 320;
constexpr CGFloat kWindowWidth = kJobWidth + 2 * kMargin;
constexpr CGFloat kListedWidth = kWindowWidth + kListWidth + kMargin;
constexpr CGFloat kStartHeight = 400;
constexpr CGFloat kCardPadding = 14;
constexpr CGFloat kPreviewWidth = 240;
constexpr CGFloat kPreviewHeight = 240;
constexpr CGFloat kButtonHeight = 36;
constexpr CGFloat kAddressWidth = 320;
constexpr NSUInteger kHeadBytes = 16;
constexpr CGFloat kShotWaitSeconds = 0.6;
NSString* const kAddressSetting = @"listAddress";
NSString* const kPictureSetting = @"withPicture";       // on until the person switches it off

uint32_t patcher::Scheme::*colorOf(patcher::Mark mark) {
    switch (mark) {
        case patcher::Mark::Good: return &patcher::Scheme::good;
        case patcher::Mark::Warning: return &patcher::Scheme::warning;
        case patcher::Mark::Bad: return &patcher::Scheme::bad;
    }
    return &patcher::Scheme::bad;
}

NSString* symbolOf(patcher::Mark mark) {
    switch (mark) {
        case patcher::Mark::Good: return @"checkmark.circle.fill";
        case patcher::Mark::Warning: return @"exclamationmark.triangle.fill";
        case patcher::Mark::Bad: return @"xmark.octagon.fill";
    }
    return @"xmark.octagon.fill";
}

} // namespace

// --- a surface that follows the palette -------------------------------------------------

@interface PaletteView : NSView
@property(nonatomic) BOOL card;
@property(nonatomic) BOOL highlighted;
@end

@implementation PaletteView
- (BOOL)wantsUpdateLayer { return YES; }
- (void)updateLayer {
    [self.effectiveAppearance performAsCurrentDrawingAppearance:^{
        self.layer.backgroundColor = palette(self.card ? &patcher::Scheme::surface : &patcher::Scheme::background).CGColor;
        self.layer.borderColor = (self.highlighted ? palette(&patcher::Scheme::accent) : palette(&patcher::Scheme::border)).CGColor;
        self.layer.borderWidth = self.card ? (self.highlighted ? 2 : 1) : 0;
        self.layer.cornerRadius = self.card ? kCardRadius : 0;
    }];
}
- (void)setHighlighted:(BOOL)value {
    _highlighted = value;
    self.needsDisplay = YES;
}
@end

// --- one file slot: a card that shows what was chosen and how it looks --------------------

@interface SlotView : PaletteView
@property(nonatomic, copy) void (^onClick)(void);
@property(nonatomic, strong) NSImageView* icon;
@property(nonatomic, strong) NSTextField* title;
@property(nonatomic, strong) NSTextField* detail;
@property(nonatomic, strong) NSImageView* markView;
@property(nonatomic, strong) NSTextField* status;
@property(nonatomic, strong) NSTextField* advice;
- (instancetype)initWithSymbol:(NSString*)symbolName title:(NSString*)title;
- (void)showFile:(NSString*)name mark:(patcher::Mark)mark status:(const std::string&)status advice:(const std::string&)advice;
- (void)showEmpty;
@end

@implementation SlotView
- (instancetype)initWithSymbol:(NSString*)symbolName title:(NSString*)titleText {
    self = [super initWithFrame:NSZeroRect];
    if (self == nil) return nil;
    self.card = YES;
    self.wantsLayer = YES;
    self.translatesAutoresizingMaskIntoConstraints = NO;
    _icon = [NSImageView imageViewWithImage:symbol(symbolName)];
    _icon.contentTintColor = palette(&patcher::Scheme::textQuiet);
    _icon.symbolConfiguration = [NSImageSymbolConfiguration configurationWithPointSize:kIconSize weight:NSFontWeightRegular];
    _title = makeLabel(15, NSFontWeightSemibold, &patcher::Scheme::text);
    _title.stringValue = titleText;
    _status = makeLabel(13, NSFontWeightMedium, &patcher::Scheme::textQuiet);
    _status.alignment = NSTextAlignmentRight;
    _markView = [NSImageView imageViewWithImage:symbol(@"circle.dashed")];
    _markView.contentTintColor = palette(&patcher::Scheme::textQuiet);
    _detail = makeLabel(13, NSFontWeightRegular, &patcher::Scheme::textQuiet);
    _detail.lineBreakMode = NSLineBreakByTruncatingMiddle;
    _detail.maximumNumberOfLines = 1;
    _advice = makeLabel(13, NSFontWeightRegular, &patcher::Scheme::text);
    NSStackView* head = [NSStackView stackViewWithViews:@[_title, _status, _markView]];
    head.spacing = 6;
    head.distribution = NSStackViewDistributionFill;
    NSStackView* column = [NSStackView stackViewWithViews:@[head, _detail, _advice]];
    column.orientation = NSUserInterfaceLayoutOrientationVertical;
    column.alignment = NSLayoutAttributeLeading;
    column.spacing = 2;
    NSStackView* row = [NSStackView stackViewWithViews:@[_icon, column]];
    row.alignment = NSLayoutAttributeTop;
    row.spacing = kGap;
    row.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:row];
    [NSLayoutConstraint activateConstraints:@[
        [row.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:kCardPadding],
        [row.trailingAnchor constraintEqualToAnchor:self.trailingAnchor constant:-kCardPadding],
        [row.topAnchor constraintEqualToAnchor:self.topAnchor constant:kCardPadding],
        [row.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-kCardPadding],
        [_icon.widthAnchor constraintEqualToConstant:kIconSize + 6],
        [head.trailingAnchor constraintEqualToAnchor:column.trailingAnchor],
        [column.trailingAnchor constraintEqualToAnchor:row.trailingAnchor],
        [_markView.widthAnchor constraintEqualToConstant:18],
    ]];
    [_title setContentHuggingPriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
    [_status setContentHuggingPriority:NSLayoutPriorityDefaultHigh forOrientation:NSLayoutConstraintOrientationHorizontal];
    [_status setContentCompressionResistancePriority:NSLayoutPriorityDefaultLow forOrientation:NSLayoutConstraintOrientationHorizontal];
    self.accessibilityRole = NSAccessibilityButtonRole;
    self.accessibilityLabel = titleText;
    [self showEmpty];
    return self;
}
- (void)showEmpty {
    _detail.stringValue = text(patcher::label(patcher::Label::Drop));
    _status.stringValue = @"";
    _advice.stringValue = @"";
    _advice.hidden = YES;
    _markView.hidden = YES;
}
- (void)showFile:(NSString*)name mark:(patcher::Mark)mark status:(const std::string&)statusText advice:(const std::string&)adviceText {
    _detail.stringValue = name;
    _status.stringValue = text(statusText);
    _status.textColor = palette(colorOf(mark));
    _markView.image = symbol(symbolOf(mark));
    _markView.contentTintColor = palette(colorOf(mark));
    _markView.hidden = NO;
    _advice.stringValue = text(adviceText);
    _advice.hidden = adviceText.empty();
    self.accessibilityValue = [NSString stringWithFormat:@"%@, %@", name, text(statusText)];
}
- (void)mouseDown:(NSEvent*)event {
    if (self.onClick) self.onClick();
}
- (BOOL)acceptsFirstResponder { return YES; }
- (void)keyDown:(NSEvent*)event {
    if ([event.characters isEqualToString:@" "] || [event.characters isEqualToString:@"\r"]) {
        if (self.onClick) self.onClick();
    } else {
        [super keyDown:event];
    }
}
- (void)resetCursorRects { [self addCursorRect:self.bounds cursor:[NSCursor pointingHandCursor]]; }
@end

// --- the whole window: takes dropped files ------------------------------------------------

@interface RootView : PaletteView
@property(nonatomic, copy) void (^onDrop)(NSArray<NSURL*>*);
@end

@implementation RootView
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    self.highlighted = YES;
    return NSDragOperationCopy;
}
- (void)draggingExited:(id<NSDraggingInfo>)sender { self.highlighted = NO; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    self.highlighted = NO;
    NSArray<NSURL*>* urls = [sender.draggingPasteboard readObjectsForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    if (urls.count == 0) return NO;
    if (self.onDrop) self.onDrop(urls);
    return YES;
}
@end

// --- the main button: drawn from the palette so that it reads the same in both looks ---------

@interface ActionButton : NSButton
@end

@implementation ActionButton
- (BOOL)wantsUpdateLayer { return YES; }
- (void)updateLayer {
    [self.effectiveAppearance performAsCurrentDrawingAppearance:^{
        const BOOL on = self.enabled;
        self.layer.backgroundColor = palette(on ? &patcher::Scheme::accent : &patcher::Scheme::surface).CGColor;
        self.layer.borderColor = palette(&patcher::Scheme::border).CGColor;
        self.layer.borderWidth = on ? 0 : 1;
        self.layer.cornerRadius = kCardRadius;
    }];
}
// The title is set outside updateLayer: setting it asks for a new display.
- (void)refreshTitle {
    const BOOL on = self.enabled;
    NSMutableParagraphStyle* centered = [[NSMutableParagraphStyle alloc] init];
    centered.alignment = NSTextAlignmentCenter;
    [self.effectiveAppearance performAsCurrentDrawingAppearance:^{
        self.attributedTitle = [[NSAttributedString alloc] initWithString:self.title attributes:@{
            NSFontAttributeName: [NSFont systemFontOfSize:15 weight:NSFontWeightSemibold],
            NSForegroundColorAttributeName: palette(on ? &patcher::Scheme::accentText : &patcher::Scheme::textQuiet),
            NSParagraphStyleAttributeName: centered,
        }];
    }];
}
- (void)setEnabled:(BOOL)value {
    [super setEnabled:value];
    [self refreshTitle];
}
- (void)viewDidChangeEffectiveAppearance { [self refreshTitle]; }
- (void)viewDidMoveToWindow { [self refreshTitle]; }
@end

// --- the controller ------------------------------------------------------------------------

@interface Controller : NSObject <NSApplicationDelegate>
@property(nonatomic, strong) NSWindow* window;
@property(nonatomic, strong) PatchListView* listView;
@property(nonatomic, strong) SlotView* patchSlot;
@property(nonatomic, strong) SlotView* romSlot;
@property(nonatomic, strong) NSStackView* previewRow;
@property(nonatomic, strong) NSImageView* previewImage;
@property(nonatomic, strong) NSTextField* previewName;
@property(nonatomic, strong) NSTextField* previewMeta;
@property(nonatomic, strong) NSTextField* previewText;
@property(nonatomic, strong) NSTextField* message;
@property(nonatomic, strong) NSButton* applyButton;
@property(nonatomic, strong) NSButton* pictureSwitch;
@end

@implementation Controller {
    std::string patchPath_, romPath_;
    patcher::PatchFile patch_;
    std::vector<uint8_t> rom_;
    patcher::PatchInfo patchInfo_;
    patcher::RomInfo romInfo_;
    bool haveRom_;
    bool havePatch_;
    std::string romProblem_;
    std::string shotPath_, applyTarget_, startRom_, startPatch_, startList_;
    NSUInteger startPick_;
    NSString* appearance_;
    std::string listFolder_;            // of the patches shown; empty when they come from an address
    patcher::ListEntry chosen_;         // the patch taken from the list
    NSInteger listTurn_;                // of two loads only the later one counts
    NSLayoutConstraint* previewWidth_;
    NSLayoutConstraint* previewHeight_;
    NSLayoutConstraint* jobTop_;
}

- (void)applicationDidFinishLaunching:(NSNotification*)note {
    haveRom_ = false;
    havePatch_ = false;
    [NSUserDefaults.standardUserDefaults registerDefaults:@{kPictureSetting: @YES}];
    [self readOptions];
    [self buildMenu];
    [self buildWindow];
    if (appearance_ != nil) NSApp.appearance = [NSAppearance appearanceNamed:[appearance_ isEqualToString:@"dark"] ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
    if (!startPatch_.empty()) [self choosePatch:startPatch_];
    if (!startRom_.empty()) [self chooseRom:startRom_];
    [self loadList];
    if (self.listView.hidden && patchPath_.empty()) [self choosePatch:patcher::onlyPatchIn([self folderOfApp])];
    [self refresh];
    if (shotPath_.empty()) {
        [self.window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    } else {
        // A picture for the checks is drawn without showing a window or taking the focus.
        [self.window.contentView layoutSubtreeIfNeeded];
    }
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender { return YES; }

- (BOOL)application:(NSApplication*)sender openFile:(NSString*)filename {
    [self takeFile:utf8(filename)];
    [self refresh];
    return YES;
}

- (void)readOptions {
    NSArray<NSString*>* arguments = NSProcessInfo.processInfo.arguments;
    i18n::setCurrent(i18n::Language::English);     // --language asks for another one
    for (NSUInteger k = 1; k + 1 < arguments.count; ++k) {
        NSString* name = arguments[k];
        NSString* value = arguments[k + 1];
        if ([name isEqualToString:@"--shot"]) shotPath_ = utf8(value);
        else if ([name isEqualToString:@"--appearance"]) appearance_ = value;
        else if ([name isEqualToString:@"--rom"]) startRom_ = utf8(value);
        else if ([name isEqualToString:@"--patch"]) startPatch_ = utf8(value);
        else if ([name isEqualToString:@"--apply"]) applyTarget_ = utf8(value);
        else if ([name isEqualToString:@"--list"]) startList_ = utf8(value);
        else if ([name isEqualToString:@"--pick"]) startPick_ = static_cast<NSUInteger>(std::max<NSInteger>(value.integerValue, 0));
        else if ([name isEqualToString:@"--language"]) i18n::setCurrent(i18n::fromCode(utf8(value), i18n::Language::English));
    }
}

- (void)buildMenu {
    NSMenu* bar = [[NSMenu alloc] init];
    NSMenuItem* appItem = [[NSMenuItem alloc] init];
    [bar addItem:appItem];
    NSMenu* appMenu = [[NSMenu alloc] init];
    [appMenu addItemWithTitle:@(tr("Über Patchworks")) action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [appMenu addItem:NSMenuItem.separatorItem];
    [appMenu addItemWithTitle:text(patcher::label(patcher::Label::Quit)) action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;
    // Without these entries the keys for them do nothing in a text field.
    NSMenu* edit = [self addMenu:tr("Bearbeiten") to:bar];
    [edit addItemWithTitle:@(tr("Ausschneiden")) action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@(tr("Kopieren")) action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@(tr("Einfügen")) action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@(tr("Alles auswählen")) action:@selector(selectAll:) keyEquivalent:@"a"];
    NSMenu* list = [self addMenu:patcher::label(patcher::Label::Patches) to:bar];
    [list addItemWithTitle:@(tr("Adresse…")) action:@selector(askAddress:) keyEquivalent:@"l"].target = self;
    [list addItemWithTitle:@(tr("Neu laden")) action:@selector(reloadList:) keyEquivalent:@"r"].target = self;
    NSApp.mainMenu = bar;
}

- (NSMenu*)addMenu:(const char*)title to:(NSMenu*)bar {
    NSMenuItem* item = [[NSMenuItem alloc] init];
    item.submenu = [[NSMenu alloc] initWithTitle:@(title)];
    [bar addItem:item];
    return item.submenu;
}

- (void)buildWindow {
    self.patchSlot = [[SlotView alloc] initWithSymbol:@"puzzlepiece" title:text(patcher::label(patcher::Label::Patch))];
    self.romSlot = [[SlotView alloc] initWithSymbol:@"externaldrive" title:text(patcher::label(patcher::Label::Rom))];
    __weak Controller* weak = self;
    self.patchSlot.onClick = ^{ [weak openPanelForPatch:YES]; };
    self.romSlot.onClick = ^{ [weak openPanelForPatch:NO]; };
    self.listView = [[PatchListView alloc] initWithFrame:NSZeroRect];
    self.listView.onChoose = ^(const patcher::ListedPatch& patch) { [weak chooseListed:patch]; };
    self.listView.onReload = ^{ [weak reloadList:nil]; };
    self.listView.onAddress = ^{ [weak askAddress:nil]; };

    self.previewImage = [NSImageView imageViewWithImage:[[NSImage alloc] init]];
    self.previewImage.imageScaling = NSImageScaleProportionallyUpOrDown;
    self.previewImage.wantsLayer = YES;
    self.previewImage.layer.cornerRadius = 8;
    self.previewImage.layer.masksToBounds = YES;
    self.previewName = makeLabel(15, NSFontWeightSemibold, &patcher::Scheme::text);
    self.previewMeta = makeLabel(13, NSFontWeightRegular, &patcher::Scheme::textQuiet);
    self.previewText = makeLabel(13, NSFontWeightRegular, &patcher::Scheme::textQuiet);
    NSStackView* texts = [NSStackView stackViewWithViews:@[self.previewName, self.previewMeta, self.previewText]];
    texts.orientation = NSUserInterfaceLayoutOrientationVertical;
    texts.alignment = NSLayoutAttributeLeading;
    texts.spacing = 2;
    self.previewRow = [NSStackView stackViewWithViews:@[self.previewImage, texts]];
    self.previewRow.alignment = NSLayoutAttributeTop;
    self.previewRow.spacing = kGap;
    self.previewRow.hidden = YES;
    previewWidth_ = [self.previewImage.widthAnchor constraintEqualToConstant:kPreviewWidth];
    previewHeight_ = [self.previewImage.heightAnchor constraintEqualToConstant:kPreviewHeight];
    previewWidth_.active = YES;
    previewHeight_.active = YES;

    self.message = makeLabel(13, NSFontWeightMedium, &patcher::Scheme::text);
    self.message.hidden = YES;
    self.pictureSwitch = [NSButton checkboxWithTitle:@"" target:self action:@selector(switchPicture:)];
    // The palette's own colour, as for all other texts of the window.
    self.pictureSwitch.attributedTitle = [[NSAttributedString alloc] initWithString:text(patcher::label(patcher::Label::WithPicture)) attributes:@{
        NSFontAttributeName: [NSFont systemFontOfSize:13], NSForegroundColorAttributeName: palette(&patcher::Scheme::text)}];
    self.pictureSwitch.state = [NSUserDefaults.standardUserDefaults boolForKey:kPictureSetting] ? NSControlStateValueOn : NSControlStateValueOff;
    self.pictureSwitch.hidden = YES;
    self.applyButton = [ActionButton buttonWithTitle:text(patcher::label(patcher::Label::Apply)) target:self action:@selector(apply:)];
    self.applyButton.bordered = NO;
    self.applyButton.wantsLayer = YES;
    self.applyButton.keyEquivalent = @"\r";
    [self.applyButton.widthAnchor constraintEqualToConstant:kJobWidth].active = YES;
    [self.applyButton.heightAnchor constraintEqualToConstant:kButtonHeight].active = YES;

    NSStackView* stack = [NSStackView stackViewWithViews:@[self.patchSlot, self.romSlot, self.previewRow, self.message, self.pictureSwitch, self.applyButton]];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    stack.spacing = kGap;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    self.listView.translatesAutoresizingMaskIntoConstraints = NO;
    for (NSView* wide in @[self.patchSlot, self.romSlot, self.message]) [wide.widthAnchor constraintEqualToConstant:kJobWidth].active = YES;
    [stack setCustomSpacing:kMargin afterView:self.message];
    [stack setCustomSpacing:kMargin afterView:self.previewRow];

    RootView* root = [[RootView alloc] initWithFrame:NSMakeRect(0, 0, kWindowWidth, kStartHeight)];
    root.wantsLayer = YES;
    [root registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    root.onDrop = ^(NSArray<NSURL*>* urls) {
        for (NSURL* url in urls) [weak takeFile:utf8(url.path)];
        [weak refresh];
    };
    [root addSubview:self.listView];
    [root addSubview:stack];
    jobTop_ = [stack.topAnchor constraintEqualToAnchor:root.topAnchor constant:kMargin];
    [NSLayoutConstraint activateConstraints:@[
        [self.listView.leadingAnchor constraintEqualToAnchor:root.leadingAnchor constant:kMargin],
        [self.listView.widthAnchor constraintEqualToConstant:kListWidth],
        [self.listView.topAnchor constraintEqualToAnchor:root.topAnchor constant:kMargin],
        [self.listView.bottomAnchor constraintEqualToAnchor:root.bottomAnchor constant:-kMargin],
        [stack.widthAnchor constraintEqualToConstant:kJobWidth],
        [stack.trailingAnchor constraintEqualToAnchor:root.trailingAnchor constant:-kMargin],
        jobTop_,
        [stack.bottomAnchor constraintLessThanOrEqualToAnchor:root.bottomAnchor constant:-kMargin],
    ]];
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, kWindowWidth, kStartHeight)
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    self.window.title = @"Patchworks by rommm.com";
    self.window.contentView = root;
    self.window.releasedWhenClosed = NO;
    [self.window center];
}

// --- the list of patches ---

- (std::string)folderOfApp { return utf8([NSBundle.mainBundle.bundlePath stringByDeletingLastPathComponent]); }

// The patches that came with the app, or those of the address the person or the list itself gives.
- (void)loadList {
    ++listTurn_;
    const bool startsWithAddress = startList_.find("://") != std::string::npos;
    std::vector<std::string> folders;
    // Inside the app comes first: beside it macOS would ask the person before letting it look into the downloads.
    if (startList_.empty()) folders = {utf8(NSBundle.mainBundle.resourcePath) + "/" + patcher::kListFolder, [self folderOfApp] + "/" + patcher::kListFolder};
    else if (!startsWithAddress) folders = {startList_};
    std::string address = startsWithAddress ? patcher::listAddress(startList_) : startList_.empty() ? utf8([NSUserDefaults.standardUserDefaults stringForKey:kAddressSetting]) : std::string();
    std::vector<patcher::ListedPatch> patches;
    std::string problem;
    listFolder_.clear();
    for (const std::string& folder : folders) {
        if (!patcher::readListFolder(folder, patches, problem) && problem.empty()) continue;
        listFolder_ = folder;
        break;
    }
    if (address.empty() && !listFolder_.empty()) address = patcher::listFolderAddress(listFolder_);
    [self.listView clear];
    for (const patcher::ListedPatch& patch : patches) [self addListed:patch];
    self.listView.hidden = listFolder_.empty() && address.empty();
    [self.listView say:!problem.empty() || !patches.empty() ? problem : patcher::label(patcher::Label::NoPatches) bad:!problem.empty()];
    if (address.empty()) [self listReady];
    else [self loadAddress:address];
}

- (void)loadAddress:(const std::string&)folderAddress {
    const NSInteger turn = listTurn_;
    const std::string address = folderAddress;
    [self.listView say:tr("Lädt …") bad:NO];
    __weak Controller* weak = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        ListServer* server = [[ListServer alloc] init];
        const patcher::Fetch fetch = [server](const std::string& file, uint64_t most, std::vector<uint8_t>& bytes) { return [server get:file most:most into:bytes]; };
        std::vector<patcher::ListEntry> entries;
        const std::string problem = patcher::fetchList(address, fetch, entries);
        __block BOOL wanted = NO;
        dispatch_sync(dispatch_get_main_queue(), ^{ wanted = [weak beginList:turn problem:problem]; });
        for (size_t k = 0; wanted && k < entries.size(); ++k) {
            const patcher::ListedPatch patch = patcher::fetchListed(address, entries[k], fetch);
            dispatch_sync(dispatch_get_main_queue(), ^{ wanted = [weak continueList:turn with:patch]; });
        }
        [server close];
        dispatch_async(dispatch_get_main_queue(), ^{ [weak endList:turn problem:problem]; });
    });
}

// Without an answer the patches that came with the app stay.
- (BOOL)beginList:(NSInteger)turn problem:(const std::string&)problem {
    if (turn != listTurn_ || !problem.empty()) return NO;
    listFolder_.clear();
    [self.listView clear];
    return YES;
}

- (BOOL)continueList:(NSInteger)turn with:(const patcher::ListedPatch&)patch {
    if (turn != listTurn_) return NO;
    [self addListed:patch];
    [self fitWindow];
    return YES;
}

- (void)endList:(NSInteger)turn problem:(const std::string&)problem {
    if (turn != listTurn_) return;
    [self.listView say:!problem.empty() || self.listView.count > 0 ? problem : patcher::label(patcher::Label::NoPatches) bad:!problem.empty()];
    [self listReady];
}

- (void)addListed:(const patcher::ListedPatch&)patch {
    [self.listView add:patch];
    if (patch.entry == chosen_) [self.listView choose:self.listView.count - 1];
}

- (void)listReady {
    if (self.listView.count == 1 && patchPath_.empty()) [self.listView choose:0];
    [self fitWindow];
    if (!shotPath_.empty()) [self performSelector:@selector(runChecks) withObject:nil afterDelay:0];
}

- (void)chooseListed:(const patcher::ListedPatch&)listed {
    patchPath_ = listFolder_.empty() ? listed.entry.file : listFolder_ + "/" + listed.entry.file;
    patch_ = {listed.bytes, std::string(), listed.picture};
    patchInfo_ = listed.info;
    havePatch_ = true;
    chosen_ = listed.entry;
    self.message.hidden = YES;
    [self refresh];
}

- (void)reloadList:(id)sender { [self loadList]; }

- (void)askAddress:(id)sender { [self askAddressAgain:utf8([NSUserDefaults.standardUserDefaults stringForKey:kAddressSetting]) problem:""]; }

- (void)askAddressAgain:(const std::string&)typed problem:(const char*)problem {
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @(tr("Adresse"));
    alert.informativeText = @(problem);
    NSTextField* field = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, kAddressWidth, 24)];
    field.placeholderString = @"https://";
    field.stringValue = text(typed);
    field.accessibilityLabel = alert.messageText;
    alert.accessoryView = field;
    [alert addButtonWithTitle:@(tr("Laden"))];
    [alert addButtonWithTitle:@(tr("Abbrechen"))];
    alert.window.initialFirstResponder = field;
    __weak Controller* weak = self;
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse answer) {
        if (answer == NSAlertFirstButtonReturn) [weak takeAddress:utf8(field.stringValue)];
    }];
}

// An empty field leads back to the patches that came with the app.
- (void)takeAddress:(const std::string&)typed {
    const std::string address = patcher::listAddress(typed);
    if (address.empty() && typed.find_first_not_of(' ') != std::string::npos) {
        [self askAddressAgain:typed problem:tr("Keine gültige Adresse")];
        return;
    }
    if (address.empty()) [NSUserDefaults.standardUserDefaults removeObjectForKey:kAddressSetting];
    else [NSUserDefaults.standardUserDefaults setObject:text(address) forKey:kAddressSetting];
    [self loadList];
}

// --- choosing files ---

- (void)openPanelForPatch:(BOOL)forPatch {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = NO;
    panel.allowsMultipleSelection = NO;
    if (forPatch) {
        panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"ips"], [UTType typeWithFilenameExtension:@"bps"]];
    }
    __weak Controller* weak = self;
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result) {
        if (result != NSModalResponseOK) return;
        const std::string path = utf8(panel.URL.path);
        if (forPatch) [weak choosePatch:path];
        else [weak chooseRom:path];
        [weak refresh];
    }];
}

// A dropped file goes where its first bytes say.
- (void)takeFile:(const std::string&)path {
    std::vector<uint8_t> head;
    std::string ignored;
    NSFileHandle* handle = [NSFileHandle fileHandleForReadingAtPath:text(path)];
    NSData* data = [handle readDataUpToLength:kHeadBytes error:nil];
    [handle closeFile];
    head.assign(static_cast<const uint8_t*>(data.bytes), static_cast<const uint8_t*>(data.bytes) + data.length);
    if (patcher::looksLikePatch(head)) [self choosePatch:path];
    else [self chooseRom:path];
}

- (void)choosePatch:(const std::string&)path {
    if (path.empty()) return;
    [self.listView unchoose];
    chosen_ = patcher::ListEntry();
    patchPath_ = path;
    std::string problem;
    havePatch_ = patcher::readPatchFile(path, patch_, problem);
    if (!havePatch_) {
        patch_ = patcher::PatchFile();
        patchInfo_ = patcher::PatchInfo();
        patchInfo_.text = problem;
    } else {
        patchInfo_ = patcher::inspectPatch(patch_.bytes, patch_.sidecar);
    }
    self.message.stringValue = @"";
    self.message.hidden = YES;
}

- (void)chooseRom:(const std::string&)path {
    if (path.empty()) return;
    romPath_ = path;
    std::string problem;
    haveRom_ = patcher::readWhole(path, patcher::kLargestRomFile, rom_, problem);
    if (!haveRom_) rom_.clear();
    romProblem_ = problem;
    self.message.stringValue = @"";
    self.message.hidden = YES;
}

- (void)refresh {
    if (!patchPath_.empty()) {
        [self.patchSlot showFile:text(fileName(patchPath_)) mark:patchInfo_.mark status:patchInfo_.text advice:havePatch_ ? patchInfo_.advice : std::string()];
    } else {
        [self.patchSlot showEmpty];
    }
    if (!romPath_.empty()) {
        if (haveRom_) {
            romInfo_ = patcher::inspectRom(rom_, havePatch_ ? patch_.bytes : std::vector<uint8_t>(), patchInfo_);
        } else {
            romInfo_ = patcher::RomInfo();
            romInfo_.text = romProblem_;
        }
        [self.romSlot showFile:text(fileName(romPath_)) mark:romInfo_.mark status:romInfo_.text advice:romInfo_.advice];
    } else {
        [self.romSlot showEmpty];
    }
    const bool package = havePatch_ && !patchInfo_.package.empty();
    self.previewRow.hidden = !package;
    if (package) [self showPackage:patchInfo_.package];
    self.pictureSwitch.hidden = !havePatch_ || patch_.picture.empty();
    self.applyButton.enabled = havePatch_ && haveRom_ && patchInfo_.mark != patcher::Mark::Bad && romInfo_.mark != patcher::Mark::Bad;
    [self fitWindow];
}

- (void)showPackage:(const patcher::PatchPackage&)package {
    NSData* data = [NSData dataWithBytes:package.preview.data() length:package.preview.size()];
    NSImage* image = package.preview.empty() ? nil : [[NSImage alloc] initWithData:data];
    self.previewImage.image = image;
    self.previewImage.hidden = image == nil;
    if (image != nil) {
        const CGFloat scale = std::min({kPreviewWidth / image.size.width, kPreviewHeight / image.size.height, 1.0});
        previewWidth_.constant = std::round(image.size.width * scale);
        previewHeight_.constant = std::round(image.size.height * scale);
    }
    self.previewName.stringValue = text(package.name);
    self.previewName.hidden = package.name.empty();
    std::string meta = package.author;
    if (!package.version.empty()) meta += (meta.empty() ? "" : " · ") + package.version;
    self.previewMeta.stringValue = text(meta);
    self.previewMeta.hidden = meta.empty();
    self.previewText.stringValue = text(package.description);
    self.previewText.hidden = package.description.empty();
}

// As high as it has to be; with a list the person may make it higher. Its upper left corner stays where it is.
- (void)fitWindow {
    const BOOL listed = !self.listView.hidden;
    jobTop_.constant = kMargin + (listed ? kListHeadHeight : 0);
    [self.window.contentView layoutSubtreeIfNeeded];
    const CGFloat least = self.window.contentView.fittingSize.height;
    const NSSize size = NSMakeSize(listed ? kListedWidth : kWindowWidth, listed ? std::max(least, self.window.contentView.frame.size.height) : least);
    const NSWindowStyleMask fixed = self.window.styleMask & ~NSWindowStyleMaskResizable;
    self.window.styleMask = listed ? fixed | NSWindowStyleMaskResizable : fixed;
    self.window.contentMinSize = NSMakeSize(size.width, least);
    self.window.contentMaxSize = NSMakeSize(size.width, CGFLOAT_MAX);
    const NSRect old = self.window.frame;
    const NSSize outer = [self.window frameRectForContentRect:NSMakeRect(0, 0, size.width, size.height)].size;
    [self.window setFrame:NSMakeRect(NSMinX(old), NSMaxY(old) - outer.height, outer.width, outer.height) display:YES];
}

// --- the job ---

- (void)apply:(id)sender {
    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.title = text(patcher::label(patcher::Label::Save));
    panel.nameFieldStringValue = text(patcher::outputFileName(patchPath_, romPath_));
    panel.directoryURL = [NSURL fileURLWithPath:text(romPath_)].URLByDeletingLastPathComponent;
    UTType* type = [UTType typeWithFilenameExtension:text(patcher::outputExtension(romPath_))];
    if (type != nil) panel.allowedContentTypes = @[type];
    panel.canCreateDirectories = YES;
    __weak Controller* weak = self;
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse result) {
        if (result == NSModalResponseOK) [weak runWithTarget:utf8(panel.URL.path)];
    }];
}

- (void)switchPicture:(id)sender {
    [NSUserDefaults.standardUserDefaults setBool:self.pictureSwitch.state == NSControlStateValueOn forKey:kPictureSetting];
}

- (void)runWithTarget:(const std::string&)target {
    patcher::Outcome outcome;
    // The save panel has asked about replacing; the core still never writes over the files it read.
    const bool done = patcher::patchWith(patch_, romPath_, target, true, {patchPath_}, self.pictureSwitch.state == NSControlStateValueOn, outcome);
    self.message.textColor = palette(done ? &patcher::Scheme::good : &patcher::Scheme::bad);
    self.message.stringValue = text(patcher::resultText(outcome, target));
    self.message.hidden = NO;
    if (done && shotPath_.empty()) [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:text(target)]]];
    [self fitWindow];
}

// --- a picture of the window for the checks ---

- (void)runChecks {
    if (startPick_ > 0) [self.listView choose:startPick_ - 1];
    if (!applyTarget_.empty() && self.applyButton.enabled) [self runWithTarget:applyTarget_];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(kShotWaitSeconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [self writeShot];
        [NSApp terminate:nil];
    });
}

- (void)writeShot {
    NSView* view = self.window.contentView;
    NSBitmapImageRep* rep = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
    NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    [png writeToFile:text(shotPath_) atomically:YES];
    NSMutableArray<NSString*>* words = [NSMutableArray array];
    [self collectTexts:view into:words];
    [[words componentsJoinedByString:@"\n"] writeToFile:[text(shotPath_) stringByAppendingString:@".txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

// The texts on the picture, for a check to read.
- (void)collectTexts:(NSView*)view into:(NSMutableArray<NSString*>*)words {
    if (view.hidden) return;
    if (view == self.pictureSwitch) [words addObject:self.pictureSwitch.title];
    if ([view isKindOfClass:NSTextField.class] && static_cast<NSTextField*>(view).stringValue.length > 0) [words addObject:static_cast<NSTextField*>(view).stringValue];
    for (NSView* inner in view.subviews) [self collectTexts:inner into:words];
}

@end

int main(int, const char*[]) {
    @autoreleasepool {
        NSApplication* app = NSApplication.sharedApplication;
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        Controller* controller = [[Controller alloc] init];
        app.delegate = controller;
        [app run];
    }
    return 0;
}
