// patchwerk_pack: puts name, author, version, description and a preview picture into a patch.
//
//   patchwerk_pack <patch> <out> [--name N] [--author A] [--version V] [--description D] [--preview picture.png]
//   patchwerk_pack --show <patch>
//   patchwerk_pack --list <folder> [--address A]
//
// --list writes the file that names all BPS patches of a folder. A folder that holds anything else is refused. With an
// address, programs beside that folder also look there for newer patches; "" takes it out again.
// A BPS patch carries the text in its metadata field. An IPS patch has none; the text goes into a file next to the
// copy, named like it with ".info" added. Existing files are never replaced. The patch itself stays as it is.

#include <cstdio>
#include "../../core/Patch.h"
#include "../PatchFiles.h"
#include "CommandLine.h"

using namespace smas;

namespace {

constexpr int kDone = 0;
constexpr int kFailed = 1;
constexpr int kWrongUse = 2;

int usage() {
    std::fprintf(stderr, "patchwerk_pack <patch> <out> [--name N] [--author A] [--version V] [--description D] [--preview picture.png]\n"
                         "patchwerk_pack --show <patch>\n"
                         "patchwerk_pack --list <folder> [--address A]\n");
    return kWrongUse;
}

int show(const std::string& path) {
    patcher::PatchFile file;
    std::string problem;
    if (!patcher::readPatchFile(path, file, problem)) {
        std::fprintf(stderr, "%s\n", problem.c_str());
        return kFailed;
    }
    const patcher::PatchInfo info = patcher::inspectPatch(file.bytes, file.sidecar);
    std::printf("%s\n%s\n", info.text.c_str(), info.advice.c_str());
    std::printf("name: %s\nauthor: %s\nversion: %s\ndescription: %s\npreview: %zu bytes\n", info.package.name.c_str(), info.package.author.c_str(),
                info.package.version.c_str(), info.package.description.c_str(), info.package.preview.size());
    return info.mark == patcher::Mark::Bad ? kFailed : kDone;
}

int list(const std::string& folder, const std::string* address) {
    std::vector<patcher::ListedPatch> patches;
    std::string problem;
    if (!patcher::writeListFolder(folder, patches, problem, address)) {
        std::fprintf(stderr, "%s\n", problem.c_str());
        return kFailed;
    }
    for (const patcher::ListedPatch& patch : patches) std::printf("%s: %s, %s\n", patch.entry.file.c_str(), patch.title().c_str(), patch.line().c_str());
    return kDone;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> arguments = patcher::commandLineArguments(argc, argv);
    patcher::useSystemLanguage(patcher::systemLanguageCodes());
    if (arguments.size() == 3 && arguments[1] == "--show") return show(arguments[2]);
    if (arguments.size() == 3 && arguments[1] == "--list") return list(arguments[2], nullptr);
    if (arguments.size() == 5 && arguments[1] == "--list" && arguments[3] == "--address") return list(arguments[2], &arguments[4]);
    if (arguments.size() < 3) return usage();
    const std::string patchPath = arguments[1];
    const std::string outPath = arguments[2];
    patcher::PatchFile file;
    std::string problem;
    if (!patcher::readPatchFile(patchPath, file, problem)) {
        std::fprintf(stderr, "%s\n", problem.c_str());
        return kFailed;
    }
    patcher::PatchInfo info = patcher::inspectPatch(file.bytes, file.sidecar);
    if (info.mark == patcher::Mark::Bad) {
        std::fprintf(stderr, "%s. %s\n", info.text.c_str(), info.advice.c_str());
        return kFailed;
    }
    patcher::PatchPackage package = info.package;
    for (size_t k = 3; k < arguments.size(); k += 2) {
        if (k + 1 >= arguments.size()) return usage();
        const std::string& value = arguments[k + 1];
        if (arguments[k] == "--name") package.name = value;
        else if (arguments[k] == "--author") package.author = value;
        else if (arguments[k] == "--version") package.version = value;
        else if (arguments[k] == "--description") package.description = value;
        else if (arguments[k] == "--preview") {
            std::vector<uint8_t> png;
            int width = 0;
            int height = 0;
            if (!patcher::readWhole(value, patcher::kLargestPreviewBytes, png, problem) || !patcher::pngSize(png, width, height)) {
                std::fprintf(stderr, "preview: not a PNG of at most %zu bytes and %d pixels a side\n", patcher::kLargestPreviewBytes, patcher::kLargestPreviewSide);
                return kFailed;
            }
            package.preview = png;
        } else return usage();
    }
    const std::string text = patcher::packageText(package);
    std::vector<uint8_t> bytes = file.bytes;
    if (info.format == core::PatchFormat::Bps) {
        bytes = patcher::withMetadata(file.bytes, text);
        if (bytes.empty()) {
            std::fprintf(stderr, "the patch could not be rewritten\n");
            return kFailed;
        }
    }
    if (!patcher::writeNewFile(outPath, bytes, false, {patchPath}, problem)) {
        std::fprintf(stderr, "%s\n", problem.c_str());
        return kFailed;
    }
    if (info.format == core::PatchFormat::Ips && !patcher::writeNewFile(outPath + ".info", std::vector<uint8_t>(text.begin(), text.end()), false, {patchPath}, problem)) {
        std::fprintf(stderr, "%s\n", problem.c_str());
        return kFailed;
    }
    std::printf("%s\n", outPath.c_str());
    return kDone;
}
