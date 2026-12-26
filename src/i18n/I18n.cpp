#include "I18n.h"

#include <array>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace smas {
namespace i18n {
namespace {

constexpr std::array<const char*, kLanguageCount> kCodes = {"de", "en", "es", "fr", "pt"};
constexpr std::array<const char*, kLanguageCount> kNativeNames = {"Deutsch", "English", "Español", "Français", "Português"};
constexpr const char* kIdMark = "##";

Language& currentLanguage() {
    static Language language = Language::German;
    return language;
}

const std::unordered_map<std::string_view, const Entry*>& index() {
    static const auto table = [] {
        std::unordered_map<std::string_view, const Entry*> map;
        for (size_t at = 0; at < entryCount(); ++at) map.emplace(entries()[at].text[0], &entries()[at]);
        return map;
    }();
    return table;
}

// Texts with an id tail are put together once per language and kept, so that
// the returned pointer stays valid.
std::unordered_map<std::string, std::string>& joined(Language language) {
    static std::array<std::unordered_map<std::string, std::string>, kLanguageCount> cache;
    return cache[static_cast<size_t>(language)];
}

const char* lookUp(std::string_view german, Language language) {
    const auto found = index().find(german);
    if (found == index().end()) return nullptr;
    const Entry& entry = *found->second;
    const char* text = entry.text[static_cast<size_t>(language)];
    if (text == nullptr) text = entry.text[static_cast<size_t>(Language::English)];
    return text != nullptr ? text : entry.text[0];
}

} // namespace

Language current() {
    return currentLanguage();
}

void setCurrent(Language language) {
    currentLanguage() = language;
}

const char* code(Language language) {
    return kCodes[static_cast<size_t>(language)];
}

const char* nativeName(Language language) {
    return kNativeNames[static_cast<size_t>(language)];
}

Language fromCode(const std::string& text, Language fallback) {
    std::string prefix;
    for (char letter : text) {
        if (!std::isalpha(static_cast<unsigned char>(letter))) break;
        prefix += static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
    }
    for (int at = 0; at < kLanguageCount; ++at) {
        if (prefix == kCodes[static_cast<size_t>(at)]) return static_cast<Language>(at);
    }
    return fallback;
}

Language preferred(const std::vector<std::string>& codes) {
    constexpr int kUnknown = -1;
    for (const std::string& candidate : codes) {
        const Language language = fromCode(candidate, static_cast<Language>(kUnknown));
        if (static_cast<int>(language) != kUnknown) return language;
    }
    return Language::English;
}

namespace {

// The command key of the Mac is Ctrl elsewhere: shortcuts are written with "Cmd" in the texts.
const char* forThisSystem(const char* text, Language language) {
#ifdef __APPLE__
    (void)language;
    return text;
#else
    constexpr const char* kMark = "Cmd";
    if (text == nullptr || std::strstr(text, kMark) == nullptr) return text;
    static std::mutex lock;
    static std::unordered_map<std::string, std::string> cache;
    const std::lock_guard<std::mutex> guard(lock);
    const std::string key = std::string(1, static_cast<char>('0' + static_cast<int>(language))) + text;
    auto found = cache.find(key);
    if (found != cache.end()) return found->second.c_str();
    std::string replaced = text;
    const char* name = language == Language::German ? "Strg" : "Ctrl";
    for (size_t at = replaced.find(kMark); at != std::string::npos; at = replaced.find(kMark, at)) {
        replaced.replace(at, std::strlen(kMark), name);
        at += std::strlen(name);
    }
    return cache.emplace(key, std::move(replaced)).first->second.c_str();
#endif
}

const char* translate(const char* german, Language language);

} // namespace

const char* tr(const char* german, Language language) {
    return forThisSystem(translate(german, language), language);
}

namespace {

const char* translate(const char* german, Language language) {
    if (german == nullptr || language == Language::German) return german;
    const char* mark = std::strstr(german, kIdMark);
    if (mark == nullptr) {
        const char* text = lookUp(german, language);
        return text != nullptr ? text : german;
    }
    const char* text = lookUp(std::string_view(german, static_cast<size_t>(mark - german)), language);
    if (text == nullptr) return german;
    auto& cache = joined(language);
    const auto stored = cache.find(german);
    if (stored != cache.end()) return stored->second.c_str();
    return cache.emplace(german, std::string(text) + mark).first->second.c_str();
}

} // namespace

const char* tr(const char* german) {
    return tr(german, current());
}

std::string tr(const std::string& german) {
    return tr(german.c_str(), current());
}

} // namespace i18n
} // namespace smas
