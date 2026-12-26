// Checks of the patcher core: patch files in and out, the verdicts about ROM and patch, lists of patches, writing the
// result, hostile files, and the colours of the windows.
//
// Usage: patcher_check [--rom <rom>] [--fixtures <folder>] [--only <part>]
//        With --rom the relocation is measured on the real image too. With --fixtures the patches for the
//        window checks are written there (they hold differences only). The parts, which can run side by side:
//        trips, edits, core, lists, hostile, real.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "../src/core/Patch.h"
#include "../src/i18n/I18n.h"
#include "../src/patcher/Palette.h"
#include "../src/patcher/PatchFiles.h"
#include "../src/patcher/PatchJob.h"
#include "../src/patcher/PatchList.h"
#include "../src/patcher/PatchPackage.h"

using namespace smas;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

namespace {

int gChecks = 0;
int gFailed = 0;

void check(bool good, const std::string& what) {
    ++gChecks;
    if (!good) ++gFailed;
    std::printf("%s: %s\n", good ? "ok" : "FAIL", what.c_str());
}

// --- test images -------------------------------------------------------------------

constexpr size_t kImageSize = 0x400000;
constexpr size_t kBlock = 256;

// An image with the look of a game: stretches of noise between stretches of one value.
Bytes makeImage(uint32_t seed, size_t size = kImageSize) {
    std::mt19937 random(seed);
    Bytes image(size, 0);
    for (size_t at = 0; at < size; at += kBlock) {
        const bool noise = (random() & 3) != 0;
        const uint8_t fill = static_cast<uint8_t>(random());
        for (size_t k = at; k < std::min(size, at + kBlock); ++k) image[k] = noise ? static_cast<uint8_t>(random()) : fill;
    }
    return image;
}

Bytes noise(uint32_t seed, size_t size) {
    std::mt19937 random(seed);
    Bytes out(size);
    for (uint8_t& byte : out) byte = static_cast<uint8_t>(random());
    return out;
}

// --- a reader of BPS files that shares no code with the writer --------------------

struct Stats {
    size_t read = 0, literal = 0, sourceCopy = 0, targetCopy = 0;
    size_t literalOriginal = 0;     // written bytes that lie in a stretch of 16 or more the source has
    size_t actions = 0;
    bool whole = false;
};

uint64_t takeNumber(const Bytes& p, size_t& at) {
    uint64_t value = 0, shift = 1;
    for (;;) {
        const uint8_t x = p[at++];
        value += (x & 0x7F) * shift;
        if (x & 0x80) break;
        shift <<= 7;
        value += shift;
    }
    return value;
}

uint64_t gramHash(const uint8_t* at) {
    uint64_t h = 1469598103934665603ull;
    for (int k = 0; k < 16; ++k) h = (h ^ at[k]) * 1099511628211ull;
    return h;
}

Stats analyse(const Bytes& from, const Bytes& to, const Bytes& patch) {
    Stats stats;
    std::vector<uint64_t> grams;
    // Stretches of one value are not worth copying from anywhere; they count as repeats.
    const auto constant = [](const uint8_t* at) {
        for (int k = 1; k < 16; ++k) {
            if (at[k] != at[0]) return false;
        }
        return true;
    };
    for (size_t at = 0; at + 16 <= from.size(); ++at) {
        if (!constant(&from[at])) grams.push_back(gramHash(&from[at]));
    }
    std::sort(grams.begin(), grams.end());
    size_t at = 4;
    takeNumber(patch, at);
    takeNumber(patch, at);
    at += takeNumber(patch, at);
    size_t position = 0;
    const size_t end = patch.size() - 12;
    while (at < end) {
        const uint64_t command = takeNumber(patch, at);
        const size_t length = static_cast<size_t>(command >> 2) + 1;
        ++stats.actions;
        switch (command & 3) {
            case 0: stats.read += length; break;
            case 1:
                stats.literal += length;
                // Only stretches wholly inside this action count: a lone changed byte is not copyable data.
                {
                    std::vector<char> covered(length, 0);
                    for (size_t k = 0; k + 16 <= length; ++k) {
                        if (!constant(&to[position + k]) && std::binary_search(grams.begin(), grams.end(), gramHash(&to[position + k]))) std::fill(covered.begin() + static_cast<std::ptrdiff_t>(k), covered.begin() + static_cast<std::ptrdiff_t>(k + 16), 1);
                    }
                    stats.literalOriginal += static_cast<size_t>(std::count(covered.begin(), covered.end(), 1));
                }
                at += length;
                break;
            case 2: takeNumber(patch, at); stats.sourceCopy += length; break;
            default: takeNumber(patch, at); stats.targetCopy += length; break;
        }
        position += length;
    }
    stats.whole = position == to.size() && at == end;
    return stats;
}

// --- cases -------------------------------------------------------------------------

struct Case {
    std::string name;
    Bytes to;
    size_t mostPatchBytes;      // what a good writer needs at most
    size_t mostOriginal;        // original bytes it may write out
};

std::vector<Case> makeCases(const Bytes& from) {
    std::vector<Case> cases;
    const auto add = [&](const std::string& name, Bytes to, size_t mostPatch, size_t mostOriginal) { cases.push_back({name, std::move(to), mostPatch, mostOriginal}); };
    add("unchanged", from, 64, 0);
    {
        Bytes to = from;
        for (size_t k = 0; k < 40; ++k) to[0x1000 + k * 977] ^= 0x5A;
        add("scattered bytes", to, 400, 0);
    }
    {
        Bytes to = from;
        const Bytes fresh = noise(7, 3000);
        std::copy(fresh.begin(), fresh.end(), to.begin() + 0x20000);
        add("new data of 3000 bytes", to, 3200, 0);
    }
    {
        Bytes to(from.begin(), from.begin() + 0x1000);
        const Bytes fresh = noise(8, 100);
        to.insert(to.end(), fresh.begin(), fresh.end());
        to.insert(to.end(), from.begin() + 0x1000, from.end());
        add("100 bytes inserted, the rest shifts", to, 300, 0);
    }
    {
        Bytes to(from.begin(), from.begin() + 0x1000);
        to.insert(to.end(), from.begin() + 0x1800, from.end());
        add("2048 bytes removed, the rest shifts", to, 200, 0);
    }
    {
        // A level that moved: its bytes stand at a new place, a few pointer bytes change.
        Bytes to = from;
        constexpr size_t kLevel = 6000;
        constexpr size_t kOld = 0x100000, kNew = 0x300000;
        std::fill(to.begin() + static_cast<std::ptrdiff_t>(kNew), to.begin() + static_cast<std::ptrdiff_t>(kNew + kLevel), 0);
        const Bytes level(from.begin() + static_cast<std::ptrdiff_t>(kOld), from.begin() + static_cast<std::ptrdiff_t>(kOld + kLevel));
        std::copy(level.begin(), level.end(), to.begin() + static_cast<std::ptrdiff_t>(kNew));
        to[0x1234] = 0x00;
        to[0x1235] = 0x00;
        to[0x1236] = 0x30;
        add("a level moved to another place", to, 120, 0);
    }
    {
        // A moved level that is also changed a little at its new place.
        Bytes to = from;
        constexpr size_t kLevel = 6000;
        std::copy(from.begin() + 0x100000, from.begin() + 0x100000 + kLevel, to.begin() + 0x300000);
        to[0x300000 + 100] ^= 0xFF;
        to[0x300000 + 3000] ^= 0xFF;
        add("a moved level changed on the way", to, 160, 0);
    }
    {
        Bytes to = from;
        std::copy(from.begin() + 0x50000, from.begin() + 0x50000 + 20000, to.begin() + 0x200000);
        std::copy(from.begin() + 0x50000, from.begin() + 0x50000 + 20000, to.begin() + 0x200000 + 20000);
        add("one block copied twice", to, 160, 0);
    }
    {
        Bytes to = from;
        const Bytes fresh = noise(9, 5000);
        std::copy(fresh.begin(), fresh.end(), to.begin() + 0x30000);
        std::copy(fresh.begin(), fresh.end(), to.begin() + 0x31000 + 5000);
        add("new data used twice", to, 5400, 0);
    }
    {
        Bytes to = from;
        std::fill(to.begin() + 0x60000, to.begin() + 0x60000 + 50000, 0xAB);
        add("a long run of one value", to, 100, 0);
    }
    {
        Bytes to = from;
        const Bytes fresh = noise(10, 70000);
        to.insert(to.end(), fresh.begin(), fresh.end());
        add("the image grows at the end", to, 70200, 0);
    }
    add("the image shrinks", Bytes(from.begin(), from.begin() + 0x3F0000), 100, 0);
    add("a different image of the same size", makeImage(99), 0, ~size_t{0});
    add("an empty result", Bytes(), 64, 0);
    return cases;
}

// --- tiny PNG for the packages -----------------------------------------------------

void put32be(Bytes& out, uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(value >> shift));
}

void pngChunk(Bytes& png, const char* kind, const Bytes& body) {
    put32be(png, static_cast<uint32_t>(body.size()));
    Bytes typed(kind, kind + 4);
    typed.insert(typed.end(), body.begin(), body.end());
    png.insert(png.end(), typed.begin(), typed.end());
    put32be(png, core::crc32(typed));
}

// A true PNG file whose picture is stored without compression, so that no zlib is needed.
Bytes previewPng(int width, int height) {
    Bytes raw;
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        for (int x = 0; x < width; ++x) raw.insert(raw.end(), {static_cast<uint8_t>(x * 255 / width), static_cast<uint8_t>(y * 255 / height), 0x80});
    }
    constexpr size_t kStoredBlock = 65535;
    Bytes zlib = {0x78, 0x01};
    for (size_t at = 0; at < raw.size(); at += kStoredBlock) {
        const size_t length = std::min(kStoredBlock, raw.size() - at);
        zlib.push_back(at + length == raw.size() ? 1 : 0);
        zlib.insert(zlib.end(), {static_cast<uint8_t>(length), static_cast<uint8_t>(length >> 8), static_cast<uint8_t>(~length), static_cast<uint8_t>(~length >> 8)});
        zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(at), raw.begin() + static_cast<std::ptrdiff_t>(at + length));
    }
    uint32_t a = 1, b = 0;
    for (uint8_t byte : raw) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    put32be(zlib, (b << 16) | a);
    Bytes png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    Bytes header;
    put32be(header, static_cast<uint32_t>(width));
    put32be(header, static_cast<uint32_t>(height));
    header.insert(header.end(), {8, 2, 0, 0, 0});
    pngChunk(png, "IHDR", header);
    pngChunk(png, "IDAT", zlib);
    pngChunk(png, "IEND", Bytes());
    return png;
}

// The image with a header of an old copier in front.
Bytes withHeader(const Bytes& image) {
    Bytes out(core::kCopierHeader + image.size(), 0xAA);
    std::copy(image.begin(), image.end(), out.begin() + static_cast<std::ptrdiff_t>(core::kCopierHeader));
    return out;
}

// Files that only look as if an old copier had put its bytes in front.
void checkCopierHeader(const Bytes& from, const Bytes& patch, patcher::PatchInfo info) {
    info.sourceChecksum = core::crc32(from);
    const auto refused = [&](const Bytes& file, const Bytes& with) {
        const patcher::Outcome outcome = patcher::applyJob(file, with, "");
        return !outcome.ok && outcome.rom.empty() && !outcome.text.empty();
    };
    Bytes damaged = withHeader(from);
    damaged[core::kCopierHeader + from.size() / 2] ^= 1;
    check(refused(damaged, patch), "one changed byte behind the header is refused");
    check(refused(withHeader(damaged), patch), "two headers are refused");
    Bytes behind = from;
    behind.resize(from.size() + core::kCopierHeader, 0xAA);
    check(refused(behind, patch), "512 bytes behind the image are no header");
    Bytes shorter = withHeader(from);
    shorter.erase(shorter.begin());
    check(refused(shorter, patch), "nor are 511 in front");
    // a patch for the whole file with the header: it is applied to exactly that
    const Bytes headered = withHeader(from);
    Bytes changed = headered;
    changed[0x40] ^= 0xFF;
    changed[core::kCopierHeader + 0x40] ^= 0xFF;
    const Bytes whole = core::makePatch(headered, changed);
    const patcher::PatchInfo about = patcher::inspectPatch(whole, "");
    const patcher::Outcome outcome = patcher::applyJob(headered, whole, "");
    check(outcome.ok && outcome.rom == changed && !patcher::inspectRom(headered, whole, about).hasCopierHeader, "a patch made for the file with the header keeps the header");
    check(refused(from, whole), "and refuses the image without it");
    check(patcher::inspectRom(withHeader(outcome.rom), whole, about).mark == patcher::Mark::Bad, "a patched file is not patched again");
}

// A folder of its own for one check, gone when the check ends.
class ScratchFolder {
public:
    explicit ScratchFolder(const std::string& name)
        : path_(fs::temp_directory_path() / ("patcher_check_" + name + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        fs::create_directories(path_);
    }
    ~ScratchFolder() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    ScratchFolder(const ScratchFolder&) = delete;
    ScratchFolder& operator=(const ScratchFolder&) = delete;

    const fs::path& path() const { return path_; }
    std::string text() const { return path_.string(); }
    std::string put(const std::string& name, const Bytes& bytes) const {
        std::ofstream(path_ / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return (path_ / name).string();
    }
    Bytes get(const std::string& name) const {
        std::ifstream in(path_ / name, std::ios::binary);
        return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

private:
    fs::path path_;
};

// --- helpers for hostile input -------------------------------------------------------

// Sets the last four bytes of a BPS file so that its own checksum holds again.
void sealBps(Bytes& patch) {
    if (patch.size() < 20) return;
    const uint32_t sum = core::crc32(patch.data(), patch.size() - 4);
    for (int k = 0; k < 4; ++k) patch[patch.size() - 4 + static_cast<size_t>(k)] = static_cast<uint8_t>(sum >> (8 * k));
}

double seconds(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - since).count();
}

// --- parts of the check ---------------------------------------------------------------

void checkRoundTrips(const Bytes& from) {
    for (const Case& one : makeCases(from)) {
        const auto start = std::chrono::steady_clock::now();
        const Bytes patch = core::makePatch(from, one.to);
        const double took = seconds(start);
        Bytes image = from;
        std::string problem;
        const bool applied = core::applyPatch(image, patch, problem);
        check(applied && image == one.to, "round trip: " + one.name + " " + problem);
        const Stats stats = analyse(from, one.to, patch);
        check(stats.whole, "round trip: " + one.name + ": a second reader finds the same size (" + std::to_string(stats.actions) + " actions)");
        check(patch.size() <= one.mostPatchBytes || one.mostPatchBytes == 0, "size: " + one.name + ": " + std::to_string(patch.size()) + " bytes of at most " + std::to_string(one.mostPatchBytes));
        check(stats.literalOriginal <= one.mostOriginal, "original bytes in the patch: " + one.name + ": " + std::to_string(stats.literalOriginal) + " of " + std::to_string(stats.literal) + " written out");
        check(took < 20.0, "time: " + one.name + ": " + std::to_string(took) + " s");
    }
}

void checkRandomEdits() {
    std::mt19937 random(2024);
    int bad = 0;
    constexpr int kRuns = 400;
    for (int run = 0; run < kRuns; ++run) {
        const size_t size = random() % 6000;
        Bytes from = makeImage(random(), std::max<size_t>(size, 1));
        from.resize(size);
        Bytes to = from;
        const int edits = 1 + static_cast<int>(random() % 5);
        for (int edit = 0; edit < edits; ++edit) {
            const size_t at = to.empty() ? 0 : random() % to.size();
            const size_t length = 1 + random() % 300;
            switch (random() % 6) {
                case 0: for (size_t k = at; k < std::min(to.size(), at + length); ++k) to[k] = static_cast<uint8_t>(random()); break;
                case 1: to.insert(to.begin() + static_cast<std::ptrdiff_t>(at), length, static_cast<uint8_t>(random())); break;
                case 2: to.erase(to.begin() + static_cast<std::ptrdiff_t>(at), to.begin() + static_cast<std::ptrdiff_t>(std::min(to.size(), at + length))); break;
                case 3: {
                    const Bytes piece = noise(random(), length);
                    to.insert(to.begin() + static_cast<std::ptrdiff_t>(at), piece.begin(), piece.end());
                    break;
                }
                case 4: {
                    const size_t source = to.empty() ? 0 : random() % to.size();
                    const Bytes piece(to.begin() + static_cast<std::ptrdiff_t>(source), to.begin() + static_cast<std::ptrdiff_t>(std::min(to.size(), source + length)));
                    to.insert(to.begin() + static_cast<std::ptrdiff_t>(at), piece.begin(), piece.end());
                    break;
                }
                default: to.resize(to.size() + length, static_cast<uint8_t>(random())); break;
            }
        }
        Bytes image = from;
        std::string problem;
        if (!core::applyPatch(image, core::makePatch(from, to), problem) || image != to) ++bad;
    }
    check(bad == 0, "round trip of " + std::to_string(kRuns) + " random edits of small images, failures: " + std::to_string(bad));
}

// An IPS file as the usual tools write it: where the files differ, with short equal stretches in between.
Bytes makeIps(const Bytes& from, const Bytes& to) {
    constexpr size_t kGap = 5, kLongest = 0xFFFF;
    Bytes ips = {'P', 'A', 'T', 'C', 'H'};
    const auto differs = [&](size_t at) { return at >= from.size() || from[at] != to[at]; };
    for (size_t at = 0; at < to.size(); ++at) {
        if (!differs(at)) continue;
        size_t end = at + 1;
        for (size_t k = end; k < to.size() && k < end + kGap && k - at < kLongest; ++k) {
            if (differs(k)) end = k + 1;
        }
        const size_t length = end - at;
        for (const size_t value : {at >> 16, at >> 8, at, length >> 8, length}) ips.push_back(static_cast<uint8_t>(value));
        ips.insert(ips.end(), to.begin() + static_cast<std::ptrdiff_t>(at), to.begin() + static_cast<std::ptrdiff_t>(end));
        at = end - 1;
    }
    ips.insert(ips.end(), {'E', 'O', 'F'});
    return ips;
}

// Writes the checksum of an SNES image into it. For sizes that are a power of two, or that and a quarter of it.
Bytes withOwnChecksum(Bytes image) {
    constexpr size_t kAt = 0x7FDC;
    size_t whole = 1;
    while (whole * 2 <= image.size()) whole *= 2;
    const size_t rest = image.size() - whole;
    std::copy_n(std::array<uint8_t, 4>{0xFF, 0xFF, 0, 0}.begin(), 4, image.begin() + kAt);
    uint32_t sum = 0;
    for (size_t k = 0; k < image.size(); ++k) sum += image[k] * static_cast<uint32_t>(k < whole ? 1 : whole / rest);
    for (int k = 0; k < 2; ++k) {
        image[kAt + 2 + k] = static_cast<uint8_t>(sum >> 8 * k);
        image[kAt + k] = static_cast<uint8_t>(~sum >> 8 * k);
    }
    return image;
}

// Free space, filled with 0xFF, right behind zeros of the same length as an old copier's header.
constexpr size_t kZerosAt = 0x4000, kFreeAt = kZerosAt + core::kCopierHeader, kFreeBytes = 0x400;
Bytes withFreeSpace(Bytes image) {
    std::fill_n(image.begin() + kZerosAt, core::kCopierHeader, uint8_t{0});
    std::fill_n(image.begin() + kFreeAt, kFreeBytes, uint8_t{0xFF});
    return image;
}

// New data that is mostly zeros: at the wrong place the image has the same bytes, at the right one it has none of them.
Bytes intoFreeSpace(Bytes image) {
    for (size_t k = 0; k < core::kCopierHeader; ++k) image[kFreeAt + k] = k % 16 == 7 ? 0x5A : 0;
    return image;
}

void checkIpsPlace() {
    std::string problem;
    const auto gives = [&](const Bytes& image, const Bytes& patch, const Bytes& want) {
        Bytes now = image;
        return core::applyPatch(now, patch, problem) && now == want;
    };
    const auto warns = [](const Bytes& image, const Bytes& patch) {
        const patcher::RomInfo rom = patcher::inspectRom(image, patch, patcher::inspectPatch(patch, ""));
        return rom.mark == patcher::Mark::Warning && !rom.advice.empty() && patcher::applyJob(image, patch, "").warning == rom.advice;
    };

    // other consoles know no copier header
    Bytes nes = withFreeSpace(makeImage(21, 0x60010));
    std::copy_n(std::array<uint8_t, 6>{'N', 'E', 'S', 0x1A, 0x10, 0x10}.begin(), 6, nes.begin());
    check(gives(nes, makeIps(nes, intoFreeSpace(nes)), intoFreeSpace(nes)), "IPS for the NES: data into free space stays where the patch puts it");
    Bytes grown = intoFreeSpace(nes);
    grown.resize(0x80010, 0xFF);
    check(gives(nes, makeIps(nes, grown), grown), "IPS for the NES: a larger game has the right length");
    check(!core::ipsProvesGame(nes, makeIps(nes, grown)), "IPS for the NES: nothing shows whether it is for this game");
    Bytes gba = withFreeSpace(makeImage(22, 0x80000));
    gba[3] = 0xEA;
    gba[0xB2] = 0x96;
    check(gives(gba, makeIps(gba, intoFreeSpace(gba)), intoFreeSpace(gba)), "IPS for the Game Boy Advance: the same");

    for (const size_t size : {size_t{0x80000}, size_t{0xA0000}}) {
        const std::string name = "IPS for the SNES, " + std::to_string(size >> 10) + " KiB: ";
        const Bytes snes = withOwnChecksum(withFreeSpace(makeImage(23, size)));
        // the checksum in the game tells the place
        const Bytes summed = withOwnChecksum(intoFreeSpace(snes));
        check(gives(snes, makeIps(snes, summed), summed), name + "made without a header, the game with its checksum");
        check(gives(snes, makeIps(withHeader(snes), withHeader(summed)), summed), name + "made with a header, the game with its checksum");
        const Bytes other = withOwnChecksum(withFreeSpace(makeImage(24, size)));
        check(core::ipsProvesGame(snes, makeIps(snes, summed)) && core::ipsProvesGame(snes, makeIps(withHeader(snes), withHeader(summed))), name + "the checksum shows that it is for this game");
        check(!core::ipsProvesGame(other, makeIps(snes, summed)) && !core::ipsProvesGame(other, makeIps(withHeader(snes), withHeader(summed))), name + "and that it is not for another one");
        Bytes few = snes;
        few[0x1234] ^= 0x55;
        few = withOwnChecksum(few);
        check(gives(snes, makeIps(withHeader(snes), withHeader(few)), few), name + "made with a header, a single byte and the checksum");
        // so does the length of a game that grows
        Bytes longer = intoFreeSpace(snes);
        longer.resize(size * 2, 0);
        longer.back() = 1;
        check(gives(snes, makeIps(snes, longer), longer), name + "made without a header, the game grows");
        check(!core::ipsProvesGame(snes, makeIps(snes, longer)), name + "a new length says where the patch belongs, not to which game");
        check(gives(snes, makeIps(withHeader(snes), withHeader(longer)), longer), name + "made with a header, the game grows");
        // nothing tells it: the patch is taken by its word, and the person hears of it
        const Bytes silent = intoFreeSpace(snes);
        check(gives(snes, makeIps(snes, silent), silent) && warns(snes, makeIps(snes, silent)), name + "without any sign it is not moved, with a warning");
        Bytes moved = snes;
        std::copy_n(snes.begin() + 0x10000, 0x2000, moved.begin() + 0x10000 + static_cast<std::ptrdiff_t>(core::kCopierHeader));
        check(gives(snes, makeIps(snes, moved), moved), name + "a block moved by 512 bytes is no sign of a header");
    }
}

void checkIps() {
    const Bytes from = makeImage(3, 0x10000);
    Bytes want = from;
    want[0x10] = 1;
    want[0x11] = 2;
    std::fill(want.begin() + 0x100, want.begin() + 0x100 + 500, 0x77);
    want.resize(0x10040, 0xEE);
    // records: bytes at 0x10, a run at 0x100, bytes behind the end (the image grows)
    Bytes ips;
    const auto record = [&](uint32_t offset, const Bytes& data) {
        ips.insert(ips.end(), {static_cast<uint8_t>(offset >> 16), static_cast<uint8_t>(offset >> 8), static_cast<uint8_t>(offset), static_cast<uint8_t>(data.size() >> 8), static_cast<uint8_t>(data.size())});
        ips.insert(ips.end(), data.begin(), data.end());
    };
    const auto runRecord = [&](uint32_t offset, uint16_t count, uint8_t value) {
        ips.insert(ips.end(), {static_cast<uint8_t>(offset >> 16), static_cast<uint8_t>(offset >> 8), static_cast<uint8_t>(offset), 0, 0, static_cast<uint8_t>(count >> 8), static_cast<uint8_t>(count), value});
    };
    ips = {'P', 'A', 'T', 'C', 'H'};
    record(0x10, {1, 2});
    runRecord(0x100, 500, 0x77);
    runRecord(0x10000, 0x40, 0xEE);
    ips.insert(ips.end(), {'E', 'O', 'F'});
    Bytes image = from;
    std::string problem;
    check(core::applyPatch(image, ips, problem) && image == want, "IPS: bytes, a run and growth " + problem);

    Bytes cut = ips;
    cut.resize(cut.size() - 5);
    image = from;
    check(!core::applyPatch(image, cut, problem) && image == from, "IPS without its end: " + problem);
    Bytes beyond = {'P', 'A', 'T', 'C', 'H', 0xFF, 0xFF, 0xFF, 0, 1, 7, 'E', 'O', 'F'};
    check(!core::applyPatch(image, beyond, problem) && image == from, "IPS beyond the largest image: " + problem);
}

void checkVerdicts(const Bytes& from) {
    Bytes to = from;
    std::copy(from.begin() + 0x100000, from.begin() + 0x101000, to.begin() + 0x300000);
    to[5] ^= 1;
    patcher::PatchPackage meta;
    meta.name = "Test patch";
    meta.author = "Test author";
    meta.version = "1.0";
    meta.description = "Only for checks.";
    meta.preview = previewPng(64, 36);
    const Bytes plain = core::makePatch(from, to);
    const Bytes bps = patcher::withMetadata(plain, patcher::packageText(meta));
    check(!bps.empty(), "metadata can be set on a finished BPS file");

    patcher::PatchInfo info = patcher::inspectPatch(bps, "");
    check(info.mark == patcher::Mark::Good && info.format == core::PatchFormat::Bps, "a BPS patch is recognised");
    check(info.package.name == meta.name && info.package.author == meta.author && info.package.version == meta.version && info.package.description == meta.description, "name, author, version and description come back");
    int width = 0, height = 0;
    check(info.package.preview == meta.preview && patcher::pngSize(info.package.preview, width, height) && width == 64 && height == 36, "the preview comes back byte for byte");
    Bytes image = from;
    std::string problem;
    check(core::applyPatch(image, bps, problem) && image == to, "a patch with metadata applies like one without " + problem);
    check(patcher::withMetadata(bps, "").size() == plain.size(), "taking the metadata off gives the first file back size for size");
    check(patcher::inspectPatch(plain, "").package.empty(), "a patch without metadata has an empty package");

    // the whole job, with and without the copier header
    patcher::Outcome outcome = patcher::applyJob(from, bps, "");
    check(outcome.ok && outcome.rom == to, "the job gives the target");
    const Bytes headered = withHeader(from);
    patcher::RomInfo rom = patcher::inspectRom(headered, bps, info);
    check(rom.mark == patcher::Mark::Good && rom.hasCopierHeader, "a ROM with the 512 byte copier header is recognised: " + rom.text);
    outcome = patcher::applyJob(headered, bps, "");
    check(outcome.ok && outcome.rom == to, "a ROM with copier header gives the same target, without the header");
    checkCopierHeader(from, bps, info);

    // wrong version: another image of the same size
    const Bytes other = makeImage(555);
    rom = patcher::inspectRom(other, bps, info);
    outcome = patcher::applyJob(other, bps, "");
    check(rom.mark == patcher::Mark::Bad && !outcome.ok && !outcome.text.empty() && outcome.rom.empty(), "another version is refused with a message: " + outcome.text);
    Bytes smaller(from.begin(), from.begin() + 0x200000);
    check(!patcher::applyJob(smaller, bps, "").ok, "a shorter image is refused: " + patcher::applyJob(smaller, bps, "").text);

    // the original of the patch is called by its name when it is one we know
    patcher::PatchInfo sold = info;
    sold.sourceChecksum = core::kStandaloneOriginalChecksum;
    rom = patcher::inspectRom(other, bps, sold);
    check(rom.mark == patcher::Mark::Bad && rom.advice.find(patcher::originalName(core::kStandaloneOriginalChecksum)) != std::string::npos && !patcher::originalName(core::kStandaloneOriginalChecksum).empty(), "a wrong original is told which one to choose: " + rom.advice);

    // already patched
    rom = patcher::inspectRom(to, bps, info);
    outcome = patcher::applyJob(to, bps, "");
    check(rom.alreadyPatched && !outcome.ok, "a ROM that is patched already is refused: " + outcome.text);

    // IPS: no check sum in the file; an unknown ROM is a warning, an already patched one is refused
    Bytes ips = {'P', 'A', 'T', 'C', 'H', 0, 0, 0x10, 0, 2, 9, 8, 'E', 'O', 'F'};
    const patcher::PatchInfo ipsInfo = patcher::inspectPatch(ips, "");
    check(ipsInfo.mark == patcher::Mark::Good && ipsInfo.format == core::PatchFormat::Ips, "an IPS patch is recognised");
    rom = patcher::inspectRom(from, ips, ipsInfo);
    check(rom.mark == patcher::Mark::Warning, "IPS on an image that is not the original warns: " + rom.text);
    Bytes patchedByIps = from;
    patchedByIps[0x10] = 9;
    patchedByIps[0x11] = 8;
    rom = patcher::inspectRom(patchedByIps, ips, ipsInfo);
    check(rom.alreadyPatched, "IPS already applied is seen: " + rom.text);
    patcher::PatchPackage sidecar;
    sidecar.name = "IPS name";
    sidecar.hasSourceChecksum = true;
    sidecar.sourceChecksum = core::crc32(from);
    sidecar.hasResultChecksum = true;
    sidecar.resultChecksum = core::crc32(patchedByIps);
    const std::string sidecarText = patcher::packageText(sidecar);
    const patcher::PatchInfo withSidecar = patcher::inspectPatch(ips, sidecarText);
    check(withSidecar.package.name == "IPS name" && patcher::inspectRom(from, ips, withSidecar).mark == patcher::Mark::Good, "the text next to an IPS patch brings name and check sums");
    check(!patcher::inspectRom(other, ips, withSidecar).alreadyPatched && patcher::inspectRom(other, ips, withSidecar).mark == patcher::Mark::Bad, "and then another version is refused");
    check(patcher::applyJob(from, ips, sidecarText).ok, "and the job runs");

    // formats that are only refused
    const Bytes ups = {'U', 'P', 'S', '1', 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const Bytes xdelta = {0xD6, 0xC3, 0xC4, 0x00, 0x00, 0x00, 0x00, 0x00};
    const Bytes text = {'h', 'e', 'l', 'l', 'o', ' ', 'w', 'o', 'r', 'l', 'd'};
    check(patcher::inspectPatch(ups, "").format == core::PatchFormat::Ups && !patcher::applyJob(from, ups, "").ok, "UPS is refused: " + patcher::applyJob(from, ups, "").text);
    check(patcher::inspectPatch(xdelta, "").format == core::PatchFormat::Xdelta && !patcher::applyJob(from, xdelta, "").ok, "xdelta is refused: " + patcher::applyJob(from, xdelta, "").text);
    check(!patcher::applyJob(from, text, "").ok && !patcher::applyJob(from, Bytes(), "").ok, "a file that is no patch, and no file, are refused: " + patcher::applyJob(from, text, "").text);

    // broken patch
    Bytes flipped = bps;
    flipped[flipped.size() / 2] ^= 0x10;
    check(patcher::inspectPatch(flipped, "").mark == patcher::Mark::Bad && !patcher::applyJob(from, flipped, "").ok, "a patch with one changed byte is refused: " + patcher::applyJob(from, flipped, "").text);
    Bytes truncated(bps.begin(), bps.end() - 20);
    check(!patcher::applyJob(from, truncated, "").ok, "a patch cut short is refused");
    Bytes resealed = bps;
    resealed[resealed.size() - 8] ^= 0x01;   // the checksum of the result, now wrong
    sealBps(resealed);
    outcome = patcher::applyJob(from, resealed, "");
    check(!outcome.ok && outcome.rom.empty(), "a patch whose result checksum is wrong, with a fitting file checksum, is refused: " + outcome.text);

    // a ROM that is no ROM
    check(!patcher::applyJob(Bytes(), bps, "").ok && !patcher::applyJob(Bytes(100, 0), bps, "").ok, "an empty or tiny file as ROM is refused: " + patcher::applyJob(Bytes(), bps, "").text);
    check(!patcher::applyJob(Bytes(0x900000, 1), bps, "").ok, "a file larger than any ROM is refused");

    // the language of the messages
    i18n::setCurrent(i18n::Language::English);
    const std::string english = patcher::applyJob(other, bps, "").text;
    i18n::setCurrent(i18n::Language::German);
    const std::string german = patcher::applyJob(other, bps, "").text;
    check(english != german && !english.empty(), "messages follow the language: \"" + german + "\" / \"" + english + "\"");
    patcher::useSystemLanguage({"de-DE"});
    check(i18n::current() == i18n::Language::German, "German system language");
    patcher::useSystemLanguage({"fr-FR", "en"});
    check(i18n::current() == i18n::Language::French, "French system language");
    patcher::useSystemLanguage({"ja-JP"});
    check(i18n::current() == i18n::Language::English, "an unknown language falls back to English");
    i18n::setCurrent(i18n::Language::German);
    check(patcher::outputFileName("/a/b/My Pack.v2.bps", "game.smc") == "My Pack.v2.sfc" &&
          patcher::outputFileName("", "") == "patched.sfc", "SNES output keeps the patch name and uses .sfc");
    check(patcher::outputFileName("C:\\x\\y.ips", "C:\\a\\game.NES") == "y.nes" &&
          patcher::outputFileName("custom.gba.bps", "/a/game.GbA") == "custom.gba", "native console output uses the ROM extension once");
}

void checkPackageText() {
    patcher::PatchPackage package;
    package.name = "Line one\nline two";
    package.description = std::string("long ") + std::string(10000, 'x');
    const patcher::PatchPackage back = patcher::parsePackage(patcher::packageText(package));
    check(back.name == "Line one line two" && back.description.size() == patcher::kLargestFieldBytes, "text fields are one line and limited");
    check(patcher::parsePackage("name: nothing\n").empty() && patcher::parsePackage("").empty(), "text without the format line gives nothing");
    const patcher::PatchPackage hostile = patcher::parsePackage("patchwerk 1\npreview: !!!\nsource-crc: zz\nname: \xFF\xFE ok\nnoise\n: :\n");
    check(hostile.preview.empty() && !hostile.hasSourceChecksum && hostile.name == " ok", "malformed lines are skipped, bad UTF-8 is dropped");
    Bytes decoded;
    check(patcher::base64Decode(patcher::base64Encode(Bytes{1, 2, 3, 4, 5}), decoded) && decoded == Bytes({1, 2, 3, 4, 5}), "base64 round trip");
    Bytes fakePng(64, 0);
    int fw = 0, fh = 0;
    check(!patcher::pngSize(fakePng, fw, fh), "a PNG check refuses other bytes");
    Bytes huge = previewPng(8, 8);
    huge[18] = 0xFF;
    int w = 0, h = 0;
    check(!patcher::pngSize(huge, w, h), "a PNG that claims a huge size is refused");
}

void checkFiles(const Bytes& from) {
    const ScratchFolder scratch("files");
    const fs::path& folder = scratch.path();
    const auto write = [&](const char* name, const Bytes& bytes) { return scratch.put(name, bytes); };
    Bytes to = from;
    to[0x100] ^= 0xFF;
    const std::string rom = write("rom.sfc", from);
    const std::string patch = write("fix.bps", core::makePatch(from, to));
    const std::string target = (folder / "out.sfc").string();

    patcher::Outcome outcome;
    check(patcher::patchFiles(rom, patch, target, false, true, outcome) && fs::exists(target), "a patched file is written: " + outcome.text);
    Bytes written;
    std::string problem;
    check(patcher::readWhole(target, patcher::kLargestRomFile, written, problem) && written == to, "the written file is the target");
    Bytes unchanged;
    patcher::readWhole(rom, patcher::kLargestRomFile, unchanged, problem);
    check(unchanged == from, "the ROM file is unchanged");
    check(!patcher::patchFiles(rom, patch, target, false, true, outcome) && !outcome.text.empty(), "an existing target is not replaced: " + outcome.text);
    check(!patcher::patchFiles(rom, patch, rom, true, true, outcome), "the ROM itself is never the target, even with replace: " + outcome.text);
    check(!patcher::patchFiles(rom, patch, patch, true, true, outcome), "the patch itself is never the target: " + outcome.text);
    Bytes afterwards;
    patcher::readWhole(rom, patcher::kLargestRomFile, afterwards, problem);
    check(afterwards == from, "the ROM is still whole after the refusals");
    check(patcher::patchFiles(rom, patch, target, true, true, outcome), "with replace an earlier result is replaced: " + outcome.text);
    bool leftover = false;
    for (const auto& entry : fs::directory_iterator(folder)) leftover = leftover || entry.path().extension().string().rfind(".part", 0) == 0;
    check(!leftover, "no temporary file stays behind");

    patcher::PatchFile inMemory;
    inMemory.bytes = core::makePatch(from, to);
    const std::string second = (folder / "second.sfc").string();
    check(patcher::patchWith(inMemory, rom, second, false, {}, true, outcome) && scratch.get("second.sfc") == to, "a patch in memory makes the same file: " + outcome.text);
    check(!patcher::patchWith(inMemory, rom, rom, true, {}, true, outcome) && !patcher::patchWith(inMemory, rom, patch, true, {patch}, true, outcome) && scratch.get("rom.sfc") == from, "and neither ROM nor a forbidden file is ever its target: " + outcome.text);

    const std::string other = (folder / "other.sfc").string();
    const std::string broken = write("broken.bps", Bytes{'B', 'P', 'S', '1', 1});
    check(!patcher::patchFiles(rom, broken, other, false, true, outcome) && !fs::exists(other), "a refused job writes no file: " + outcome.text);
    check(!patcher::patchFiles((folder / "missing.sfc").string(), patch, other, false, true, outcome) && !fs::exists(other), "a missing ROM is reported: " + outcome.text);
    check(!patcher::patchFiles(folder.string(), patch, other, false, true, outcome), "a folder as ROM is reported: " + outcome.text);

    const fs::path pack = folder / "pack";
    fs::create_directories(pack);
    check(patcher::onlyPatchIn(pack.string()).empty(), "no patch next to the app: nothing chosen");
    std::ofstream(pack / "a.BPS").put('x');
    check(!patcher::onlyPatchIn(pack.string()).empty(), "exactly one patch next to the app is found");
    std::ofstream(pack / "b.ips").put('x');
    check(patcher::onlyPatchIn(pack.string()).empty(), "two patches: nothing chosen");

    // the sidecar next to an IPS patch
    Bytes ips = {'P', 'A', 'T', 'C', 'H', 0, 1, 0, 0, 1, 7, 'E', 'O', 'F'};
    const std::string ipsPath = write("x.ips", ips);
    patcher::PatchPackage meta;
    meta.name = "From the side";
    const std::string text = patcher::packageText(meta);
    write("x.ips.info", Bytes(text.begin(), text.end()));
    patcher::PatchFile file;
    check(patcher::readPatchFile(ipsPath, file, problem) && patcher::inspectPatch(file.bytes, file.sidecar).package.name == "From the side", "the info file next to an IPS patch is read");
}

// --- lists of patches -----------------------------------------------------------------

// A patch as the editor gives it to testers.
Bytes testPatch(const Bytes& from, const Bytes& to, const std::string& name, const std::string& version) {
    patcher::PatchPackage meta;
    meta.name = name;
    meta.version = version;
    meta.description = "Only for checks.";
    meta.preview = previewPng(64, 48);
    return core::makePatch(from, to, patcher::packageText(meta));
}

// The image with one stretch of new data, another one for every seed.
Bytes changed(const Bytes& from, uint32_t seed) {
    Bytes to = from;
    const Bytes fresh = noise(seed, 200);
    std::copy(fresh.begin(), fresh.end(), to.begin() + 0x2000);
    return to;
}

bool can(const patcher::ListedPatch& patch) { return patch.mark == patcher::Mark::Good && patch.problem.empty() && !patch.bytes.empty(); }
bool cannot(const patcher::ListedPatch& patch) { return patch.mark == patcher::Mark::Bad && !patch.problem.empty() && patch.bytes.empty(); }

void checkList(const Bytes& from) {
    const Bytes one = testPatch(from, changed(from, 21), "Clouds", "1.0"), two = testPatch(from, changed(from, 22), "Clouds", "1.1");
    check(core::crc32(one) == core::crc32(two), "the CRC-32 over a whole BPS file is the same for every one of them");
    check(patcher::listChecksum(one) != patcher::listChecksum(two), "the check sum of a list tells two BPS files apart");

    const std::vector<patcher::ListEntry> entries = {patcher::listEntry("clouds-1.0.bps", one), patcher::listEntry("Größe \"zwei\" & mehr.BPS", two)};
    check(entries[0].size == one.size() && entries[0].checksum == patcher::listChecksum(one), "an entry holds size and check sum of its file");
    patcher::PatchList back;
    check(patcher::parseList(patcher::listText({entries, ""}), back) && back.entries == entries && back.address.empty(), "a list comes back as it was written");
    check(patcher::parseList(patcher::listText({entries, "https://example.invalid/patches/"}), back) && back.entries == entries && back.address == "https://example.invalid/patches/", "so does the address where a newer one is");
    check(patcher::parseList(patcher::listText({}), back) && back.entries.empty(), "an empty list is a list");
    const std::string known = R"({"patchwerk-list": 1, "later": [true], "patches": [{"file": "a.bps", "size": 7, "crc32": "0000001F", "date": "x"}]})";
    check(patcher::parseList(known, back) && back.entries.size() == 1 && back.entries[0] == patcher::ListEntry{"a.bps", 7, 0x1F}, "fields of a later version are passed over");

    // a list comes from a server: whatever is in it, nothing outside its own folder is ever asked for
    const auto with = [](const std::string& file, const std::string& size = "7", const std::string& sum = "\"0000001F\"") {
        return R"({"patchwerk-list": 1, "patches": [{"file": )" + file + R"(, "size": )" + size + R"(, "crc32": )" + sum + "}]}";
    };
    check(patcher::parseList(with("\"a.bps\""), back), "the form the refused lists are made from is a list");
    const std::vector<std::pair<const char*, std::string>> wrong = {
        {"nothing", ""}, {"no JSON", "<html>"}, {"an array", "[]"}, {"no version", R"({"patches": []})"}, {"another version", R"({"patchwerk-list": 2, "patches": []})"},
        {"no patches", R"({"patchwerk-list": 1})"}, {"patches that are no array", R"({"patchwerk-list": 1, "patches": {}})"}, {"a line that is no object", R"({"patchwerk-list": 1, "patches": ["a.bps"]})"},
        {"a folder above", with("\"../a.bps\"")}, {"a folder", with("\"b/a.bps\"")}, {"a Windows folder", with(R"("b\\a.bps")")}, {"a drive", with("\"C:a.bps\"")}, {"an address", with("\"https://example.invalid/a.bps\"")},
        {"a hidden file", with("\".a.bps\"")}, {"only the ending", with("\".bps\"")}, {"a ROM", with("\"a.sfc\"")}, {"a ROM behind a zero", with(R"("a.sfc\u0000.bps")")}, {"a line break", with(R"("a\n.bps")")},
        {"no name", with("\"\"")}, {"a number as name", with("5")}, {"a name of 5000 letters", with("\"" + std::string(5000, 'a') + ".bps\"")}, {"broken UTF-8", with("\"\xFF.bps\"")},
        {"a negative size", with("\"a.bps\"", "-1")}, {"half a byte", with("\"a.bps\"", "1.5")}, {"a huge size", with("\"a.bps\"", "1e300")}, {"a size as text", with("\"a.bps\"", "\"7\"")},
        {"a short check sum", with("\"a.bps\"", "7", "\"1F\"")}, {"a check sum as number", with("\"a.bps\"", "7", "31")},
        {"the same file twice", R"({"patchwerk-list": 1, "patches": [{"file": "a.bps", "size": 7, "crc32": "0000001F"}, {"file": "a.bps", "size": 7, "crc32": "0000001F"}]})"},
        {"an address of another kind", R"({"patchwerk-list": 1, "address": "file:///etc/", "patches": []})"}, {"an address that is no text", R"({"patchwerk-list": 1, "address": 5, "patches": []})"},
        {"100000 brackets", std::string(100000, '[')}, {"more than the largest list", known + std::string(patcher::kLargestListBytes, ' ')},
    };
    for (const auto& [what, text] : wrong) {
        back.entries = entries;
        check(!patcher::parseList(text, back) && back.entries.empty(), std::string("a list with ") + what + " is refused");
    }

    // a file against its line
    const patcher::ListedPatch good = patcher::checkListed(entries[0], &one);
    check(can(good) && good.bytes == one && good.info.package.name == "Clouds", "the file the list means can be chosen");
    check(cannot(patcher::checkListed(entries[0], nullptr)), "a missing file cannot be chosen: " + patcher::checkListed(entries[0], nullptr).problem);
    check(cannot(patcher::checkListed(entries[0], &two)), "another patch under the same name cannot be chosen: " + patcher::checkListed(entries[0], &two).problem);
    Bytes flipped = one;
    flipped[flipped.size() / 2] ^= 1;
    check(cannot(patcher::checkListed(entries[0], &flipped)) && cannot(patcher::checkListed(patcher::listEntry("a.bps", flipped), &flipped)), "a damaged file cannot be chosen, not even when the list names the damaged one");
    check(cannot(patcher::checkListed(patcher::listEntry("a.bps", from), &from)), "a game with the name of a patch cannot be chosen: " + patcher::checkListed(patcher::listEntry("a.bps", from), &from).problem);
    const Bytes empty;
    check(cannot(patcher::checkListed(patcher::listEntry("a.bps", empty), &empty)), "an empty file cannot be chosen");
    const Bytes ips = {'P', 'A', 'T', 'C', 'H', 0, 0, 0x10, 0, 2, 9, 8, 'E', 'O', 'F'};
    check(cannot(patcher::checkListed(patcher::listEntry("a.bps", ips), &ips)), "an IPS file does not say which original it needs and cannot be chosen");

    // what a line shows
    check(good.title() == "Clouds" && good.line().rfind("1.0 \xC2\xB7 ", 0) == 0, "a line shows name, version and original: " + good.title() + " / " + good.line());
    const Bytes plain = core::makePatch(from, changed(from, 23));
    const patcher::ListedPatch bare = patcher::checkListed(patcher::listEntry("plain patch.bps", plain), &plain);
    check(can(bare) && bare.title() == "plain patch" && !bare.line().empty(), "a patch without a name of its own goes by its file: " + bare.title() + " / " + bare.line());
    const patcher::ListedPatch gone = patcher::checkListed(entries[0], nullptr);
    check(gone.title() == "clouds-1.0" && gone.line() == gone.problem, "a line that cannot be chosen says why");
    patcher::ListedPatch sold = good;
    for (const auto& [sum, name] : std::vector<std::pair<uint32_t, std::string>>{{core::kOriginalChecksum, "World"}, {core::kStandaloneOriginalChecksum, "All-Stars"}, {core::kNesOriginalChecksum, "NES"}, {core::kGbaOriginalChecksum, "Advance"}}) {
        sold.info.sourceChecksum = sum;
        check(patcher::originalName(sum).find(name) != std::string::npos && sold.line() == "1.0 \xC2\xB7 " + patcher::originalName(sum), "the original is called by its name: " + sold.line());
    }
    check(patcher::originalName(core::kOriginalChecksum) != patcher::originalName(core::kStandaloneOriginalChecksum) && patcher::originalName(1).empty(), "the two All-Stars games have names of their own, an unknown image has none");

    // the order of a new list
    const auto named = [&](const char* name, const char* version) {
        patcher::ListedPatch patch = good;
        patch.info.package.name = name;
        patch.info.package.version = version;
        return patch;
    };
    check(patcher::listedBefore(named("Bubbles", "1.0"), named("clouds", "9.0")) && !patcher::listedBefore(named("clouds", "9.0"), named("Bubbles", "1.0")), "names stand in order, whatever their capitals");
    check(patcher::listedBefore(named("Clouds", "1.10"), named("Clouds", "1.9")) && !patcher::listedBefore(named("Clouds", "1.9"), named("Clouds", "1.10")), "1.10 is newer than 1.9 and stands first");
    check(patcher::listedBefore(named("Clouds", "1.0.1"), named("Clouds", "1.0")) && !patcher::listedBefore(good, good), "1.0.1 is newer than 1.0, and nothing stands before itself");

    // addresses
    const std::string folder = "https://example.invalid/test/patches/";
    for (const char* typed : {"https://example.invalid/test", "https://example.invalid/test/", " example.invalid/test ", "https://example.invalid/test/index.html", "https://example.invalid/test/?lang=de#x", "https://example.invalid/test/patches", "https://example.invalid/test/patches/index.json"}) {
        check(patcher::listAddress(typed) == folder, std::string("the address \"") + typed + "\" leads to " + patcher::listAddress(typed));
    }
    for (const char* typed : {"http://127.0.0.1:8080", "http://192.168.1.5", "http://localhost:8000", "http://testserver", "http://mini.local"}) {
        check(patcher::listAddress(typed) == std::string(typed) + "/patches/", std::string("without encryption within one's own network: ") + patcher::listAddress(typed));
    }
    check(patcher::listAddress("http://example.invalid/test") == folder, "out on the internet always encrypted: " + patcher::listAddress("http://example.invalid/test"));
    for (const char* typed : {"", "  ", "ftp://example.invalid/", "file:///etc/", "https://", "javascript:alert(1)", "https://name:word@example.invalid/", "two words", "https://example.invalid/a b"}) {
        check(patcher::listAddress(typed).empty(), std::string("\"") + typed + "\" is no address");
    }
    const patcher::ListEntry odd = {"Größe 100%.bps", 7, 0x1F};
    check(patcher::listedAddress(folder, odd) == folder + "Gr%C3%B6%C3%9Fe%20100%25.bps?0000001F", "name and check sum are written for an address: " + patcher::listedAddress(folder, odd));

    // a list behind an address
    std::map<std::string, Bytes> server;
    std::vector<std::pair<std::string, uint64_t>> asked;
    int answer = 200;
    const patcher::Fetch fetch = [&](const std::string& address, uint64_t most, Bytes& bytes) {
        asked.emplace_back(address, most);
        const auto found = server.find(address);
        if (answer != 200 || found == server.end()) return answer == 200 ? 404 : answer;
        bytes = found->second;
        return 200;
    };
    std::vector<patcher::ListEntry> got = entries;
    const std::string none = patcher::fetchList(folder, fetch, got);
    check(!none.empty() && got.empty(), "where no list is, it is told: " + none);
    answer = 0;
    const std::string silent = patcher::fetchList(folder, fetch, got);
    check(!silent.empty() && silent != none, "a server that does not answer is told apart from it: " + silent);
    answer = 200;
    server[folder + "index.json"] = Bytes{'<', 'h', 't', 'm', 'l', '>'};
    const std::string page = patcher::fetchList(folder, fetch, got);
    check(!page.empty() && page != none && page != silent, "a page instead of a list too: " + page);
    const std::string text = patcher::listText({entries, ""});
    server[folder + "index.json"] = Bytes(text.begin(), text.end());
    asked.clear();
    check(patcher::fetchList(folder, fetch, got).empty() && got == entries, "a list is fetched");
    check(asked == std::vector<std::pair<std::string, uint64_t>>{{folder + "index.json", patcher::kLargestListBytes}}, "with one request, which takes no more than a list can be");
    asked.clear();
    server[patcher::listedAddress(folder, entries[0])] = one;
    server[patcher::listedAddress(folder, entries[1])] = one;
    check(can(patcher::fetchListed(folder, entries[0], fetch)), "a patch of it is fetched and can be chosen");
    check(asked == std::vector<std::pair<std::string, uint64_t>>{{patcher::listedAddress(folder, entries[0]), entries[0].size}}, "it takes no more than the list says");
    check(patcher::fetchListed(folder, entries[1], fetch).problem == patcher::checkListed(entries[1], &one).problem && cannot(patcher::fetchListed(folder, entries[1], fetch)), "another file than the list says is refused");
    answer = 0;
    check(patcher::fetchListed(folder, entries[0], fetch).problem == silent, "a server that falls silent in between is told too");
    answer = 200;
    server.erase(patcher::listedAddress(folder, entries[1]));
    check(patcher::fetchListed(folder, entries[1], fetch).problem == patcher::checkListed(entries[1], nullptr).problem, "a file that is not there is missing: " + patcher::fetchListed(folder, entries[1], fetch).problem);
}

// The picture beside a patch goes beside the new game, and never over anything.
void checkPicture(const Bytes& from) {
    const ScratchFolder scratch("picture");
    const fs::path& folder = scratch.path();
    Bytes to = from;
    to[0x100] ^= 0xFF;
    const Bytes png = previewPng(64, 36), otherPng = previewPng(8, 8), jpg = {0xFF, 0xD8, 0xFF, 0xE0, 1, 2, 3, 0xFF, 0xD9};
    check(patcher::pictureEnding(png) == "png" && patcher::pictureEnding(jpg) == "jpg", "both kinds of pictures are known by their bytes");
    Bytes longer = png, cut = png, swollen = png;
    longer.push_back(0);
    cut.resize(cut.size() - 5);
    swollen[8] = 0xFF;
    for (const Bytes& bad : {Bytes(), Bytes(png.begin(), png.begin() + 8), longer, cut, swollen, Bytes(jpg.begin(), jpg.end() - 1), Bytes(jpg.begin(), jpg.begin() + 3), from}) {
        check(patcher::pictureEnding(bad).empty(), "no whole picture: " + std::to_string(bad.size()) + " bytes");
    }
    Bytes withGame = png;
    withGame.insert(withGame.end(), from.begin(), from.end());
    check(patcher::pictureEnding(withGame).empty(), "a picture with a game behind it is none");
    check(patcher::plainPictureName("a b.PNG") && patcher::plainPictureName("a.jpeg") && !patcher::plainPictureName("../a.png") && !patcher::plainPictureName("a.gif") && !patcher::plainPictureName(".png"), "names of pictures");

    const std::string rom = scratch.put("rom.sfc", from), patch = scratch.put("World 1 v1.0.bps", core::makePatch(from, to));
    fs::create_directories(folder / "games");
    const std::string game = (folder / "games" / "My Game.sfc").string();
    const auto files = [&] {
        std::string names;
        for (const auto& entry : fs::directory_iterator(folder / "games")) names += entry.path().filename().string() + " ";
        return names;
    };
    const auto emptyGames = [&] { for (const auto& entry : fs::directory_iterator(folder / "games")) fs::remove(entry.path()); };
    patcher::Outcome outcome;
    check(patcher::patchFiles(rom, patch, game, false, true, outcome) && files() == "My Game.sfc " && outcome.picture.empty() && outcome.pictureProblem.empty(), "without a picture nothing is different: " + files());
    emptyGames();

    scratch.put("World 1 v1.0.png", png);
    check(patcher::patchFiles(rom, patch, game, false, true, outcome) && scratch.get("games/My Game.png") == png && scratch.get("games/My Game.sfc") == to, "the picture goes beside the game under its name: " + files());
    check(patcher::resultText(outcome, game).ends_with("My Game.sfc\nMy Game.png"), "and the window says so: " + patcher::resultText(outcome, game));
    check(patcher::patchFiles(rom, patch, game, true, true, outcome) && outcome.picture.empty() && outcome.pictureProblem.empty(), "the same picture once more is no trouble");
    scratch.put("games/My Game.png", otherPng);
    check(patcher::patchFiles(rom, patch, game, true, true, outcome) && scratch.get("games/My Game.png") == otherPng && outcome.pictureProblem.find("My Game.png") != std::string::npos, "another picture there stays, even when the game is replaced: " + outcome.pictureProblem);
    emptyGames();
    fs::create_directories(folder / "games" / "My Game.png");
    check(patcher::patchFiles(rom, patch, game, false, true, outcome) && !outcome.pictureProblem.empty() && scratch.get("games/My Game.sfc") == to, "what is in the way does the game no harm: " + outcome.pictureProblem);
    emptyGames();
    check(patcher::patchFiles(rom, patch, game, false, false, outcome) && files() == "My Game.sfc ", "switched off it stays away: " + files());
    emptyGames();
    check(patcher::patchFiles(rom, patch, (folder / "World 1 v1.0.sfc").string(), false, true, outcome) && scratch.get("World 1 v1.0.png") == png && outcome.pictureProblem.empty(), "beside the patch the picture is there already");
    check(!patcher::patchFiles(patch, patch, game, false, true, outcome) && files().empty(), "a refused job leaves no picture: " + files());

    fs::remove(folder / "World 1 v1.0.png");
    scratch.put("World 1 v1.0.JPEG", jpg);
    check(patcher::patchFiles(rom, patch, game, false, true, outcome) && scratch.get("games/My Game.jpg") == jpg, "a JPEG under any spelling goes along: " + files());
    emptyGames();
    scratch.put("World 1 v1.0.png", from);
    check(patcher::patchFiles(rom, patch, game, false, true, outcome) && files().find(".png") == std::string::npos && scratch.get("games/My Game.jpg") == jpg, "a file that only calls itself a picture is passed over: " + files());
}

// Pictures in a folder of patches: they belong to their patches, and the list names them for those who come over the network.
void checkListedPictures(const Bytes& from) {
    const ScratchFolder scratch("listed pictures");
    const std::string folder = scratch.text();
    const Bytes png = previewPng(16, 9);
    scratch.put("clouds-1.0.bps", testPatch(from, changed(from, 31), "Clouds", "1.0"));
    scratch.put("rain-1.0.bps", testPatch(from, changed(from, 32), "Rain", "1.0"));
    std::vector<patcher::ListedPatch> patches;
    std::string problem;
    check(patcher::writeListFolder(folder, patches, problem) && scratch.get(patcher::kListFile).size() > 0, "a list without pictures " + problem);
    const Bytes without = scratch.get(patcher::kListFile);
    check(std::string(without.begin(), without.end()).find("picture") == std::string::npos, "says nothing about pictures");
    scratch.put("clouds-1.0.PNG", png);
    check(patcher::depositFolder(folder) == folder, "with a picture it still is a folder of patches");
    check(patcher::readListFolder(folder, patches, problem) && patches.size() == 2 && patches[0].picture == png && patches[1].picture.empty(), "a picture merely laid there is found");
    check(patcher::writeListFolder(folder, patches, problem) && patches.size() == 2 && patches[0].entry.picture.file == "clouds-1.0.PNG", "the list names it as it is written: " + problem);
    const Bytes bytes = scratch.get(patcher::kListFile);
    const std::string text(bytes.begin(), bytes.end());
    patcher::PatchList list;
    check(patcher::parseList(text, list) && patcher::listText(list) == text && list.entries[0].picture.size == png.size(), "and is read back: " + text);

    const std::string address = "https://example.invalid/patches/";
    std::map<std::string, Bytes> server = {{patcher::listedAddress(address, list.entries[0]), scratch.get("clouds-1.0.bps")}, {patcher::listedAddress(address, list.entries[0].picture), png}};
    const patcher::Fetch fetch = [&](const std::string& at, uint64_t most, Bytes& got) {
        got.clear();
        if (!server.contains(at)) return 404;
        if (server[at].size() <= most) got = server[at];
        return 200;
    };
    check(patcher::fetchListed(address, list.entries[0], fetch).picture == png, "over the network it comes along");
    server[patcher::listedAddress(address, list.entries[0].picture)][30] ^= 1;
    check(can(patcher::fetchListed(address, list.entries[0], fetch)) && patcher::fetchListed(address, list.entries[0], fetch).picture.empty(), "another picture than the list says stays away, the patch is as good as ever");
    server.erase(patcher::listedAddress(address, list.entries[0].picture));
    check(can(patcher::fetchListed(address, list.entries[0], fetch)), "so it is when the picture is missing");
    std::string evil = text;
    evil.replace(evil.find("clouds-1.0.PNG"), 14, "../../evil.png");
    check(!patcher::parseList(evil, list), "a picture from another folder makes no list");

    const auto refused = [&](const std::string& what, const std::string& name, const Bytes& content) {
        scratch.put(name.c_str(), content);
        std::vector<patcher::ListedPatch> none;
        check(!patcher::writeListFolder(folder, none, problem) && problem.find(name) != std::string::npos && scratch.get(patcher::kListFile) == bytes, what + " is refused: " + problem);
        fs::remove(scratch.path() / name);
    };
    refused("a picture without a patch", "alone.png", png);
    refused("a game that calls itself a picture", "rain-1.0.png", from);
    Bytes both = png;
    both.insert(both.end(), from.begin(), from.end());
    refused("a picture with a game behind it", "rain-1.0.png", both);
}

void checkListFolder(const Bytes& from) {
    const Bytes other = makeImage(77, 0x200000);
    const Bytes clouds = changed(from, 31), bubbles = changed(other, 32);
    const ScratchFolder scratch("list");
    const std::string folder = scratch.text();
    std::vector<patcher::ListedPatch> patches;
    std::string problem;
    const auto files = [&] {
        std::string names;
        for (const patcher::ListedPatch& patch : patches) names += (names.empty() ? "" : " ") + patch.entry.file;
        return names;
    };

    check(!patcher::readListFolder((scratch.path() / "none").string(), patches, problem) && patches.empty() && problem.empty(), "without a folder there is no list");
    check(!patcher::readListFolder(folder, patches, problem) && problem.empty(), "an empty folder is no list");
    check(!patcher::writeListFolder(folder, patches, problem) && !problem.empty() && !fs::exists(scratch.path() / patcher::kListFile), "a folder without patches gets no list: " + problem);

    scratch.put("clouds-1.0.bps", testPatch(from, clouds, "Clouds", "1.0"));
    scratch.put("bubbles-0.4.bps", testPatch(other, bubbles, "Bubbles", "0.4"));
    check(patcher::writeListFolder(folder, patches, problem) && files() == "bubbles-0.4.bps clouds-1.0.bps", "two patches make a list: " + files() + problem);
    const Bytes text = scratch.get(patcher::kListFile);
    patcher::PatchList list;
    check(patcher::parseList(std::string(text.begin(), text.end()), list) && list.entries.size() == 2, "the list file names both");
    check(patcher::writeListFolder(folder, patches, problem) && scratch.get(patcher::kListFile) == text, "writing it again changes nothing");

    // the address where newer patches are, for programs that lie beside the folder
    const std::string address = "https://example.invalid/patches/", bad = "ftp://example.invalid/";
    check(patcher::listFolderAddress(folder).empty() && patcher::listFolderAddress((scratch.path() / "none").string()).empty(), "a list has no address of its own accord");
    const std::string typed = "example.invalid";
    check(patcher::writeListFolder(folder, patches, problem, &typed) && patcher::listFolderAddress(folder) == address, "an address goes into the list: " + patcher::listFolderAddress(folder));
    check(patcher::writeListFolder(folder, patches, problem) && patcher::listFolderAddress(folder) == address, "and stays there when the list is written again");
    check(!patcher::writeListFolder(folder, patches, problem, &bad) && !problem.empty() && patcher::listFolderAddress(folder) == address, "what is no address is refused: " + problem);
    const std::string nowhere;
    check(patcher::writeListFolder(folder, patches, problem, &nowhere) && scratch.get(patcher::kListFile) == text, "without the address the list is as before");

    // every patch of the list makes the game it was made for, and only from the right original
    check(patcher::readListFolder(folder, patches, problem) && files() == "bubbles-0.4.bps clouds-1.0.bps" && can(patches[0]) && can(patches[1]), "the folder is read back: " + files());
    if (patches.size() == 2) {
        const patcher::Outcome first = patcher::applyJob(other, patches[0].bytes, ""), second = patcher::applyJob(from, patches[1].bytes, "");
        check(first.ok && first.rom == bubbles && second.ok && second.rom == clouds, "each patch of the list makes its game, byte for byte");
        const patcher::Outcome crossed = patcher::applyJob(other, patches[1].bytes, "");
        check(!crossed.ok && crossed.rom.empty() && !crossed.text.empty(), "with the original of the other one it is refused: " + crossed.text);
        check(!patches[0].info.package.preview.empty() && patches[0].info.package.description == "Only for checks.", "picture and description come with the patch");
    }

    // new patches go in front, the others keep their order
    scratch.put("clouds-1.1.bps", testPatch(from, changed(from, 33), "Clouds", "1.1"));
    check(patcher::readListFolder(folder, patches, problem) && files() == "bubbles-0.4.bps clouds-1.0.bps clouds-1.1.bps" && can(patches[2]), "a patch that merely lies in the folder is there too, behind the list");
    check(patcher::writeListFolder(folder, patches, problem) && files() == "clouds-1.1.bps bubbles-0.4.bps clouds-1.0.bps", "in a new list it stands first: " + files());

    // a file that is gone, and one that is not the one the list means
    fs::rename(scratch.path() / "clouds-1.0.bps", scratch.path() / "clouds-1.0.away");
    scratch.put("bubbles-0.4.bps", testPatch(other, changed(other, 34), "Bubbles", "0.4"));
    check(patcher::readListFolder(folder, patches, problem) && files() == "clouds-1.1.bps bubbles-0.4.bps clouds-1.0.bps", "missing and changed files keep their line");
    if (patches.size() == 3) check(can(patches[0]) && cannot(patches[1]) && cannot(patches[2]) && patches[1].problem != patches[2].problem, "and say what is wrong: " + patches[1].problem + " / " + patches[2].problem);
    fs::remove(scratch.path() / "clouds-1.0.away");
    check(patcher::writeListFolder(folder, patches, problem) && files() == "clouds-1.1.bps bubbles-0.4.bps" && can(patches[1]), "a new list has the files as they are now");

    // no game gets into the folder unseen; the list stays as it was
    const Bytes before = scratch.get(patcher::kListFile);
    const std::string said = "ASM notes: Clouds 1.1\n\nWritten by    a check, über alles\n";
    scratch.put("clouds-1.1 - ASM notes.txt", Bytes(said.begin(), said.end()));
    check(patcher::writeListFolder(folder, patches, problem) && files() == "clouds-1.1.bps bubbles-0.4.bps" && scratch.get(patcher::kListFile) == before && patcher::depositFolder(folder) == folder,
          "the notes of a patch may lie beside it, and the list does not change " + problem);
    const auto refused = [&](const std::string& what, const std::string& name) {
        std::vector<patcher::ListedPatch> none;
        check(!patcher::writeListFolder(folder, none, problem) && problem.find(name) != std::string::npos && scratch.get(patcher::kListFile) == before, what + " is refused: " + problem);
        fs::remove_all(scratch.path() / name);
    };
    scratch.put("game.sfc", from);
    refused("a ROM", "game.sfc");
    scratch.put("game.txt", from);
    refused("a ROM under another ending", "game.txt");
    scratch.put("game - ASM notes.txt", from);
    refused("a ROM under the name of notes", "game - ASM notes.txt");
    Bytes behind(said.begin(), said.end());
    behind.insert(behind.end(), from.begin(), from.end());
    scratch.put("behind - ASM notes.txt", behind);
    refused("a ROM behind the first words of notes", "behind - ASM notes.txt");
    scratch.put("readme.txt", Bytes(said.begin(), said.end()));
    refused("such a text under another name", "readme.txt");
    scratch.put("game.bps", from);
    refused("a ROM with the ending of a patch", "game.bps");
    scratch.put("whole.bps", core::makePatch(Bytes(1024, 0), from));
    refused("a patch that brings the whole game along", "whole.bps");
    fs::create_directories(scratch.path() / "more");
    refused("a folder", "more");
    scratch.put(".DS_Store", Bytes(10, 1));
    check(patcher::writeListFolder(folder, patches, problem) && scratch.get(patcher::kListFile) == before, "what the system itself puts there does no harm " + problem);

    // a list that cannot be read is said to be so; files without a list are one
    scratch.put(patcher::kListFile, Bytes{'{'});
    check(!patcher::readListFolder(folder, patches, problem) && patches.empty() && !problem.empty(), "a broken list is reported: " + problem);
    fs::remove(scratch.path() / patcher::kListFile);
    check(patcher::readListFolder(folder, patches, problem) && files() == "bubbles-0.4.bps clouds-1.1.bps", "without a list file the patches themselves are the list: " + files());
}

// What the editor does to hand a patch to others: a file name, the next version, a place in the folder.
void checkDeposit(const Bytes& from) {
    const auto named = [](const std::string& name, const std::string& version, const std::string& file) {
        const std::string made = patcher::patchFileName(name, version);
        check(made == file && patcher::plainPatchName(made), "\"" + name + "\" " + version + " becomes " + made);
    };
    named("Blasen und Regenbogen", "0.4", "blasen-und-regenbogen-0.4.bps");
    named("  Über Öl & Straße!  ", "1.0", "ueber-oel-strasse-1.0.bps");
    named("U\xCC\x88" "ber", "1.0", "ueber-1.0.bps");        // an umlaut out of two characters, as some file systems have it
    named("Señor Café", "2", "senor-cafe-2.bps");
    named("../../etc/passwd", "../1", "etc-passwd-1.bps");
    named("a\\b:c\nd", "1 beta", "a-b-c-d-1-beta.bps");
    named("\xE3\x83\x9E\xE3\x83\xAA\xE3\x82\xAA", "0.1", "patch-0.1.bps");
    named("v1.2.3", "0.1", "v1-2-3-0.1.bps");
    check(patcher::patchFileName(std::string(5000, 'x'), std::string(5000, '1')).size() < 128, "a file name stays short");

    // macOS takes letters with a mark apart in the names of files; keyboards write them as one
    const auto together = [](const std::string& apart, const std::string& expected) {
        const std::string made = patcher::composed(apart);
        check(made == expected, "put together: " + made);
    };
    together("Wu\xCC\x88ste mit O\xCC\x88l", "Wüste mit Öl");
    together("Fac\xCC\xA7" "ade, Man\xCC\x83" "ana, a\xCC\x80 e\xCC\x81 I\xCC\x82 A\xCC\x8A", "Façade, Mañana, à é Î Å");
    together("Straße über Öl", "Straße über Öl");
    together("\xCC\x88x Y\xCC\x88 z\xCC\x88 \xCC", "\xCC\x88x Y\xCC\x88 z\xCC\x88 \xCC");      // nothing to put it on

    const Bytes clouds = changed(from, 31), plain = core::makePatch(from, clouds);
    const auto listed = [&](const std::string& name, const std::string& version) {
        const Bytes patch = testPatch(from, clouds, name, version);
        return patcher::checkListed(patcher::listEntry("x.bps", patch), &patch);
    };
    const auto next = [&](const std::vector<std::string>& versions, const std::string& expected) {
        std::vector<patcher::ListedPatch> patches = {listed("Other", "7.7")};
        for (const std::string& version : versions) patches.push_back(listed("Clouds", version));
        const std::string found = patcher::nextVersion(patches, " clouds ");
        check(found == expected, "after " + (versions.empty() ? "nothing" : versions.back()) + " comes " + found);
    };
    next({}, "0.1");
    next({"0.4"}, "0.5");
    next({"1.10", "1.9"}, "1.11");
    next({"1.9"}, "1.10");
    next({"3"}, "4");
    next({"1.0 beta"}, "1.1");
    next({"beta"}, "beta 2");
    next({"99999999999999999999"}, "100000000000000000000");
    next({"0.09"}, "0.10");
    const std::vector<patcher::ListedPatch> desert = {listed("Wüste", "0.3")};
    check(patcher::nextVersion(desert, "wu\xCC\x88ste") == "0.4", "a name counts as the same when it is only written apart: " + patcher::nextVersion(desert, "wu\xCC\x88ste"));

    const ScratchFolder scratch("deposit");
    const std::string folder = (scratch.path() / "patches").string();
    const auto files = [&](const std::string& where) {
        std::vector<patcher::ListedPatch> patches;
        std::string names, ignored;
        patcher::readListFolder(where, patches, ignored);
        for (const patcher::ListedPatch& patch : patches) names += (names.empty() ? "" : " ") + patch.entry.file;
        return names;
    };
    patcher::PatchPackage package;
    package.name = "Clouds";
    package.version = "0.1";
    package.description = "Clouds over the desert.";
    package.preview = previewPng(64, 48);
    std::string file, problem;
    const std::string notes = "ASM notes: Clouds 0.1\n\nIn short      1 hijack\n";
    const Bytes written(notes.begin(), notes.end());
    check(patcher::depositPatch(folder, plain, package, file, problem, notes) && file == "clouds-0.1.bps" && fs::exists(scratch.path() / "patches" / patcher::kListFile), "a patch goes into a folder that was not there: " + file + problem);
    std::vector<patcher::ListedPatch> patches;
    check(patcher::readListFolder(folder, patches, problem) && patches.size() == 1 && can(patches[0]), "and is in its list");
    check(problem.empty() && scratch.get("patches/clouds-0.1 - ASM notes.txt") == written, "its notes lie next to it");
    if (patches.size() == 1) {
        const patcher::PatchPackage& read = patches[0].info.package;
        check(read.name == "Clouds" && read.version == "0.1" && read.description == package.description && read.preview == package.preview, "with name, version, description and picture");
        const patcher::Outcome made = patcher::applyJob(from, patches[0].bytes, "");
        check(made.ok && made.rom == clouds, "and makes its game, byte for byte");
    }

    // what is there stays there
    const Bytes first = scratch.get("patches/clouds-0.1.bps"), list = scratch.get("patches/index.json");
    const Bytes later = core::makePatch(from, changed(from, 35));
    const auto refused = [&](const std::string& what, const Bytes& patch, const std::string& word) {
        const bool done = patcher::depositPatch(folder, patch, package, file, problem);
        check(!done && file.empty() && !problem.empty() && problem.find(word) != std::string::npos && scratch.get("patches/clouds-0.1.bps") == first && scratch.get("patches/index.json") == list && files(folder) == "clouds-0.1.bps", what + " is refused: " + problem);
    };
    refused("a version that is there", later, "0.2");
    package.name = "CLOUDS ";
    package.version = "0.01";
    refused("the same version written differently", later, "0.2");
    package.name = "   ";
    refused("a patch without a name", later, "Name");
    package.name = "Clouds";
    package.version = "0.2";
    refused("a game instead of a patch", from, "Patch");
    refused("a patch that brings the whole game along", core::makePatch(Bytes(1024, 0), from), "Spiel");
    refused("a damaged patch", Bytes(later.begin(), later.end() - 1), "");
    package.version.clear();
    scratch.put("patches/clouds-0.2 - ASM notes.txt", Bytes(written.begin(), written.end() - 8));       // of a patch that is gone
    check(patcher::depositPatch(folder, later, package, file, problem, notes) && file == "clouds-0.2.bps" && files(folder) == "clouds-0.2.bps clouds-0.1.bps", "without a version it gets the next one, and the newest stands first: " + files(folder) + problem);
    check(scratch.get("patches/clouds-0.1.bps") == first, "the older one is untouched");
    check(scratch.get("patches/clouds-0.2 - ASM notes.txt") == written, "notes without a patch give way to those of the new one");

    // another name whose file would be called the same
    package.name = "Clo\xCC\x81uds";
    package.version = "0.1";
    check(!patcher::depositPatch(folder, later, package, file, problem) && problem.find("0.3") != std::string::npos, "a version whose file is there is refused with one that is free: " + problem);
    package.version.clear();
    check(patcher::depositPatch(folder, later, package, file, problem) && file == "clouds-0.3.bps", "and without a version it gets that one: " + file + problem);
    check(!fs::exists(scratch.path() / "patches" / "clouds-0.3 - ASM notes.txt"), "without notes there is no file for them");
    check(patcher::readListFolder(folder, patches, problem) && patches.size() == 3 && std::ranges::any_of(patches, [](const patcher::ListedPatch& patch) { return patch.info.package.name == "Clóuds"; }), "its name is written with whole letters");
    package.name = "Clouds";

    // where it goes when a person points at a folder
    check(patcher::depositFolder(folder) == folder, "a folder of patches is taken as it is");
    check(patcher::depositFolder(scratch.text()) == folder, "in any other folder the patches get one of their own: " + patcher::depositFolder(scratch.text()));
    fs::create_directories(scratch.path() / "empty");
    check(patcher::depositFolder((scratch.path() / "empty").string()) == (scratch.path() / "empty").string(), "an empty folder is taken as it is");
    check(patcher::depositFolder((scratch.path() / "new").string()) == (scratch.path() / "new").string(), "so is one that is not there yet");
    // alone in its folder: which of several strangers is named depends on the order the system lists them in
    const fs::path beside = scratch.path() / "beside";
    fs::create_directories(beside);
    scratch.put("beside/game.sfc", from);
    package.version = "0.3";
    check(!patcher::depositPatch(beside.string(), later, package, file, problem) && problem.find("game.sfc") != std::string::npos && files(beside.string()) == "" && std::distance(fs::directory_iterator(beside), fs::directory_iterator()) == 1, "nothing is put beside a game: " + problem);
    check(!patcher::depositPatch((scratch.path() / "a" / "b").string(), later, package, file, problem) && !problem.empty() && !fs::exists(scratch.path() / "a"), "a folder in a folder that is not there is refused: " + problem);
}

// How much of its target a BPS file brings along itself.
void checkOwnBytes(const Bytes& from) {
    Bytes to = from;
    std::copy(from.begin() + 0x100000, from.begin() + 0x101000, to.begin() + 0x300000);
    check(core::bpsOwnBytes(core::makePatch(from, to)) == 0, "a moved level is taken from the original");
    check(core::bpsOwnBytes(core::makePatch(from, changed(from, 41))) >= 190, "new data is brought along");
    const uint64_t whole = core::bpsOwnBytes(core::makePatch(Bytes(1024, 0), from));
    check(whole > from.size() / 2, "a patch from nothing brings the whole game along: " + std::to_string(whole) + " bytes");
    check(core::bpsOwnBytes(Bytes{'B', 'P', 'S', '1'}) == 0 && core::bpsOwnBytes(Bytes()) == 0, "a broken file brings nothing");
}

void checkHostile(const Bytes& from) {
    // The files come from strangers. Whatever is in them, the call must end, quickly, with the image unchanged.
    const Bytes target = [&] {
        Bytes to = from;
        std::copy(from.begin() + 0x10000, from.begin() + 0x12000, to.begin() + 0x30000);
        to[3] ^= 7;
        return to;
    }();
    const Bytes goodBps = core::makePatch(from, target);
    const Bytes goodIps = {'P', 'A', 'T', 'C', 'H', 0, 0, 0x10, 0, 3, 1, 2, 3, 0, 0, 0x40, 0, 0, 0, 0x10, 9, 'E', 'O', 'F'};
    std::mt19937 random(31337);
    const auto start = std::chrono::steady_clock::now();
    int changedOnFailure = 0, crashes = 0, slow = 0;
    constexpr int kRuns = 4000;
    for (int run = 0; run < kRuns; ++run) {
        Bytes patch = (run & 1) ? goodBps : goodIps;
        const int how = static_cast<int>(random() % 5);
        if (how == 0 && !patch.empty()) patch[random() % patch.size()] = static_cast<uint8_t>(random());
        else if (how == 1 && patch.size() > 1) patch.resize(random() % patch.size());
        else if (how == 2) patch.insert(patch.begin() + static_cast<std::ptrdiff_t>(random() % (patch.size() + 1)), static_cast<uint8_t>(random()));
        else if (how == 3 && patch.size() > 20) {
            const size_t at = 4 + random() % 12;
            for (size_t k = 0; k < 1 + random() % 4; ++k) patch[at + k] = static_cast<uint8_t>(random());
        } else {
            const size_t n = random() % 200;
            for (size_t k = 0; k < n && 5 + k < patch.size(); ++k) patch[5 + k] = static_cast<uint8_t>(random());
        }
        if ((run & 1) && (random() & 1)) sealBps(patch);
        const auto one = std::chrono::steady_clock::now();
        Bytes image = from;
        std::string problem;
        const bool applied = core::applyPatch(image, patch, problem);
        if (!applied && image != from) ++changedOnFailure;
        if (applied && image.size() > core::kLargestImage) ++crashes;
        patcher::applyJob(from, patch, "");
        patcher::inspectPatch(patch, "");
        if (seconds(one) > 5.0) ++slow;
    }
    check(changedOnFailure == 0 && crashes == 0, "fuzz: " + std::to_string(kRuns) + " damaged patches, image unchanged on every failure, none over the largest size");
    check(slow == 0, "fuzz: none of them took long (" + std::to_string(seconds(start)) + " s in all)");

    // crafted ones
    const auto timed = [&](const std::string& what, const Bytes& patch) {
        const auto one = std::chrono::steady_clock::now();
        Bytes image = from;
        std::string problem;
        const bool applied = core::applyPatch(image, patch, problem);
        const double took = seconds(one);
        check(!applied && image == from && took < 5.0, what + ": refused in " + std::to_string(took) + " s, " + problem);
    };
    // 400000 IPS records of 8 bytes each stand for 65535 bytes of one value: 26 gigabytes if they were all written
    Bytes bomb = {'P', 'A', 'T', 'C', 'H'};
    for (int k = 0; k < 400000; ++k) bomb.insert(bomb.end(), {0, 0, 0, 0, 0, 0xFF, 0xFF, 0x41});
    bomb.insert(bomb.end(), {'E', 'O', 'F'});
    timed("IPS with 400000 repeat records", bomb);
    timed("IPS with a record at 0xFFFFFF", Bytes{'P', 'A', 'T', 'C', 'H', 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 1, 'E', 'O', 'F'});
    timed("IPS with only the end mark", Bytes{'P', 'A', 'T', 'C', 'H', 'E', 'O', 'F'});
    timed("IPS that is only its start", Bytes{'P', 'A', 'T', 'C', 'H'});
    // BPS with huge sizes and numbers, checksums fitting
    const auto bpsWith = [&](const Bytes& middle) {
        Bytes patch = {'B', 'P', 'S', '1'};
        patch.insert(patch.end(), middle.begin(), middle.end());
        const uint32_t source = core::crc32(from);
        for (int k = 0; k < 4; ++k) patch.push_back(static_cast<uint8_t>(source >> (8 * k)));
        patch.insert(patch.end(), 4, 0);
        patch.insert(patch.end(), 4, 0);
        sealBps(patch);
        return patch;
    };
    Bytes sizes;
    const auto number = [&](Bytes& out, uint64_t value) {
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
    };
    number(sizes, from.size());
    number(sizes, uint64_t{1} << 62);
    number(sizes, 0);
    timed("BPS with a target of 2^62 bytes", bpsWith(sizes));
    sizes.clear();
    number(sizes, from.size());
    number(sizes, 100);
    number(sizes, uint64_t{1} << 62);
    timed("BPS with metadata of 2^62 bytes", bpsWith(sizes));
    sizes.clear();
    number(sizes, from.size());
    number(sizes, 100);
    number(sizes, 0);
    number(sizes, (uint64_t{1} << 61) << 2 | 2);   // a copy action of 2^61 bytes
    number(sizes, 0);
    timed("BPS with an action of 2^61 bytes", bpsWith(sizes));
    sizes.clear();
    number(sizes, from.size());
    number(sizes, 100);
    number(sizes, 0);
    for (int k = 0; k < 3; ++k) {
        number(sizes, (9ull << 2) | 2);                       // copy 10 bytes from the source
        number(sizes, (uint64_t{1} << 61) << 1);              // move forward by a very long way
    }
    timed("BPS with positions that run away", bpsWith(sizes));
    sizes.clear();
    number(sizes, from.size());
    number(sizes, 100);
    number(sizes, 0);
    number(sizes, (9ull << 2) | 3);
    number(sizes, (uint64_t{1} << 40) << 1);
    timed("BPS that copies from the target beyond what is written", bpsWith(sizes));
    timed("BPS with ten bytes of 0xFF as a number", bpsWith(Bytes(10, 0x7F)));
    timed("BPS that is only its start", Bytes{'B', 'P', 'S', '1'});
    timed("BPS without actions", bpsWith(Bytes{0x80 | 0, 0x80 | 5, 0x80}));
}

double luminance(uint32_t rgb) {
    const auto channel = [](uint32_t value) {
        const double c = value / 255.0;
        return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel((rgb >> 16) & 0xFF) + 0.7152 * channel((rgb >> 8) & 0xFF) + 0.0722 * channel(rgb & 0xFF);
}

double contrast(uint32_t a, uint32_t b) {
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

void checkPalette() {
    constexpr double kText = 4.5, kSymbol = 3.0;
    const struct { const char* name; const patcher::Scheme* scheme; } schemes[] = {{"light", &patcher::kLight}, {"dark", &patcher::kDark}};
    for (const auto& one : schemes) {
        const patcher::Scheme& s = *one.scheme;
        const auto text = [&](const char* what, uint32_t front, uint32_t back) {
            const double ratio = contrast(front, back);
            check(ratio >= kText, std::string(one.name) + ": " + what + " " + std::to_string(ratio).substr(0, 4) + ":1");
        };
        text("text on the background", s.text, s.background);
        text("text on the cards", s.text, s.surface);
        text("quiet text on the background", s.textQuiet, s.background);
        text("quiet text on the cards", s.textQuiet, s.surface);
        text("tick on the cards", s.good, s.surface);
        text("warning on the cards", s.warning, s.surface);
        text("stop on the cards", s.bad, s.surface);
        text("button text", s.accentText, s.accent);
        const auto symbol = [&](const char* what, uint32_t front, uint32_t back) {
            const double ratio = contrast(front, back);
            check(ratio >= kSymbol, std::string(one.name) + ": " + what + " " + std::to_string(ratio).substr(0, 4) + ":1");
        };
        symbol("button against the background", s.accent, s.background);
        symbol("card border against the background", s.border, s.background);
        symbol("card border against the card", s.border, s.surface);
    }
}

// Start of the longest stretch of one value in the second half: room for a moved level.
size_t freeSpace(const Bytes& image, size_t& length) {
    size_t bestAt = 0;
    length = 0;
    for (size_t at = image.size() / 2; at < image.size();) {
        size_t end = at;
        while (end < image.size() && image[end] == image[at]) ++end;
        if (end - at > length) {
            length = end - at;
            bestAt = at;
        }
        at = end;
    }
    return bestAt;
}

// A relocated level on the real image, when there is one.
void checkRealImage(const std::string& path) {
    Bytes from;
    std::string problem;
    if (!patcher::readWhole(path, patcher::kLargestRomFile, from, problem)) {
        check(false, "the real image can be read: " + problem);
        return;
    }
    check(core::crc32(from) == core::kOriginalChecksum || core::crc32(from) == core::kStandaloneOriginalChecksum, "the image is one of the originals");
    size_t bestLength = 0;
    const size_t bestAt = freeSpace(from, bestLength);
    constexpr size_t kLevel = 3000, kOld = 0x1C0000;
    check(bestLength >= kLevel + 16, "free space of " + std::to_string(bestLength) + " bytes found for a moved level");
    Bytes to = from;
    std::copy(from.begin() + kOld, from.begin() + kOld + kLevel, to.begin() + static_cast<std::ptrdiff_t>(bestAt + 8));
    to[0x1234] ^= 0xFF;
    to[0x1235] ^= 0xFF;
    to[0x1236] ^= 0xFF;
    const auto start = std::chrono::steady_clock::now();
    const Bytes patch = core::makePatch(from, to);
    const Stats stats = analyse(from, to, patch);
    Bytes image = from;
    check(core::applyPatch(image, patch, problem) && image == to, "real image: a moved level round-trips " + problem);
    check(stats.literalOriginal == 0 && patch.size() < 100, "real image: a moved level of " + std::to_string(kLevel) + " bytes: patch " + std::to_string(patch.size()) + " bytes, original bytes written out " + std::to_string(stats.literalOriginal) + ", copied " + std::to_string(stats.sourceCopy) + ", " + std::to_string(seconds(start)).substr(0, 4) + " s");
    // The same through the job, with and without header.
    const Bytes headered = withHeader(from);
    patcher::PatchInfo info = patcher::inspectPatch(patch, "");
    check(patcher::inspectRom(from, patch, info).mark == patcher::Mark::Good && patcher::inspectRom(headered, patch, info).hasCopierHeader, "real image: ROM recognised with and without header");
    check(patcher::applyJob(headered, patch, "").rom == to && core::cartridgeImage(headered) == from && core::cartridgeImage(from) == from, "real image: the same result from a file with the header");
    check(core::cartridgeImage(withHeader(to)) == to, "real image: an edited game is found behind the header by its own checksum");
    patcher::PatchInfo plain = patcher::inspectPatch(Bytes{'P', 'A', 'T', 'C', 'H', 0, 0, 0, 0, 1, 1, 'E', 'O', 'F'}, "");
    check(patcher::inspectRom(from, Bytes{'P', 'A', 'T', 'C', 'H', 0, 0, 0, 0, 1, 1, 'E', 'O', 'F'}, plain).mark == patcher::Mark::Warning, "real image: IPS without a sign of its place has a warning on the original, too");
    Bytes noted = withOwnChecksum(to);
    const Bytes sure = makeIps(from, noted), behind = makeIps(headered, withHeader(noted));
    for (const Bytes& ips : {sure, behind}) {
        const patcher::Outcome outcome = patcher::applyJob(from, ips, "");
        check(outcome.ok && outcome.rom == noted && outcome.warning.empty(), "real image: IPS with the checksum of the game is right on the original, without a warning");
    }
}

void writeFixtures(const std::string& folder, const std::string& romPath) {
    Bytes from;
    std::string problem;
    if (!patcher::readWhole(romPath, patcher::kLargestRomFile, from, problem)) {
        check(false, "fixtures need the real image: " + problem);
        return;
    }
    fs::create_directories(folder);
    Bytes to = from;
    size_t room = 0;
    const size_t place = freeSpace(from, room);
    std::copy(from.begin() + 0x1C0000, from.begin() + 0x1C0000 + 2000, to.begin() + static_cast<std::ptrdiff_t>(place + 8));
    to[0x1234] ^= 1;
    patcher::PatchPackage meta;
    meta.name = "Demo patch";
    meta.author = "Test author";
    meta.version = "1.0";
    meta.description = "A small change for checking the windows.";
    meta.preview = previewPng(192, 108);
    const Bytes patch = patcher::withMetadata(core::makePatch(from, to), patcher::packageText(meta));
    const auto put = [&](const char* name, const Bytes& bytes) { std::ofstream(fs::path(folder) / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())); };
    put("demo.bps", patch);
    Bytes broken = patch;
    broken[broken.size() / 2] ^= 0x20;
    put("broken.bps", broken);
    put("demo.ips", Bytes{'P', 'A', 'T', 'C', 'H', 0, 0x12, 0x34, 0, 1, 0xFF, 'E', 'O', 'F'});
    put("not-a-patch.bin", Bytes(300, 'x'));
    const Bytes ups = {'U', 'P', 'S', '1', 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    put("other.ups", ups);
    const Bytes otherRom = makeImage(77, 0x200000);
    put("other-version.sfc", otherRom);
    const Bytes headered = withHeader(from);
    put("with-header.sfc", headered);
    put("already.sfc", to);
    check(true, "fixtures written to " + folder);
}

} // namespace

int main(int argc, char** argv) {
    std::string romPath, fixtures, only;
    for (int k = 1; k + 1 < argc; ++k) {
        if (std::strcmp(argv[k], "--rom") == 0) romPath = argv[k + 1];
        if (std::strcmp(argv[k], "--fixtures") == 0) fixtures = argv[k + 1];
        if (std::strcmp(argv[k], "--only") == 0) only = argv[k + 1];
    }
    const auto part = [&](const char* name) { return only.empty() || only == name; };
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    i18n::setCurrent(i18n::Language::German);
    const Bytes from = makeImage(1);
    check(core::crc32(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926, "CRC-32 of the usual test text");
    if (part("trips")) checkRoundTrips(from);
    if (part("edits")) checkRandomEdits();
    if (part("core")) {
        checkIps();
        checkIpsPlace();
        checkPackageText();
        checkVerdicts(from);
        checkFiles(from);
        checkPicture(from);
        checkPalette();
    }
    if (part("lists")) {
        checkOwnBytes(from);
        checkList(from);
        checkListFolder(from);
        checkListedPictures(from);
        checkDeposit(from);
    }
    if (part("hostile")) checkHostile(makeImage(5, 0x40000));
    if (part("real") && !romPath.empty()) {
        checkRealImage(romPath);
        if (!fixtures.empty()) writeFixtures(fixtures, romPath);
    }
    std::printf("%d checks, %d failed\n", gChecks, gFailed);
    return gFailed == 0 ? 0 : 1;
}
