#ifndef SMAS_PATCHER_PATCHLIST_H
#define SMAS_PATCHER_PATCHLIST_H

// Patches to choose from: BPS files in one folder and a text file that names them. The folder lies beside the program,
// beside the web page or behind an address.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "PatchJob.h"

namespace smas {
namespace patcher {

constexpr char kListFolder[] = "patches";
constexpr char kListFile[] = "index.json";
constexpr size_t kLargestListBytes = 1024 * 1024;
constexpr uintmax_t kLargestPatchFile = 64 * 1024 * 1024;
constexpr uintmax_t kLargestPictureFile = 8 * 1024 * 1024;

// The picture that lies beside a patch under the same name, for the game the patch makes.
struct PictureEntry {
    std::string file;           // a plain name, empty without a picture
    uint64_t size = 0;
    uint32_t checksum = 0;      // CRC-32 of all its bytes
    bool operator==(const PictureEntry&) const = default;
};
// "png" or "jpg" for a whole picture of that kind with nothing behind it, by its bytes; empty for anything else.
std::string pictureEnding(const std::vector<uint8_t>& bytes);
// Whether a file is a picture by its name (.png, .jpg, .jpeg), without any folder.
bool plainPictureName(const std::string& file);

// What a list says about one patch file.
struct ListEntry {
    std::string file;           // a plain name, never a path
    uint64_t size = 0;
    uint32_t checksum = 0;      // listChecksum of its bytes
    PictureEntry picture = {};
    // The same patch, whatever picture goes with it.
    bool operator==(const ListEntry& other) const { return file == other.file && size == other.size && checksum == other.checksum; }
};

// A BPS file ends with the CRC-32 of all bytes before it. Taken over the whole file, the CRC-32 of every intact BPS
// file is therefore the same number, so the last four bytes stay out.
uint32_t listChecksum(const std::vector<uint8_t>& patch);
ListEntry listEntry(const std::string& file, const std::vector<uint8_t>& patch);

// Whether a list may name this file: a BPS file by its ending, without any folder.
bool plainPatchName(const std::string& file);

struct PatchList {
    std::vector<ListEntry> entries;
    std::string address;        // of the folder where newer patches are, or empty
};
std::string listText(const PatchList& list);
// False when the text is no list, or when one of its lines is wrong; `list` is empty then.
bool parseList(const std::string& text, PatchList& list);

// A patch of a list, held against what the list says about it.
struct ListedPatch {
    ListEntry entry;
    Mark mark = Mark::Bad;          // good: it can be chosen
    std::string problem;            // a few words; empty when it can be chosen
    PatchInfo info;
    std::vector<uint8_t> bytes;     // empty unless it can be chosen
    std::vector<uint8_t> picture;   // of the file beside it; empty when there is none

    std::string title() const;      // its name, else the name of the file
    std::string line() const;       // version and original, else the problem
};
// `bytes` is null when the file is not there.
ListedPatch checkListed(const ListEntry& entry, const std::vector<uint8_t>* bytes);

// Order of a new list: by name, and of one name the highest version first.
bool listedBefore(const ListedPatch& a, const ListedPatch& b);

// Whether both are the same version of a patch by the same name. Names that make the same file name count as the same.
bool sameVersion(const PatchPackage& a, const PatchPackage& b);
// The version after the highest one of the patches by that name: its last number raised by one, further while its file
// is there already. The first is 0.1.
std::string nextVersion(const std::vector<ListedPatch>& patches, const std::string& name);
// A file name out of both that every system and every server takes.
std::string patchFileName(const std::string& name, const std::string& version);

// The address of the web page, as a person types it, becomes that of the patch folder. Empty when it is no address.
// Outside one's own network it is always an encrypted one.
std::string listAddress(const std::string& typed);
// The address of one file in that folder. The check sum in it keeps an older copy of the file out of any cache.
std::string listedAddress(const std::string& folderAddress, const ListEntry& entry);
std::string listedAddress(const std::string& folderAddress, const PictureEntry& picture);

// Gets a file over the network: gives the HTTP status, or 0 when nobody answers. Of a file with more than `most` bytes
// nothing is kept.
using Fetch = std::function<int(const std::string& address, uint64_t most, std::vector<uint8_t>& bytes)>;
constexpr int kFetched = 200;
// The list in the folder behind an address. Gives a few words when there is none to be had, else nothing.
std::string fetchList(const std::string& folderAddress, const Fetch& fetch, std::vector<ListEntry>& entries);
ListedPatch fetchListed(const std::string& folderAddress, const ListEntry& entry, const Fetch& fetch);

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_PATCHLIST_H
