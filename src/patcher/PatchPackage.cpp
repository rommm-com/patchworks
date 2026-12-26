#include "PatchPackage.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string_view>
#include "../core/Patch.h"

namespace smas {
namespace patcher {

namespace {

constexpr char kFormatLine[] = "patchwerk 1";
constexpr char kBase64Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr uint8_t kPngSignature[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr size_t kPngHeaderBytes = 24;   // signature, chunk head and the two sizes of the header chunk
constexpr size_t kChecksumDigits = 8;

std::string oneLine(const std::string& text) {
    std::string out = text.substr(0, kLargestFieldBytes);
    for (char& letter : out) {
        if (letter == '\n' || letter == '\r' || letter == '\t') letter = ' ';
    }
    return out;
}

std::string trimmed(const std::string& text) {
    size_t from = 0;
    size_t to = text.size();
    while (from < to && (text[from] == ' ' || text[from] == '\r')) ++from;
    while (to > from && (text[to - 1] == ' ' || text[to - 1] == '\r')) --to;
    return text.substr(from, to - from);
}

} // namespace

std::string checksumText(uint32_t checksum) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%08X", checksum);
    return buffer;
}

bool parseChecksum(const std::string& text, uint32_t& checksum) {
    if (text.size() != kChecksumDigits) return false;
    checksum = 0;
    for (char letter : text) {
        checksum <<= 4;
        if (letter >= '0' && letter <= '9') checksum |= static_cast<uint32_t>(letter - '0');
        else if (letter >= 'A' && letter <= 'F') checksum |= static_cast<uint32_t>(letter - 'A' + 10);
        else if (letter >= 'a' && letter <= 'f') checksum |= static_cast<uint32_t>(letter - 'a' + 10);
        else return false;
    }
    return true;
}

std::string validUtf8(const std::string& text) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        const unsigned char lead = static_cast<unsigned char>(text[at]);
        const size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
        bool whole = length > 0 && at + length <= text.size();
        for (size_t k = 1; whole && k < length; ++k) whole = (static_cast<unsigned char>(text[at + k]) & 0xC0) == 0x80;
        if (whole) out.append(text, at, length);
        at += whole ? length : 1;
    }
    return out;
}

std::string composed(const std::string& text) {
    // The letters from U+00C0 on, each as a small letter and the second byte of its mark, blanks where there is none.
    constexpr std::string_view kMarked =
        "a\x80" "a\x81" "a\x82" "a\x83" "a\x88" "a\x8A" "  " "c\xA7" "e\x80" "e\x81" "e\x82" "e\x88" "i\x80" "i\x81" "i\x82" "i\x88"
        "  " "n\x83" "o\x80" "o\x81" "o\x82" "o\x83" "o\x88" "  " "  " "u\x80" "u\x81" "u\x82" "u\x88" "y\x81" "  " "y\x88";
    constexpr char kMark = '\xCC', kLetter = '\xC3';
    constexpr size_t kLast = 31;            // y with two dots in the small row, another letter in the capital one
    std::string whole;
    for (size_t at = 0; at < text.size(); ++at) {
        const unsigned char before = whole.empty() ? 0 : static_cast<unsigned char>(whole.back());
        if (text[at] == kMark && at + 1 < text.size() && before < 0x80 && std::isalpha(before)) {
            const char wanted[] = {static_cast<char>(std::tolower(before)), text[at + 1]};
            size_t place = 0;
            while (place < kLast + 1 && kMarked.substr(place * 2, 2) != std::string_view(wanted, 2)) ++place;
            const bool small = std::islower(before) != 0;
            if (place < kLast || (place == kLast && small)) {
                whole.back() = kLetter;
                whole += static_cast<char>(0x80 + place + (small ? 0x20 : 0));
                ++at;
                continue;
            }
        }
        whole += text[at];
    }
    return whole;
}

std::string base64Encode(const std::vector<uint8_t>& bytes) {
    std::string out;
    for (size_t at = 0; at < bytes.size(); at += 3) {
        const size_t left = bytes.size() - at;
        const uint32_t block = (static_cast<uint32_t>(bytes[at]) << 16) | (left > 1 ? static_cast<uint32_t>(bytes[at + 1]) << 8 : 0) | (left > 2 ? bytes[at + 2] : 0);
        out += kBase64Alphabet[(block >> 18) & 63];
        out += kBase64Alphabet[(block >> 12) & 63];
        out += left > 1 ? kBase64Alphabet[(block >> 6) & 63] : '=';
        out += left > 2 ? kBase64Alphabet[block & 63] : '=';
    }
    return out;
}

bool base64Decode(const std::string& text, std::vector<uint8_t>& bytes) {
    bytes.clear();
    uint32_t block = 0;
    int filled = 0;
    for (char letter : text) {
        if (letter == '=' || letter == ' ' || letter == '\r' || letter == '\n') continue;
        const void* found = letter == '\0' ? nullptr : std::memchr(kBase64Alphabet, letter, 64);
        if (found == nullptr) return false;
        block = (block << 6) | static_cast<uint32_t>(static_cast<const char*>(found) - kBase64Alphabet);
        if (++filled == 4) {
            bytes.push_back(static_cast<uint8_t>(block >> 16));
            bytes.push_back(static_cast<uint8_t>(block >> 8));
            bytes.push_back(static_cast<uint8_t>(block));
            block = 0;
            filled = 0;
        }
    }
    if (filled == 1) return false;
    if (filled == 2) bytes.push_back(static_cast<uint8_t>(block >> 4));
    if (filled == 3) {
        bytes.push_back(static_cast<uint8_t>(block >> 10));
        bytes.push_back(static_cast<uint8_t>(block >> 2));
    }
    return true;
}

bool pngSize(const std::vector<uint8_t>& png, int& width, int& height) {
    if (png.size() < kPngHeaderBytes || png.size() > kLargestPreviewBytes || std::memcmp(png.data(), kPngSignature, sizeof(kPngSignature)) != 0) return false;
    if (std::memcmp(&png[12], "IHDR", 4) != 0) return false;
    const auto big32 = [&](size_t at) { return (static_cast<uint32_t>(png[at]) << 24) | (static_cast<uint32_t>(png[at + 1]) << 16) | (static_cast<uint32_t>(png[at + 2]) << 8) | png[at + 3]; };
    const uint32_t w = big32(16);
    const uint32_t h = big32(20);
    if (w == 0 || h == 0 || w > static_cast<uint32_t>(kLargestPreviewSide) || h > static_cast<uint32_t>(kLargestPreviewSide)) return false;
    width = static_cast<int>(w);
    height = static_cast<int>(h);
    return true;
}

std::string packageText(const PatchPackage& package) {
    std::string text = std::string(kFormatLine) + "\n";
    const auto line = [&](const char* key, const std::string& value) {
        if (!value.empty()) text += std::string(key) + ": " + oneLine(value) + "\n";
    };
    const auto rawLine = [&](const char* key, const std::string& value) { text += std::string(key) + ": " + value + "\n"; };
    line("name", package.name);
    line("author", package.author);
    line("version", package.version);
    line("description", package.description);
    if (package.hasSourceChecksum) line("source-crc", checksumText(package.sourceChecksum));
    if (package.hasResultChecksum) line("result-crc", checksumText(package.resultChecksum));
    int width = 0;
    int height = 0;
    if (pngSize(package.preview, width, height)) rawLine("preview", base64Encode(package.preview));
    return text;
}

PatchPackage parsePackage(const std::string& text) {
    PatchPackage package;
    size_t at = 0;
    bool first = true;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = trimmed(text.substr(at, end - at));
        at = end + 1;
        if (first) {
            if (line != kFormatLine) return PatchPackage();
            first = false;
            continue;
        }
        const size_t colon = line.find(": ");
        if (colon == std::string::npos) continue;
        const std::string key = line.substr(0, colon);
        const std::string value = validUtf8(trimmed(line.substr(colon + 2)));
        if (key == "name") package.name = value.substr(0, kLargestFieldBytes);
        else if (key == "author") package.author = value.substr(0, kLargestFieldBytes);
        else if (key == "version") package.version = value.substr(0, kLargestFieldBytes);
        else if (key == "description") package.description = value.substr(0, kLargestFieldBytes);
        else if (key == "source-crc") package.hasSourceChecksum = parseChecksum(value, package.sourceChecksum);
        else if (key == "result-crc") package.hasResultChecksum = parseChecksum(value, package.resultChecksum);
        else if (key == "preview" && value.size() <= kLargestPreviewBytes * 2) {
            std::vector<uint8_t> png;
            int width = 0;
            int height = 0;
            if (base64Decode(value, png) && pngSize(png, width, height)) package.preview = std::move(png);
        }
    }
    return package;
}

std::vector<uint8_t> withMetadata(const std::vector<uint8_t>& bpsPatch, const std::string& metadata) {
    core::BpsHeader header;
    if (!core::readBpsHeader(bpsPatch, header) || !header.patchChecksumOk) return {};
    // Everything after the metadata field is kept; the three sizes in front are written again.
    constexpr size_t kStart = 4;
    size_t at = kStart;
    const auto skipNumber = [&]() {
        while (at < bpsPatch.size() && (bpsPatch[at] & 0x80) == 0) ++at;
        ++at;
    };
    skipNumber();
    skipNumber();
    const size_t sizeFieldAt = at;
    skipNumber();
    const size_t actionsAt = at + header.metadata.size();
    std::vector<uint8_t> out(bpsPatch.begin(), bpsPatch.begin() + static_cast<std::ptrdiff_t>(sizeFieldAt));
    // The size field again, now for the new metadata.
    uint64_t value = metadata.size();
    for (;;) {
        const uint8_t part = value & 0x7F;
        value >>= 7;
        if (value == 0) {
            out.push_back(part | 0x80);
            break;
        }
        out.push_back(part);
        --value;
    }
    out.insert(out.end(), metadata.begin(), metadata.end());
    out.insert(out.end(), bpsPatch.begin() + static_cast<std::ptrdiff_t>(actionsAt), bpsPatch.end() - 4);
    const uint32_t sum = core::crc32(out.data(), out.size());
    for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<uint8_t>(sum >> shift));
    return out;
}

} // namespace patcher
} // namespace smas
