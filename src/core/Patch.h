#ifndef SMAS_CORE_PATCH_H
#define SMAS_CORE_PATCH_H

#include <cstdint>
#include <string>
#include <vector>

namespace smas {
namespace core {

uint32_t crc32(const uint8_t* bytes, size_t size);
inline uint32_t crc32(const std::vector<uint8_t>& bytes) { return crc32(bytes.data(), bytes.size()); }

// CRC-32 of the US releases: All-Stars with and without World, both unheadered, the NES game and the one for the
// Game Boy Advance, each in its first revision after the release.
constexpr uint32_t kOriginalChecksum = 0xF84305B1;
constexpr uint32_t kStandaloneOriginalChecksum = 0x925637C7;
constexpr uint32_t kNesOriginalChecksum = 0x0B742B33;
constexpr uint32_t kGbaOriginalChecksum = 0x88DAB27F;

// Largest cartridge image any patch may produce.
constexpr size_t kLargestImage = 0x800000;
// Bytes an old copier put in front of an image.
constexpr size_t kCopierHeader = 512;

// The cartridge image in a file. The bytes of an old copier are passed over only when the length of the file speaks for
// them and what lies behind is the image with the wanted checksum. Every other file is taken as it is.
std::vector<uint8_t> cartridgeImage(std::vector<uint8_t> file, uint32_t wanted);
// The same without a wanted checksum: behind the bytes lies one of the originals above, or an image whose own header is
// in order where that of the whole file is not.
std::vector<uint8_t> cartridgeImage(std::vector<uint8_t> file);

// The kinds of patch file told apart by their first bytes.
enum class PatchFormat { None, Ips, Bps, Ups, Xdelta };
PatchFormat patchFormat(const std::vector<uint8_t>& patch);

// What a BPS file says about itself without being applied.
struct BpsHeader {
    uint64_t sourceSize = 0;
    uint64_t targetSize = 0;
    std::string metadata;
    uint32_t sourceChecksum = 0;
    uint32_t targetChecksum = 0;
    bool patchChecksumOk = false;   // the file is whole
};
// False when the bytes are no BPS file, or end before the header does.
bool readBpsHeader(const std::vector<uint8_t>& patch, BpsHeader& header);

// Bytes of the target that a whole BPS file brings along itself instead of taking them from the source.
uint64_t bpsOwnBytes(const std::vector<uint8_t>& patch);

// True when the records of an IPS file are whole and stay within the limits.
bool ipsWellFormed(const std::vector<uint8_t>& patch);

// What the offsets of an IPS patch count from: the image, or a file with the bytes of an old copier in front. The patch
// does not say. Unknown when nothing in an SNES game tells it; games of other consoles never had such bytes.
enum class IpsPlace { Plain, BehindHeader, Unknown };
IpsPlace ipsPlace(const std::vector<uint8_t>& image, const std::vector<uint8_t>& patch);

// Applies an IPS or BPS patch to a cartridge image. IPS patches that prove to be made for files with the 512 byte header
// of old copiers are moved to fit, all others are taken by their word. False with the reason when it is no patch or not
// one for this image. The image stays as it was when this fails.
bool applyPatch(std::vector<uint8_t>& image, const std::vector<uint8_t>& patch, std::string& problem);

// A BPS patch that turns one image into another. Stretches that exist in
// `from`, wherever they lie, are referred to, never written out. The metadata
// is stored as it is.
std::vector<uint8_t> makePatch(const std::vector<uint8_t>& from, const std::vector<uint8_t>& to, const std::string& metadata = std::string());

} // namespace core
} // namespace smas

#endif // SMAS_CORE_PATCH_H
