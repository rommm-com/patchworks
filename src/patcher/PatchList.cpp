#include "PatchList.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <string_view>
#include "../i18n/I18n.h"
#include "../server/Json.h"

using smas::i18n::tr;
using smas::server::Json;

namespace smas {
namespace patcher {

namespace {

constexpr int kListVersion = 1;
constexpr char kVersionField[] = "patchwerk-list";
constexpr char kPatchesField[] = "patches";
constexpr char kAddressField[] = "address";
constexpr char kPictureField[] = "picture";
constexpr char kPatchEnding[] = ".bps";
constexpr std::array<std::string_view, 3> kPictureEndings = {".png", ".jpg", ".jpeg"};
constexpr std::array<uint8_t, 8> kPngStart = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr std::string_view kPngEnd = "IEND";
constexpr size_t kPngChunkFrame = 12;       // length, name and check sum around the data of a chunk
constexpr size_t kLongestName = 255;        // no usual file system takes a longer one
constexpr size_t kBpsSumBytes = 4;
constexpr char kBetween[] = " \xC2\xB7 ";
constexpr char kFirstVersion[] = "0.1";
constexpr char kNameless[] = "patch";       // a file name when nothing of the patch's name can stand in one
constexpr size_t kLongestPart = 50;

// The letters from U+00C0 on, small and capital ones alike.
constexpr std::array<std::string_view, 32> kPlainLetters = {
    "a", "a", "a", "a", "ae", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
    "d", "n", "o", "o", "o", "o", "oe", "", "o", "u", "u", "u", "ue", "y", "th", "ss"};

std::string lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
    return text;
}

bool digit(char letter) { return letter >= '0' && letter <= '9'; }

std::string trimmed(const std::string& text) {
    const size_t from = text.find_first_not_of(" \t\r\n");
    return from == std::string::npos ? std::string() : text.substr(from, text.find_last_not_of(" \t\r\n") - from + 1);
}

// Small letters, digits and between them `others`; dashes stand for everything else.
std::string plainPart(const std::string& written, std::string_view others) {
    constexpr unsigned char kLetters = 0xC3, kMarks = 0xCC;     // U+00C0 on; marks that belong to the letter before
    const std::string text = composed(written);
    std::string plain;
    bool gap = false;
    for (size_t at = 0; at < text.size() && plain.size() < kLongestPart; ++at) {
        const unsigned char letter = static_cast<unsigned char>(text[at]);
        const bool pair = at + 1 < text.size();
        std::string add;
        if (letter < 0x80 && std::isalnum(letter)) add = static_cast<char>(std::tolower(letter));
        else if (others.find(text[at]) != std::string_view::npos) add = text[at];
        else if (letter == kLetters && pair) add = kPlainLetters[static_cast<unsigned char>(text[++at]) & 31];
        else if (letter == kMarks && pair) {
            ++at;
            continue;
        }
        if (!add.empty() && gap && !plain.empty()) plain += '-';
        gap = add.empty();
        plain += add;
    }
    const auto edge = [](char letter) { return !std::isalnum(static_cast<unsigned char>(letter)); };
    while (!plain.empty() && edge(plain.back())) plain.pop_back();
    plain.erase(plain.begin(), std::ranges::find_if_not(plain, edge));
    return plain;
}

// Its last number raised by one; what stands behind it falls away.
std::string raised(const std::string& version) {
    const auto last = std::find_if(version.rbegin(), version.rend(), digit);
    if (last == version.rend()) return version + " 2";
    std::string next(version.begin(), last.base());
    size_t at = next.size();
    while (at > 0 && next[at - 1] == '9') next[--at] = '0';
    if (at > 0 && digit(next[at - 1])) ++next[at - 1];
    else next.insert(at, 1, '1');
    return next;
}

// Takes the number that stands at `at`, without leading zeros.
std::string takeDigits(const std::string& text, size_t& at) {
    while (at < text.size() && text[at] == '0') ++at;
    const size_t from = at;
    while (at < text.size() && digit(text[at])) ++at;
    return text.substr(from, at - from);
}

// Below 0 when `a` is the lower version. Digits count as numbers, so 1.10 comes after 1.9.
int compareVersions(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            const std::string left = takeDigits(a, i), right = takeDigits(b, j);
            if (left.size() != right.size()) return left.size() < right.size() ? -1 : 1;
            if (left != right) return left < right ? -1 : 1;
        } else if (a[i] != b[j]) {
            return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]) ? -1 : 1;
        } else {
            ++i;
            ++j;
        }
    }
    return static_cast<int>(i < a.size()) - static_cast<int>(j < b.size());
}

bool plainHost(const std::string& authority) {
    const size_t colon = authority.find(':');
    const std::string host = authority.substr(0, colon);
    if (host.empty() || !std::ranges::all_of(host, [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-'; })) return false;
    if (colon == std::string::npos) return true;
    const std::string port = authority.substr(colon + 1);
    return !port.empty() && std::ranges::all_of(port, digit);
}

// Within one's own network nobody hands out certificates: a private IPv4 address, or a name without a domain.
bool ownNetwork(const std::string& host) {
    if (host.find('.') == std::string::npos || host.ends_with(".local")) return true;
    int a = 0, b = 0, c = 0, d = 0, used = 0;
    if (std::sscanf(host.c_str(), "%3d.%3d.%3d.%3d%n", &a, &b, &c, &d, &used) != 4 || static_cast<size_t>(used) != host.size()) return false;
    return a == 10 || a == 127 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) || (a == 100 && b >= 64 && b < 128);
}

// A name without any folder that every system can store.
bool plainName(const std::string& file) {
    if (file.empty() || file.size() > kLongestName || file[0] == '.' || validUtf8(file) != file) return false;
    return std::ranges::none_of(file, [](unsigned char c) { return c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':'; });
}

// Whether the chunks of a PNG file lead to its end chunk, and that one to the end of the file.
bool wholePng(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < kPngStart.size() || !std::equal(kPngStart.begin(), kPngStart.end(), bytes.begin())) return false;
    for (size_t at = kPngStart.size(); bytes.size() - at >= kPngChunkFrame;) {
        const size_t length = (size_t{bytes[at]} << 24) | (size_t{bytes[at + 1]} << 16) | (size_t{bytes[at + 2]} << 8) | bytes[at + 3];
        if (length > bytes.size() - at - kPngChunkFrame) return false;
        const bool last = std::equal(kPngEnd.begin(), kPngEnd.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 4));
        at += kPngChunkFrame + length;
        if (last) return at == bytes.size();
    }
    return false;
}

bool wholeJpeg(const std::vector<uint8_t>& bytes) {
    const size_t size = bytes.size();
    return size > 5 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF && bytes[size - 2] == 0xFF && bytes[size - 1] == 0xD9;
}

// Reads size and check sum of a line. False when one of them is wrong.
bool readMeasures(const Json& line, uintmax_t most, uint64_t& size, uint32_t& checksum) {
    const double written = line["size"].asNumber(-1.0);
    if (written < 0.0 || written > static_cast<double>(most) || written != std::floor(written)) return false;
    size = static_cast<uint64_t>(written);
    return parseChecksum(line["crc32"].text(), checksum);
}

Json measures(const std::string& file, uint64_t size, uint32_t checksum) {
    return Json::object({{"file", file}, {"size", static_cast<double>(size)}, {"crc32", checksumText(checksum)}});
}

std::string addressOf(const std::string& folderAddress, const std::string& file, uint32_t checksum) {
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::string address = folderAddress;
    for (const unsigned char letter : file) {
        if (letter < 0x80 && (std::isalnum(letter) || letter == '-' || letter == '.' || letter == '_' || letter == '~')) address += static_cast<char>(letter);
        else address += {'%', kDigits[letter >> 4], kDigits[letter & 15]};
    }
    return address + "?" + checksumText(checksum);
}

} // namespace

std::string pictureEnding(const std::vector<uint8_t>& bytes) {
    return wholePng(bytes) ? "png" : wholeJpeg(bytes) ? "jpg" : "";
}

bool plainPictureName(const std::string& file) {
    return plainName(file) && std::ranges::any_of(kPictureEndings, [name = lower(file)](std::string_view ending) { return name.ends_with(ending); });
}

uint32_t listChecksum(const std::vector<uint8_t>& patch) {
    const bool sumAtEnd = core::patchFormat(patch) == core::PatchFormat::Bps && patch.size() > kBpsSumBytes;
    return core::crc32(patch.data(), patch.size() - (sumAtEnd ? kBpsSumBytes : 0));
}

ListEntry listEntry(const std::string& file, const std::vector<uint8_t>& patch) {
    return {file, patch.size(), listChecksum(patch), {}};
}

bool plainPatchName(const std::string& file) {
    return plainName(file) && lower(file).ends_with(kPatchEnding);
}

std::string listText(const PatchList& list) {
    std::string text = "{\"" + std::string(kVersionField) + "\": " + std::to_string(kListVersion);
    if (!list.address.empty()) text += ", \"" + std::string(kAddressField) + "\": " + Json(list.address).dump();
    text += ", \"" + std::string(kPatchesField) + "\": [";
    for (size_t k = 0; k < list.entries.size(); ++k) {
        const ListEntry& entry = list.entries[k];
        text += k == 0 ? "\n  " : ",\n  ";
        Json line = measures(entry.file, entry.size, entry.checksum);
        if (!entry.picture.file.empty()) line.add(kPictureField, measures(entry.picture.file, entry.picture.size, entry.picture.checksum));
        text += line.dump();
    }
    return text + "\n]}\n";
}

bool parseList(const std::string& text, PatchList& list) {
    list = PatchList();
    Json source;
    if (text.size() > kLargestListBytes || !Json::parse(text, source)) return false;
    if (source[kVersionField].asNumber() != kListVersion || !source[kPatchesField].isArray()) return false;
    const std::string address = source[kAddressField].text();
    if (source.has(kAddressField) && (address.empty() || listAddress(address) != address)) return false;
    std::vector<ListEntry> found;
    std::set<std::string> names;
    for (const Json& line : source[kPatchesField].items()) {
        ListEntry entry;
        entry.file = line["file"].text();
        if (!plainPatchName(entry.file) || !names.insert(entry.file).second) return false;
        if (!readMeasures(line, kLargestPatchFile, entry.size, entry.checksum)) return false;
        if (line.has(kPictureField)) {
            entry.picture.file = line[kPictureField]["file"].text();
            if (!plainPictureName(entry.picture.file) || !readMeasures(line[kPictureField], kLargestPictureFile, entry.picture.size, entry.picture.checksum)) return false;
        }
        found.push_back(std::move(entry));
    }
    list.entries = std::move(found);
    list.address = address;
    return true;
}

std::string ListedPatch::title() const {
    if (!info.package.name.empty()) return info.package.name;
    return entry.file.substr(0, entry.file.find_last_of('.'));
}

std::string ListedPatch::line() const {
    if (mark == Mark::Bad) return problem;
    const std::string sold = originalName(info.sourceChecksum);
    const std::string original = sold.empty() ? std::string(tr("Original")) + " " + checksumText(info.sourceChecksum) : sold;
    return info.package.version.empty() ? original : info.package.version + kBetween + original;
}

ListedPatch checkListed(const ListEntry& entry, const std::vector<uint8_t>* bytes) {
    ListedPatch patch;
    patch.entry = entry;
    if (bytes == nullptr) {
        patch.problem = tr("Datei fehlt");
        return patch;
    }
    if (listEntry(entry.file, *bytes) != entry) {
        patch.problem = tr("Datei verändert");
        return patch;
    }
    const PatchInfo info = inspectPatch(*bytes, std::string());
    if (info.mark == Mark::Bad || info.format != core::PatchFormat::Bps) {
        patch.problem = info.mark == Mark::Bad ? info.text : tr("kein BPS-Patch");
        return patch;
    }
    patch.mark = Mark::Good;
    patch.info = info;
    patch.bytes = *bytes;
    return patch;
}

bool listedBefore(const ListedPatch& a, const ListedPatch& b) {
    const std::string left = lower(a.title()), right = lower(b.title());
    if (left != right) return left < right;
    const int versions = compareVersions(a.info.package.version, b.info.package.version);
    return versions != 0 ? versions > 0 : a.entry.file < b.entry.file;
}

bool sameVersion(const PatchPackage& a, const PatchPackage& b) {
    return patchFileName(a.name, "") == patchFileName(b.name, "") && compareVersions(trimmed(a.version), trimmed(b.version)) == 0;
}

std::string nextVersion(const std::vector<ListedPatch>& patches, const std::string& name) {
    const std::string wanted = patchFileName(name, "");
    std::string highest;
    for (const ListedPatch& patch : patches) {
        const std::string version = trimmed(patch.info.package.version);
        if (patchFileName(patch.title(), "") == wanted && compareVersions(version, highest) > 0) highest = version;
    }
    std::string next = highest.empty() ? kFirstVersion : raised(highest);
    // A file may be called otherwise than its patch. There are no more taken names than patches.
    for (size_t tries = 0; tries < patches.size(); ++tries) {
        const std::string file = patchFileName(name, next);
        if (std::ranges::none_of(patches, [&](const ListedPatch& patch) { return patch.entry.file == file; })) break;
        next = raised(next);
    }
    return next;
}

std::string patchFileName(const std::string& name, const std::string& version) {
    const std::string first = plainPart(name, ""), second = plainPart(version, ".");
    return (first.empty() ? kNameless : first) + (second.empty() ? "" : "-" + second) + kPatchEnding;
}

std::string listAddress(const std::string& typed) {
    const size_t from = typed.find_first_not_of(" \t\r\n"), to = typed.find_last_not_of(" \t\r\n");
    if (from == std::string::npos) return {};
    std::string address = typed.substr(from, to - from + 1);
    if (std::ranges::any_of(address, [](unsigned char c) { return c <= 0x20 || c >= 0x7F || c == '"' || c == '<' || c == '>' || c == '\\'; })) return {};
    address = address.substr(0, address.find_first_of("?#"));
    const size_t mark = address.find("://");
    std::string scheme = mark == std::string::npos ? "https" : lower(address.substr(0, mark));
    if (scheme != "https" && scheme != "http") return {};
    const std::string rest = mark == std::string::npos ? address : address.substr(mark + 3);
    const size_t slash = std::min(rest.find('/'), rest.size());
    const std::string authority = rest.substr(0, slash);
    if (!plainHost(authority)) return {};
    if (!ownNetwork(lower(authority.substr(0, authority.find(':'))))) scheme = "https";
    // The page itself or the list in it may stand at the end; the folder is what counts.
    std::string path = rest.substr(slash);
    const size_t last = path.find_last_of('/');
    const std::string file = last == std::string::npos ? std::string() : lower(path.substr(last + 1));
    if (file.ends_with(".html") || file.ends_with(".json")) path.resize(last);
    while (path.ends_with('/')) path.pop_back();
    const std::string folder = std::string("/") + kListFolder;
    if (!path.ends_with(folder)) path += folder;
    return scheme + "://" + authority + path + "/";
}

std::string listedAddress(const std::string& folderAddress, const ListEntry& entry) {
    return addressOf(folderAddress, entry.file, entry.checksum);
}

std::string listedAddress(const std::string& folderAddress, const PictureEntry& picture) {
    return addressOf(folderAddress, picture.file, picture.checksum);
}

std::string fetchList(const std::string& folderAddress, const Fetch& fetch, std::vector<ListEntry>& entries) {
    entries.clear();
    std::vector<uint8_t> bytes;
    const int status = fetch(folderAddress + kListFile, kLargestListBytes, bytes);
    if (status != kFetched) return status == 0 ? tr("Nicht erreichbar") : tr("Keine Liste gefunden");
    PatchList list;
    if (!parseList(std::string(bytes.begin(), bytes.end()), list)) return tr("Liste nicht lesbar");
    entries = std::move(list.entries);
    return {};
}

ListedPatch fetchListed(const std::string& folderAddress, const ListEntry& entry, const Fetch& fetch) {
    std::vector<uint8_t> bytes;
    const int status = fetch(listedAddress(folderAddress, entry), entry.size, bytes);
    ListedPatch patch = checkListed(entry, status == kFetched ? &bytes : nullptr);
    if (status == 0) patch.problem = tr("Nicht erreichbar");
    if (patch.mark == Mark::Bad || entry.picture.file.empty()) return patch;
    // Without its picture a patch is as good as ever.
    const PictureEntry& wanted = entry.picture;
    if (fetch(listedAddress(folderAddress, wanted), wanted.size, bytes) != kFetched || bytes.size() != wanted.size) return patch;
    if (core::crc32(bytes.data(), bytes.size()) == wanted.checksum && !pictureEnding(bytes).empty()) patch.picture = std::move(bytes);
    return patch;
}

} // namespace patcher
} // namespace smas
