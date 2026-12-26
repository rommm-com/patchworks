#ifndef SMAS_PATCHER_CLI_COMMANDLINE_H
#define SMAS_PATCHER_CLI_COMMANDLINE_H

#include <cstdlib>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace smas {
namespace patcher {

// The arguments of the program as UTF-8, on every system.
inline std::vector<std::string> commandLineArguments(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int k = 0; k < count; ++k) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide[k], -1, nullptr, 0, nullptr, nullptr);
        std::string text(size > 0 ? static_cast<size_t>(size) - 1 : 0, '\0');
        if (size > 1) WideCharToMultiByte(CP_UTF8, 0, wide[k], -1, &text[0], size, nullptr, nullptr);
        out.push_back(text);
    }
    LocalFree(wide);
#else
    for (int k = 0; k < argc; ++k) out.push_back(argv[k]);
#endif
    return out;
}

// Language codes of the system, best first.
inline std::vector<std::string> systemLanguageCodes() {
    std::vector<std::string> codes;
#ifdef _WIN32
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) > 0) {
        for (const wchar_t* at = name; *at != 0; ++at) {
            if (*at > 127) break;
            if (codes.empty()) codes.emplace_back();
            codes.back() += static_cast<char>(*at);
        }
    }
#else
    for (const char* variable : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(variable);
        if (value != nullptr && *value != '\0') {
            codes.push_back(value);
            break;
        }
    }
#endif
    return codes;
}

} // namespace patcher
} // namespace smas

#endif // SMAS_PATCHER_CLI_COMMANDLINE_H
