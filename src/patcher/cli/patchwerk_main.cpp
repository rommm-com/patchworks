// patchwerk <rom> <patch> <target>: applies a patch to a ROM and writes the result as a new file.
//
// Exit codes: 0 done, 1 refused or failed (the message says what to do), 2 wrong use.

#include <cstdio>
#include "../../i18n/I18n.h"
#include "../PatchFiles.h"
#include "CommandLine.h"

using namespace smas;

namespace {

constexpr int kDone = 0;
constexpr int kFailed = 1;
constexpr int kWrongUse = 2;

int usage() {
    std::fprintf(stderr, "patchwerk [--replace] [--no-picture] [--language xx] <rom> <patch> <target>\n");
    return kWrongUse;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> arguments = patcher::commandLineArguments(argc, argv);
    patcher::useSystemLanguage(patcher::systemLanguageCodes());
    bool replace = false, withPicture = true;
    std::vector<std::string> files;
    for (size_t k = 1; k < arguments.size(); ++k) {
        if (arguments[k] == "--replace") replace = true;
        else if (arguments[k] == "--no-picture") withPicture = false;
        else if (arguments[k] == "--language" && k + 1 < arguments.size()) i18n::setCurrent(i18n::fromCode(arguments[++k], i18n::Language::English));
        else if (arguments[k].rfind("--", 0) == 0) return usage();
        else files.push_back(arguments[k]);
    }
    if (files.size() != 3) return usage();
    patcher::Outcome outcome;
    const bool done = patcher::patchFiles(files[0], files[1], files[2], replace, withPicture, outcome);
    if (!done) {
        std::fprintf(stderr, "%s\n", outcome.text.c_str());
        return kFailed;
    }
    std::printf("%s: %s (CRC-32 %08X)\n", outcome.text.c_str(), files[2].c_str(), outcome.checksum);
    if (!outcome.picture.empty()) std::printf("%s\n", outcome.picture.c_str());
    if (!outcome.pictureProblem.empty()) std::fprintf(stderr, "%s\n", outcome.pictureProblem.c_str());
    if (!outcome.warning.empty()) std::fprintf(stderr, "%s\n", outcome.warning.c_str());
    return kDone;
}
