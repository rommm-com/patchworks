// The patcher core for the browser (WebAssembly). Everything works on buffers the page hands in; nothing is read from
// or written to a file system, and nothing leaves the page.

#include <emscripten/emscripten.h>
#include <iterator>
#include <string>
#include <vector>
#include "../../i18n/I18n.h"
#include "../../server/Json.h"
#include "../PatchJob.h"
#include "../PatchList.h"

using namespace smas;
using smas::server::Json;

namespace {

std::string gState;
std::string gResultText;
std::string gOutputName;
std::string gList;
std::string gListed;
patcher::PatchList gPatches;
std::vector<uint8_t> gResult;

const char* markName(patcher::Mark mark) {
    return mark == patcher::Mark::Good ? "good" : mark == patcher::Mark::Warning ? "warning" : "bad";
}

std::vector<uint8_t> bytesOf(const uint8_t* data, size_t size) {
    return data == nullptr ? std::vector<uint8_t>() : std::vector<uint8_t>(data, data + size);
}

} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void pw_language(const char* code) {
    i18n::setCurrent(i18n::fromCode(code != nullptr ? code : "en", i18n::Language::English));
}

// 0 Patch, 1 ROM, 2 Apply, 3 Drop, 4 Done, 5 Save, 6 Patches, 7 No patches, 8 Bad list, 9 Save picture
EMSCRIPTEN_KEEPALIVE const char* pw_label(int which) {
    using patcher::Label;
    static constexpr Label labels[] = {Label::Patch, Label::Rom, Label::Apply, Label::Drop, Label::Done, Label::Save, Label::Patches, Label::NoPatches, Label::BadList, Label::SavePicture};
    return which >= 0 && which < static_cast<int>(std::size(labels)) ? patcher::label(labels[which]) : "";
}

// The files a list names, each with its address beside the list and that of its picture, as JSON; null when the text is no list.
EMSCRIPTEN_KEEPALIVE const char* pw_list(const char* text) {
    if (!patcher::parseList(text != nullptr ? text : "", gPatches)) return "null";
    Json list = Json::array();
    for (const patcher::ListEntry& entry : gPatches.entries) {
        const std::string picture = entry.picture.file.empty() ? std::string() : patcher::listedAddress("", entry.picture);
        list.push(Json::object({{"file", entry.file}, {"address", patcher::listedAddress("", entry)}, {"picture", picture}}));
    }
    gList = list.dump();
    return gList.c_str();
}

// One patch of that list, held against its line there. A file that could not be fetched has no data.
EMSCRIPTEN_KEEPALIVE const char* pw_listed(size_t which, const uint8_t* data, size_t size) {
    if (which >= gPatches.entries.size()) return "null";
    const std::vector<uint8_t> bytes = bytesOf(data, size);
    const patcher::ListedPatch patch = patcher::checkListed(gPatches.entries[which], data != nullptr ? &bytes : nullptr);
    gListed = Json::object({{"mark", markName(patch.mark)}, {"title", patch.title()}, {"line", patch.line()}, {"preview", patcher::base64Encode(patch.info.package.preview)}}).dump();
    return gListed.c_str();
}

// 1 when the first bytes are those of a patch file
EMSCRIPTEN_KEEPALIVE int pw_kind(const uint8_t* head, size_t size) {
    return patcher::looksLikePatch(bytesOf(head, size)) ? 1 : 0;
}

// "png" or "jpg" when the bytes are a whole picture that may go beside a game, else nothing.
EMSCRIPTEN_KEEPALIVE const char* pw_picture(const uint8_t* data, size_t size) {
    static std::string ending;
    ending = size <= patcher::kLargestPictureFile ? patcher::pictureEnding(bytesOf(data, size)) : std::string();
    return ending.c_str();
}

// The verdicts about both files as JSON. A file of size 0 is not there yet.
EMSCRIPTEN_KEEPALIVE const char* pw_state(const uint8_t* patch, size_t patchSize, const char* sidecar, const uint8_t* rom, size_t romSize) {
    const std::vector<uint8_t> patchBytes = bytesOf(patch, patchSize);
    const patcher::PatchInfo info = patcher::inspectPatch(patchBytes, sidecar != nullptr ? sidecar : "");
    patcher::RomInfo romInfo;
    if (romSize > 0) romInfo = patcher::inspectRom(bytesOf(rom, romSize), patchBytes, info);
    Json patchState = Json::object(), romState = Json::object();
    if (patchSize > 0) {
        patchState = Json::object({{"present", true}, {"mark", markName(info.mark)}, {"text", info.text}, {"advice", info.advice}, {"name", info.package.name},
            {"author", info.package.author}, {"version", info.package.version}, {"description", info.package.description}, {"preview", patcher::base64Encode(info.package.preview)}});
    }
    if (romSize > 0) romState = Json::object({{"present", true}, {"mark", markName(romInfo.mark)}, {"text", romInfo.text}, {"advice", romInfo.advice}});
    const bool can = patchSize > 0 && romSize > 0 && info.mark != patcher::Mark::Bad && romInfo.mark != patcher::Mark::Bad;
    gState = Json::object({{"patch", patchState}, {"rom", romState}, {"canApply", can}}).dump();
    return gState.c_str();
}

// 1 when done; the text says what happened, the bytes are the patched image.
EMSCRIPTEN_KEEPALIVE int pw_apply(const uint8_t* patch, size_t patchSize, const char* sidecar, const uint8_t* rom, size_t romSize) {
    patcher::Outcome outcome = patcher::applyJob(bytesOf(rom, romSize), bytesOf(patch, patchSize), sidecar != nullptr ? sidecar : "");
    gResultText = outcome.text;
    gResult = std::move(outcome.rom);
    return outcome.ok ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE const uint8_t* pw_result_data() { return gResult.data(); }
EMSCRIPTEN_KEEPALIVE size_t pw_result_size() { return gResult.size(); }
EMSCRIPTEN_KEEPALIVE const char* pw_result_text() { return gResultText.c_str(); }
EMSCRIPTEN_KEEPALIVE void pw_result_free() { std::vector<uint8_t>().swap(gResult); }

EMSCRIPTEN_KEEPALIVE const char* pw_output_name(const char* patchFileName, const char* romFileName) {
    gOutputName = patcher::outputFileName(patchFileName != nullptr ? patchFileName : "", romFileName != nullptr ? romFileName : "");
    return gOutputName.c_str();
}

} // extern "C"
