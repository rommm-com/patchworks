#ifndef SMAS_CORE_PATCH_NOTES_FILE_H
#define SMAS_CORE_PATCH_NOTES_FILE_H

// The text file beside a patch that says what it changes. PatchNotes.h writes the text; here is what tells such a file
// from others. Only this header, so that Patchworks gets nothing of the editor with it.

#include <algorithm>
#include <string>
#include <string_view>

namespace smas {
namespace core {

constexpr std::string_view kPatchNotesStart = "ASM notes: ";
constexpr std::string_view kPatchNotesEnding = " - ASM notes.txt";

// "/patches/World 1.bps" -> "World 1".
inline std::string patchName(const std::string& patchPath) {
    const size_t folder = patchPath.find_last_of("/\\");
    const std::string file = patchPath.substr(folder == std::string::npos ? 0 : folder + 1);
    const size_t dot = file.rfind('.');
    return dot == std::string::npos || dot == 0 ? file : file.substr(0, dot);
}

// "/patches/World 1.bps" -> "/patches/World 1 - ASM notes.txt".
inline std::string patchNotesPath(const std::string& patchPath) {
    const size_t folder = patchPath.find_last_of("/\\");
    return patchPath.substr(0, folder == std::string::npos ? 0 : folder + 1) + patchName(patchPath) + std::string(kPatchNotesEnding);
}

// Whether the content of a file is such a text. It may then be written anew, and it cannot be a game.
inline bool isPatchNotes(std::string_view text) {
    const auto readable = [](char letter) { return static_cast<unsigned char>(letter) >= 0x20 || letter == '\n' || letter == '\r' || letter == '\t'; };
    return text.starts_with(kPatchNotesStart) && std::ranges::all_of(text, readable);
}

} // namespace core
} // namespace smas

#endif // SMAS_CORE_PATCH_NOTES_FILE_H
