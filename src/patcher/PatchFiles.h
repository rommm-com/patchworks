#ifndef SMAS_PATCHER_PATCHFILES_H
#define SMAS_PATCHER_PATCHFILES_H

#include <string>
#include <vector>
#include "PatchJob.h"
#include "PatchList.h"

namespace smas {
namespace patcher {

// Files of a patch: the patch itself, the text next to it and the picture next to it. Paths are UTF-8.
struct PatchFile {
    std::vector<uint8_t> bytes;
    std::string sidecar;
    std::vector<uint8_t> picture;       // a PNG or JPEG file for the game the patch makes
};

constexpr uintmax_t kLargestRomFile = core::kLargestImage + core::kCopierHeader;

// Reads a whole file of at most `most` bytes. False with a message that says what to do.
bool readWhole(const std::string& path, uintmax_t most, std::vector<uint8_t>& bytes, std::string& problem);
bool readPatchFile(const std::string& path, PatchFile& file, std::string& problem);

// Writes `bytes` to a new file: complete under a temporary name first, renamed only when it is whole.
// Never touches `forbidden` (the files that were read). An existing target is replaced only with `replace`.
bool writeNewFile(const std::string& path, const std::vector<uint8_t>& bytes, bool replace, const std::vector<std::string>& forbidden, std::string& problem);

// The whole job on files. `outcome.text` tells the result in both cases. With `withPicture` the picture of the patch goes
// beside the new game under its name. It never takes the place of a file, not even with `replace`, and without it the
// game is as good as ever.
bool patchFiles(const std::string& romPath, const std::string& patchPath, const std::string& targetPath, bool replace, bool withPicture, Outcome& outcome);
// The same with a patch that is in memory already, such as one of a list. `forbidden` names files besides the ROM that
// must not be the target.
bool patchWith(const PatchFile& patch, const std::string& romPath, const std::string& targetPath, bool replace, const std::vector<std::string>& forbidden, bool withPicture, Outcome& outcome);
// What a window says after the job: the new files, or what is wrong.
std::string resultText(const Outcome& outcome, const std::string& targetPath);

// The one patch file in a folder, by its ending (.ips or .bps); empty when there are none or several.
std::string onlyPatchIn(const std::string& folder);

// The patches of a folder: those its list names, in that order, and behind them the BPS files the list does not name.
// False when there is nothing to choose from; `problem` then tells when that is because the list cannot be read.
bool readListFolder(const std::string& folder, std::vector<ListedPatch>& patches, std::string& problem);

// Writes the list of a folder anew. Patches that were in it keep their order, new ones go in front. A folder that holds
// anything but whole BPS files, their pictures and their ASM notes is refused, so that no game gets in with them; the
// list then stays as it was.
// `address` is where newer patches are, as a person types it; without it the list keeps the one it has.
bool writeListFolder(const std::string& folder, std::vector<ListedPatch>& patches, std::string& problem, const std::string* address = nullptr);

// Where patches go when a person points at a folder: into it when it holds nothing but patches, else into one of their
// own in it.
std::string depositFolder(const std::string& folder);

// Puts a new patch into such a folder and writes its list anew. `patch` is a BPS file, `package` what it says about
// itself; without a version it gets the next one. The folder is made when it is not there. A version that is there is
// never replaced. `file` is the name the patch has got. `notes` say what it changes and go next to it; when only they
// cannot be written, the patch is there all the same and `problem` says so.
bool depositPatch(const std::string& folder, const std::vector<uint8_t>& patch, const PatchPackage& package, std::string& file, std::string& problem,
                  const std::string& notes = {});

// Where the list of a folder says that newer patches are; empty when it does not say.
std::string listFolderAddress(const std::string& folder);

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_PATCHFILES_H
