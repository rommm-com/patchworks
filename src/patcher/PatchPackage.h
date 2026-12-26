#ifndef SMAS_PATCHER_PATCHPACKAGE_H
#define SMAS_PATCHER_PATCHPACKAGE_H

#include <cstdint>
#include <string>
#include <vector>

namespace smas {
namespace patcher {

// What a patch can say about itself. It lives in the metadata field of a BPS
// file, or in a text file next to an IPS file (the patch's name plus ".info").
struct PatchPackage {
    std::string name;
    std::string author;
    std::string version;
    std::string description;
    std::vector<uint8_t> preview;       // a PNG file
    bool hasSourceChecksum = false;     // CRC-32 of the image the patch is for, without copier header
    uint32_t sourceChecksum = 0;
    bool hasResultChecksum = false;     // CRC-32 of the image the patch makes
    uint32_t resultChecksum = 0;

    bool empty() const { return name.empty() && author.empty() && version.empty() && description.empty() && preview.empty(); }
};

// Largest preview picture and its largest side, so that a stranger's file cannot make a window huge.
constexpr size_t kLargestPreviewBytes = 256 * 1024;
constexpr int kLargestPreviewSide = 2048;
constexpr size_t kLargestFieldBytes = 4096;

// The text form: a first line naming the format, then "key: value" lines.
std::string packageText(const PatchPackage& package);
// Reads the text form; unknown keys and malformed lines are skipped. A text
// that does not start with the format line gives an empty package.
PatchPackage parsePackage(const std::string& text);

// Size of a PNG file in pixels; false when the bytes are no PNG or too large.
bool pngSize(const std::vector<uint8_t>& png, int& width, int& height);

// A check sum as eight hexadecimal digits, and back; false for any other text.
std::string checksumText(uint32_t checksum);
bool parseChecksum(const std::string& text, uint32_t& checksum);
// The text without the bytes that are no UTF-8.
std::string validUtf8(const std::string& text);
// A letter and the mark behind it become one, as keyboards write them. macOS takes them apart in the names of files.
std::string composed(const std::string& text);

std::string base64Encode(const std::vector<uint8_t>& bytes);
// False on a character outside the alphabet.
bool base64Decode(const std::string& text, std::vector<uint8_t>& bytes);

// A BPS patch with other metadata; the actions stay as they are. Empty when it is no whole BPS patch.
std::vector<uint8_t> withMetadata(const std::vector<uint8_t>& bpsPatch, const std::string& metadata);

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_PATCHPACKAGE_H
