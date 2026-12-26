#include "Patch.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <iterator>
#include <numeric>
#include "../i18n/I18n.h"

using smas::i18n::tr;

namespace smas {
namespace core {

namespace {

// --- IPS -------------------------------------------------------------------------

constexpr char kIpsStart[] = "PATCH";
constexpr char kIpsEnd[] = "EOF";
constexpr size_t kIpsStartBytes = 5;
constexpr size_t kImageStep = 1024;       // every cartridge image is a multiple of this
// Where an image says its own checksum, and next to it the complement.
constexpr size_t kComplementAt = 0x7FDC, kChecksumAt = 0x7FDE;

// Whether the length of a file leaves room for the bytes of an old copier.
bool mayHaveCopierHeader(const std::vector<uint8_t>& file) { return file.size() > kCopierHeader && file.size() % kImageStep == kCopierHeader; }

bool headerInOrder(const uint8_t* image, size_t size) {
    if (size < kChecksumAt + 2) return false;
    const auto word = [&](size_t at) { return image[at] | image[at + 1] << 8; };
    return (word(kComplementAt) ^ word(kChecksumAt)) == 0xFFFF;
}

std::vector<uint8_t> withoutCopierHeader(std::vector<uint8_t> file) {
    file.erase(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(kCopierHeader));
    return file;
}

constexpr size_t kIpsEndBytes = 3;
constexpr size_t kIpsRecordHead = 5;      // offset and length
constexpr size_t kIpsRunTail = 3;         // repeat count and value
// Bytes the records of one file may write in all. Records are tiny but can
// stand for 65535 bytes each, so the file size alone does not bound the work.
constexpr size_t kMostIpsWork = 4 * kLargestImage;

struct Piece {
    size_t offset = 0;
    size_t length = 0;
    size_t dataAt = 0;    // where the bytes lie in the patch; unused for a run
    bool run = false;
    uint8_t value = 0;
};

struct IpsPatch {
    std::vector<Piece> pieces;
    size_t cutTo = 0;     // size the file asks for; 0 when it asks for none
    bool tooBig = false;
};

uint8_t pieceByte(const std::vector<uint8_t>& patch, const Piece& piece, size_t k) {
    return piece.run ? piece.value : patch[piece.dataAt + k];
}

bool readIps(const std::vector<uint8_t>& patch, IpsPatch& out) {
    size_t at = kIpsStartBytes;
    size_t work = 0;
    const auto left = [&](size_t count) { return at + count <= patch.size(); };
    const auto number = [&](size_t count) {
        size_t value = 0;
        for (size_t k = 0; k < count; ++k) value = (value << 8) | patch[at++];
        return value;
    };
    while (left(kIpsEndBytes)) {
        // The end mark could also be an offset; only the last one in the file counts.
        const size_t behind = patch.size() - at;
        if ((behind == kIpsEndBytes || behind == 2 * kIpsEndBytes) && std::memcmp(&patch[at], kIpsEnd, kIpsEndBytes) == 0) {
            if (behind == 2 * kIpsEndBytes) {
                at += kIpsEndBytes;
                out.cutTo = number(kIpsEndBytes);
            }
            return true;
        }
        if (!left(kIpsRecordHead)) return false;
        Piece piece;
        piece.offset = number(3);
        piece.length = number(2);
        if (piece.length > 0) {
            if (!left(piece.length)) return false;
            piece.dataAt = at;
            at += piece.length;
        } else {
            if (!left(kIpsRunTail)) return false;
            piece.run = true;
            piece.length = number(2);
            piece.value = patch[at++];
        }
        work += piece.length;
        if (work > kMostIpsWork) return false;
        if (piece.offset + piece.length > kLargestImage + kCopierHeader) out.tooBig = true;
        out.pieces.push_back(piece);
    }
    return false;
}

// --- the place of an IPS patch: offsets of the image, or of a file with the bytes of an old copier in front ---

constexpr size_t kSnesBank = 0x8000;      // every SNES image is a multiple of this
// Where the three kinds of SNES image keep their checksum.
constexpr size_t kSnesComplements[] = {kComplementAt, 0xFFDC, 0x40FFDC};
constexpr uint8_t kNesStart[] = {'N', 'E', 'S', 0x1A};
constexpr size_t kGbaBranchAt = 3, kGbaMarkAt = 0xB2;
constexpr uint8_t kGbaBranch = 0xEA, kGbaMark = 0x96;

uint32_t word(const std::vector<uint8_t>& image, size_t at) { return image[at] | static_cast<uint32_t>(image[at + 1]) << 8; }

bool namesChecksumAt(const std::vector<uint8_t>& image, size_t at) {
    return at + 4 <= image.size() && (word(image, at) ^ word(image, at + 2)) == 0xFFFF;
}

bool isSnesImage(const std::vector<uint8_t>& image) {
    if (image.empty() || image.size() % kSnesBank != 0) return false;
    if (std::equal(std::begin(kNesStart), std::end(kNesStart), image.begin())) return false;
    if (image[kGbaBranchAt] == kGbaBranch && image[kGbaMarkAt] == kGbaMark) return false;
    return std::any_of(std::begin(kSnesComplements), std::end(kSnesComplements), [&](size_t at) { return namesChecksumAt(image, at); });
}

// The sum of `size` bytes, repeated until they fill `whole`, a power of two: the console sees an odd size like that.
uint32_t mirroredSum(const uint8_t* bytes, size_t size, size_t whole) {
    if (size == 0) return 0;
    if (size == whole) return std::accumulate(bytes, bytes + size, uint32_t{0});
    const size_t half = whole / 2;
    if (size <= half) return 2 * mirroredSum(bytes, size, half);
    return std::accumulate(bytes, bytes + half, uint32_t{0}) + mirroredSum(bytes + half, size - half, half);
}

// Whether a patched SNES image names its own checksum and got it from the patch. One that it already had proves nothing:
// a patch in the wrong place can leave the image almost as it was.
bool bringsOwnChecksum(const std::vector<uint8_t>& image, const std::vector<uint8_t>& before) {
    const uint32_t sum = mirroredSum(image.data(), image.size(), std::bit_ceil(image.size())) & 0xFFFF;
    return std::any_of(std::begin(kSnesComplements), std::end(kSnesComplements), [&](size_t at) {
        return namesChecksumAt(image, at) && word(image, at + 2) == sum && (at + 4 > before.size() || word(image, at + 2) != word(before, at + 2));
    });
}

// The image with the pieces written, all of them `header` bytes further to the front. Empty when it would be too large.
std::vector<uint8_t> withPieces(const std::vector<uint8_t>& image, const std::vector<uint8_t>& patch, const IpsPatch& ips, size_t header) {
    size_t size = image.size();
    for (const Piece& piece : ips.pieces) {
        if (piece.offset + piece.length > header) size = std::max(size, piece.offset + piece.length - header);
    }
    if (size > kLargestImage) return {};
    std::vector<uint8_t> patched = image;
    patched.resize(size, 0);
    for (const Piece& piece : ips.pieces) {
        for (size_t k = 0; k < piece.length; ++k) {
            if (piece.offset + k >= header) patched[piece.offset + k - header] = pieceByte(patch, piece, k);
        }
    }
    if (ips.cutTo > header && ips.cutTo - header < patched.size()) patched.resize(ips.cutTo - header);
    return patched;
}

// What the offsets of an IPS patch count from: the image, or a file with the bytes of an old copier in front. The patch
// does not say. Unknown when nothing in an SNES game tells it; games of other consoles never had such bytes.
enum class IpsPlace { Plain, BehindHeader, Unknown };

// Only what cannot be chance decides: the checksum an SNES game names of itself when the patch writes it, and a new length that is a whole number
// of banks. Counting bytes the image already has does not: filled stretches and moved data look the same as a header.
IpsPlace placeOf(const std::vector<uint8_t>& image, const IpsPatch& ips, const std::vector<uint8_t>& plain, const std::vector<uint8_t>& moved) {
    if (!isSnesImage(image)) return IpsPlace::Plain;
    const bool plainRight = bringsOwnChecksum(plain, image), movedRight = bringsOwnChecksum(moved, image);
    if (plainRight != movedRight) return plainRight ? IpsPlace::Plain : IpsPlace::BehindHeader;
    size_t end = ips.cutTo;
    if (end == 0) {
        for (const Piece& piece : ips.pieces) end = std::max(end, piece.offset + piece.length);
        if (end <= image.size() + kCopierHeader) return IpsPlace::Unknown;
    }
    if (end % kSnesBank == 0) return IpsPlace::Plain;
    return end % kSnesBank == kCopierHeader ? IpsPlace::BehindHeader : IpsPlace::Unknown;
}

bool applyIps(std::vector<uint8_t>& image, const std::vector<uint8_t>& patch, std::string& problem) {
    IpsPatch ips;
    if (!readIps(patch, ips) || ips.pieces.empty()) {
        problem = tr("der Patch ist beschädigt");
        return false;
    }
    if (ips.tooBig) {
        problem = tr("der Patch ist für ein größeres Spiel");
        return false;
    }
    std::vector<uint8_t> patched = withPieces(image, patch, ips, 0);
    std::vector<uint8_t> moved = withPieces(image, patch, ips, kCopierHeader);
    if (placeOf(image, ips, patched, moved) == IpsPlace::BehindHeader) patched = std::move(moved);
    if (patched.empty()) {
        problem = tr("der Patch ist für ein größeres Spiel");
        return false;
    }
    image = std::move(patched);
    return true;
}

// --- BPS -------------------------------------------------------------------------

constexpr char kBpsStart[] = "BPS1";
constexpr size_t kBpsStartBytes = 4;
constexpr size_t kBpsEndBytes = 12;   // checksums of source, target and patch
constexpr size_t kBpsLeastBytes = kBpsStartBytes + 3 + kBpsEndBytes;   // three sizes of one byte each
constexpr int kBpsNumberBytes = 9;
enum BpsAction : uint64_t { kSourceRead, kTargetRead, kSourceCopy, kTargetCopy };

uint32_t little32(const std::vector<uint8_t>& bytes, size_t at) {
    return static_cast<uint32_t>(bytes[at]) | (static_cast<uint32_t>(bytes[at + 1]) << 8) | (static_cast<uint32_t>(bytes[at + 2]) << 16) | (static_cast<uint32_t>(bytes[at + 3]) << 24);
}

class BpsReader {
public:
    explicit BpsReader(const std::vector<uint8_t>& patch) : patch_(patch), end_(patch.size() - kBpsEndBytes) {}
    bool more() const { return good_ && at_ < end_; }
    bool good() const { return good_; }
    size_t position() const { return at_; }
    uint8_t byte() {
        if (at_ >= end_) {
            good_ = false;
            return 0;
        }
        return patch_[at_++];
    }
    uint64_t number() {
        uint64_t value = 0;
        uint64_t shift = 1;
        for (int k = 0; k < kBpsNumberBytes && good_; ++k) {
            const uint8_t part = byte();
            value += (part & 0x7F) * shift;
            if ((part & 0x80) != 0) return value;
            shift <<= 7;
            value += shift;
        }
        good_ = false;
        return value;
    }
    int64_t signedNumber() {
        const uint64_t value = number();
        return (value & 1) != 0 ? -static_cast<int64_t>(value >> 1) : static_cast<int64_t>(value >> 1);
    }
    void skip(uint64_t count) {
        if (count > end_ - at_) good_ = false;
        else at_ += static_cast<size_t>(count);
    }

private:
    const std::vector<uint8_t>& patch_;
    size_t at_ = kBpsStartBytes;
    size_t end_ = 0;
    bool good_ = true;
};

// Carries out the actions of a patch. False when they reach outside.
bool buildTarget(const std::vector<uint8_t>& source, BpsReader& reader, size_t size, std::vector<uint8_t>& target) {
    target.clear();
    target.reserve(size);
    int64_t sourceAt = 0;
    int64_t targetAt = 0;
    while (reader.more()) {
        const uint64_t command = reader.number();
        const uint64_t length = (command >> 2) + 1;
        if (!reader.good() || length > size - target.size()) return false;
        const uint64_t action = command & 3;
        // Positions are checked after every step, so the sums cannot run away.
        if (action == kSourceCopy) {
            sourceAt += reader.signedNumber();
            if (sourceAt < 0 || sourceAt > static_cast<int64_t>(source.size())) return false;
        }
        if (action == kTargetCopy) {
            targetAt += reader.signedNumber();
            if (targetAt < 0 || targetAt > static_cast<int64_t>(target.size())) return false;
        }
        for (uint64_t k = 0; k < length && reader.good(); ++k) {
            if (action == kTargetRead) {
                target.push_back(reader.byte());
                continue;
            }
            const std::vector<uint8_t>& from = action == kTargetCopy ? target : source;
            const int64_t at = action == kSourceRead ? static_cast<int64_t>(target.size()) : action == kSourceCopy ? sourceAt++ : targetAt++;
            if (at < 0 || at >= static_cast<int64_t>(from.size())) return false;
            target.push_back(from[static_cast<size_t>(at)]);
        }
    }
    return reader.good() && target.size() == size;
}

bool applyBps(std::vector<uint8_t>& image, const std::vector<uint8_t>& patch, std::string& problem) {
    BpsHeader header;
    if (!readBpsHeader(patch, header) || !header.patchChecksumOk || header.targetSize > kLargestImage) {
        problem = tr("der Patch ist beschädigt");
        return false;
    }
    if (header.sourceSize != image.size() || crc32(image) != header.sourceChecksum) {
        problem = tr("der Patch ist für eine andere ROM");
        return false;
    }
    BpsReader reader(patch);
    reader.number();
    reader.number();
    reader.skip(reader.number());
    std::vector<uint8_t> target;
    if (!buildTarget(image, reader, static_cast<size_t>(header.targetSize), target) || crc32(target) != header.targetChecksum) {
        problem = tr("der Patch ist beschädigt");
        return false;
    }
    image = std::move(target);
    return true;
}

// --- writing BPS -----------------------------------------------------------------

void put32(std::vector<uint8_t>& out, uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<uint8_t>(value >> shift));
}

void putNumber(std::vector<uint8_t>& out, uint64_t value) {
    for (;;) {
        const uint8_t part = value & 0x7F;
        value >>= 7;
        if (value == 0) {
            out.push_back(part | 0x80);
            return;
        }
        out.push_back(part);
        --value;
    }
}

constexpr size_t kGroup = 8;                  // bytes that find a place to copy from
constexpr int kBucketBits = 22;
constexpr size_t kMostCandidates = 48;        // places looked at for one position
constexpr size_t kCopyCost = 3;               // bytes an action with a position costs at most

// Positions of an image by their first eight bytes.
class GroupIndex {
public:
    explicit GroupIndex(size_t size) : head_(size_t{1} << kBucketBits, -1), next_(size, -1) {}
    static uint32_t key(const uint8_t* at) {
        uint64_t value;
        std::memcpy(&value, at, kGroup);
        return static_cast<uint32_t>((value * 0x9E3779B97F4A7C15ull) >> (64 - kBucketBits));
    }
    void add(const std::vector<uint8_t>& bytes, size_t at) {
        if (at + kGroup > bytes.size()) return;
        const uint32_t bucket = key(&bytes[at]);
        next_[at] = head_[bucket];
        head_[bucket] = static_cast<int32_t>(at);
    }
    // The longest stretch of `bytes` starting at `at` found in `within`; near `prefer` on a tie.
    void longest(const std::vector<uint8_t>& within, const std::vector<uint8_t>& bytes, size_t at, size_t limit, int64_t prefer, size_t& length, int64_t& where) const {
        length = 0;
        where = 0;
        if (at + kGroup > bytes.size()) return;
        int32_t candidate = head_[key(&bytes[at])];
        for (size_t tried = 0; candidate >= 0 && tried < kMostCandidates; candidate = next_[static_cast<size_t>(candidate)], ++tried) {
            const size_t from = static_cast<size_t>(candidate);
            if (from >= limit) continue;
            size_t same = 0;
            while (at + same < bytes.size() && from + same < within.size() && bytes[at + same] == within[from + same]) ++same;
            const auto distance = [&](int64_t p) { return p > prefer ? p - prefer : prefer - p; };
            if (same > length || (same == length && same > 0 && distance(candidate) < distance(where))) {
                length = same;
                where = candidate;
            }
        }
    }

private:
    std::vector<int32_t> head_;
    std::vector<int32_t> next_;
};

} // namespace

bool readBpsHeader(const std::vector<uint8_t>& patch, BpsHeader& header) {
    header = BpsHeader();
    if (patch.size() < kBpsLeastBytes || std::memcmp(patch.data(), kBpsStart, kBpsStartBytes) != 0) return false;
    BpsReader reader(patch);
    header.sourceSize = reader.number();
    header.targetSize = reader.number();
    const uint64_t metadataSize = reader.number();
    const size_t metadataAt = reader.position();
    reader.skip(metadataSize);
    if (!reader.good()) return false;
    header.metadata.assign(patch.begin() + static_cast<std::ptrdiff_t>(metadataAt), patch.begin() + static_cast<std::ptrdiff_t>(metadataAt + metadataSize));
    header.sourceChecksum = little32(patch, patch.size() - kBpsEndBytes);
    header.targetChecksum = little32(patch, patch.size() - 8);
    header.patchChecksumOk = crc32(patch.data(), patch.size() - 4) == little32(patch, patch.size() - 4);
    return true;
}

uint64_t bpsOwnBytes(const std::vector<uint8_t>& patch) {
    BpsHeader header;
    if (!readBpsHeader(patch, header)) return 0;
    BpsReader reader(patch);
    reader.number();
    reader.number();
    reader.skip(reader.number());
    uint64_t own = 0;
    while (reader.more()) {
        const uint64_t command = reader.number();
        const uint64_t length = (command >> 2) + 1;
        const uint64_t action = command & 3;
        if (action == kTargetRead) reader.skip(length);
        else if (action != kSourceRead) reader.number();
        if (action == kTargetRead && reader.good()) own += length;
    }
    return own;
}

bool ipsWellFormed(const std::vector<uint8_t>& patch) {
    IpsPatch ips;
    return patchFormat(patch) == PatchFormat::Ips && readIps(patch, ips) && !ips.pieces.empty() && !ips.tooBig;
}

uint32_t crc32(const uint8_t* bytes, size_t size) {
    static const std::array<uint32_t, 256> table = [] {
        constexpr uint32_t kPolynomial = 0xEDB88320;
        std::array<uint32_t, 256> made{};
        for (uint32_t k = 0; k < 256; ++k) {
            uint32_t value = k;
            for (int bit = 0; bit < 8; ++bit) value = (value & 1) != 0 ? (value >> 1) ^ kPolynomial : value >> 1;
            made[k] = value;
        }
        return made;
    }();
    uint32_t value = 0xFFFFFFFF;
    for (size_t k = 0; k < size; ++k) value = table[(value ^ bytes[k]) & 0xFF] ^ (value >> 8);
    return ~value;
}

PatchFormat patchFormat(const std::vector<uint8_t>& patch) {
    constexpr char kUpsStart[] = "UPS1";
    constexpr uint8_t kXdeltaStart[] = {0xD6, 0xC3, 0xC4};
    const auto starts = [&](const void* mark, size_t size) { return patch.size() >= size && std::memcmp(patch.data(), mark, size) == 0; };
    if (starts(kIpsStart, kIpsStartBytes)) return PatchFormat::Ips;
    if (starts(kBpsStart, kBpsStartBytes)) return PatchFormat::Bps;
    if (starts(kUpsStart, sizeof(kUpsStart) - 1)) return PatchFormat::Ups;
    if (starts(kXdeltaStart, sizeof(kXdeltaStart))) return PatchFormat::Xdelta;
    return PatchFormat::None;
}

bool ipsProvesGame(const std::vector<uint8_t>& image, const std::vector<uint8_t>& patch) {
    std::vector<uint8_t> patched = image;
    std::string ignored;
    return patchFormat(patch) == PatchFormat::Ips && isSnesImage(image) && applyIps(patched, patch, ignored) && bringsOwnChecksum(patched, image);
}

bool applyPatch(std::vector<uint8_t>& image, const std::vector<uint8_t>& patch, std::string& problem) {
    switch (patchFormat(patch)) {
        case PatchFormat::Ips: return applyIps(image, patch, problem);
        case PatchFormat::Bps: return applyBps(image, patch, problem);
        default: break;
    }
    problem = tr("die Datei ist kein IPS- oder BPS-Patch");
    return false;
}

std::vector<uint8_t> makePatch(const std::vector<uint8_t>& from, const std::vector<uint8_t>& to, const std::string& metadata) {
    constexpr size_t kShortestRead = 8;   // unchanged bytes worth an action of their own
    std::vector<uint8_t> out(kBpsStart, kBpsStart + kBpsStartBytes);
    putNumber(out, from.size());
    putNumber(out, to.size());
    putNumber(out, metadata.size());
    out.insert(out.end(), metadata.begin(), metadata.end());

    GroupIndex sourceIndex(from.size());
    for (size_t at = 0; at < from.size(); ++at) sourceIndex.add(from, at);
    GroupIndex targetIndex(to.size());
    size_t indexed = 0;

    const auto action = [&](BpsAction kind, size_t length) { putNumber(out, ((static_cast<uint64_t>(length) - 1) << 2) | kind); };
    const auto relative = [&](int64_t step) { putNumber(out, (static_cast<uint64_t>(step < 0 ? -step : step) << 1) | (step < 0 ? 1 : 0)); };
    size_t literal = 0;                   // first byte of the target not yet written
    const auto flush = [&](size_t end) {
        if (end > literal) {
            action(kTargetRead, end - literal);
            out.insert(out.end(), to.begin() + static_cast<std::ptrdiff_t>(literal), to.begin() + static_cast<std::ptrdiff_t>(end));
        }
        literal = end;
    };
    int64_t sourceAt = 0;                 // where the last copy from the source ended
    int64_t targetAt = 0;                 // the same within the target

    for (size_t at = 0; at < to.size();) {
        size_t same = 0;
        while (at + same < to.size() && at + same < from.size() && to[at + same] == from[at + same]) ++same;
        size_t fromSource = 0;
        int64_t sourcePlace = 0;
        sourceIndex.longest(from, to, at, from.size(), sourceAt, fromSource, sourcePlace);
        while (indexed < at) targetIndex.add(to, indexed++);
        size_t fromTarget = 0;
        int64_t targetPlace = 0;
        targetIndex.longest(to, to, at, at, targetAt, fromTarget, targetPlace);
        // A run of one value copies from the byte before it, overlapping itself.
        size_t run = 0;
        if (at > 0) {
            while (at + run < to.size() && to[at + run] == to[at - 1]) ++run;
            if (run > fromTarget) {
                fromTarget = run;
                targetPlace = static_cast<int64_t>(at) - 1;
            }
        }
        const bool readOk = same >= kShortestRead || (same > 0 && at + same == to.size());
        const size_t readScore = readOk ? same : 0;
        const size_t sourceScore = fromSource >= kGroup ? fromSource - kCopyCost : 0;
        const size_t targetScore = fromTarget >= kGroup ? fromTarget - kCopyCost : 0;
        if (readScore == 0 && sourceScore == 0 && targetScore == 0) {
            ++at;
            continue;
        }
        flush(at);
        if (readScore >= sourceScore && readScore >= targetScore) {
            action(kSourceRead, same);
            at += same;
        } else if (sourceScore >= targetScore) {
            action(kSourceCopy, fromSource);
            relative(sourcePlace - sourceAt);
            sourceAt = sourcePlace + static_cast<int64_t>(fromSource);
            at += fromSource;
        } else {
            action(kTargetCopy, fromTarget);
            relative(targetPlace - targetAt);
            targetAt = targetPlace + static_cast<int64_t>(fromTarget);
            at += fromTarget;
        }
        literal = at;
    }
    flush(to.size());
    put32(out, crc32(from));
    put32(out, crc32(to));
    put32(out, crc32(out));
    return out;
}

std::vector<uint8_t> cartridgeImage(std::vector<uint8_t> file, uint32_t wanted) {
    if (!mayHaveCopierHeader(file) || crc32(file) == wanted || crc32(file.data() + kCopierHeader, file.size() - kCopierHeader) != wanted) return file;
    return withoutCopierHeader(std::move(file));
}

std::vector<uint8_t> cartridgeImage(std::vector<uint8_t> file) {
    if (!mayHaveCopierHeader(file)) return file;
    const uint8_t* rest = file.data() + kCopierHeader;
    const size_t size = file.size() - kCopierHeader;
    const uint32_t checksum = crc32(rest, size);
    const bool original = checksum == kOriginalChecksum || checksum == kStandaloneOriginalChecksum || checksum == kNesOriginalChecksum || checksum == kGbaOriginalChecksum;
    if (!original && (headerInOrder(file.data(), file.size()) || !headerInOrder(rest, size))) return file;
    return withoutCopierHeader(std::move(file));
}

} // namespace core
} // namespace smas
