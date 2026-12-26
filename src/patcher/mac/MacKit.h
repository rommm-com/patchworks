#ifndef SMAS_PATCHER_MAC_MACKIT_H
#define SMAS_PATCHER_MAC_MACKIT_H

// Pieces the views of the macOS window share.

#import <Cocoa/Cocoa.h>
#include <string>
#include "../Palette.h"

namespace smas {
namespace patcher {

constexpr CGFloat kGap = 12;
constexpr CGFloat kCardRadius = 12;
constexpr CGFloat kIconSize = 28;

// A colour that follows the appearance of the window it is drawn in.
inline NSColor* palette(uint32_t Scheme::*member) {
    const auto make = [](uint32_t rgb) {
        return [NSColor colorWithSRGBRed:((rgb >> 16) & 0xFF) / 255.0 green:((rgb >> 8) & 0xFF) / 255.0 blue:(rgb & 0xFF) / 255.0 alpha:1.0];
    };
    NSColor* light = make(kLight.*member);
    NSColor* dark = make(kDark.*member);
    return [NSColor colorWithName:nil dynamicProvider:^NSColor*(NSAppearance* appearance) {
        const NSAppearanceName name = [appearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
        return [name isEqualToString:NSAppearanceNameDarkAqua] ? dark : light;
    }];
}

inline std::string fileName(const std::string& path) {
    const size_t cut = path.find_last_of('/');
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

inline NSString* text(const std::string& value) {
    return [NSString stringWithUTF8String:value.c_str()];
}

inline std::string utf8(NSString* value) {
    return std::string(value.UTF8String ?: "");
}

inline NSTextField* makeLabel(CGFloat size, NSFontWeight weight, uint32_t Scheme::*color) {
    NSTextField* label = [NSTextField wrappingLabelWithString:@""];
    label.font = [NSFont systemFontOfSize:size weight:weight];
    label.textColor = palette(color);
    label.selectable = NO;
    label.maximumNumberOfLines = 0;
    return label;
}

inline NSImage* symbol(NSString* name) {
    return [NSImage imageWithSystemSymbolName:name accessibilityDescription:nil];
}

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_MAC_MACKIT_H
