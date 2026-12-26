#ifndef SMAS_PATCHER_PALETTE_H
#define SMAS_PATCHER_PALETTE_H

#include <cstdint>

namespace smas {
namespace patcher {

// The colours of all three windows, so that one check can measure them. Each is 0xRRGGBB.
struct Scheme {
    uint32_t background;
    uint32_t surface;       // cards on the background
    uint32_t text;
    uint32_t textQuiet;     // file names, second lines
    uint32_t good;
    uint32_t warning;
    uint32_t bad;
    uint32_t accent;        // the main button
    uint32_t accentText;
    uint32_t border;
};

constexpr Scheme kLight = {0xF5F5F7, 0xFFFFFF, 0x1D1D1F, 0x56565B, 0x1B7A3A, 0x8F5400, 0xB3261E, 0x0B5FCC, 0xFFFFFF, 0x85858A};
constexpr Scheme kDark = {0x1C1C1E, 0x2C2C2E, 0xF2F2F7, 0xB4B4BA, 0x6FD58F, 0xF5B74A, 0xFF8F85, 0x4C9AFF, 0x06101F, 0x8A8A90};

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_PALETTE_H
