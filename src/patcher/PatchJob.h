#ifndef SMAS_PATCHER_PATCHJOB_H
#define SMAS_PATCHER_PATCHJOB_H

#include <cstdint>
#include <string>
#include <vector>
#include "../core/Patch.h"
#include "PatchPackage.h"

namespace smas {
namespace patcher {

// How a file looks to the person: a tick, a warning that still lets the work go on, or a stop.
enum class Mark { Good, Warning, Bad };

// What can be told about a patch file before it is used.
struct PatchInfo {
    core::PatchFormat format = core::PatchFormat::None;
    Mark mark = Mark::Bad;
    std::string text;      // a few words
    std::string advice;    // one sentence of what to do; empty when nothing is wrong
    PatchPackage package;
    bool hasSourceChecksum = false;
    uint32_t sourceChecksum = 0;
    bool hasResultChecksum = false;
    uint32_t resultChecksum = 0;
};

// What can be told about a ROM file for a given patch.
struct RomInfo {
    Mark mark = Mark::Bad;
    std::string text;
    std::string advice;
    bool hasCopierHeader = false;
    bool alreadyPatched = false;
    uint32_t checksum = 0;   // of the image without the copier header
};

struct Outcome {
    bool ok = false;
    std::string text;              // what happened, or what is wrong and what to do
    std::vector<uint8_t> rom;      // the patched image, without copier header
    uint32_t checksum = 0;
    std::string warning;           // why the result may be faulty although it was made; empty when nothing speaks against it
    std::string picture;           // the picture that was put beside the new game; empty when there is none
    std::string pictureProblem;    // why it was not; empty when nothing was in the way
};

// `sidecar` is the text of the file next to an IPS patch, empty when there is none.
PatchInfo inspectPatch(const std::vector<uint8_t>& patch, const std::string& sidecar);
// `patch` may be empty while none is chosen; the ROM is then only looked at for itself.
RomInfo inspectRom(const std::vector<uint8_t>& file, const std::vector<uint8_t>& patch, const PatchInfo& info);
// Applies the patch to a copy of the ROM and checks the result. Nothing is written anywhere.
Outcome applyJob(const std::vector<uint8_t>& romFile, const std::vector<uint8_t>& patch, const std::string& sidecar);

// The game an image is by its checksum, for the originals the editor works on. Empty for every other image.
std::string originalName(uint32_t checksum);

// The output uses the cartridge's extension, with .sfc for SNES images.
std::string outputExtension(const std::string& romFileName);
std::string outputFileName(const std::string& patchFileName, const std::string& romFileName);

// True for a file that looks like a patch, by its first bytes (the choice a dropped file takes).
bool looksLikePatch(const std::vector<uint8_t>& head);

// Sets the language of all messages from the preferred locale codes of the system, best first.
void useSystemLanguage(const std::vector<std::string>& codes);

// Words of the windows, in the current language.
enum class Label { Patch, Rom, Apply, Drop, Done, Save, Quit, Patches, NoPatches, BadList, WithPicture, SavePicture };
const char* label(Label which);

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_PATCHJOB_H
