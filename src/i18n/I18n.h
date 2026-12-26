#ifndef SMAS_I18N_I18N_H
#define SMAS_I18N_I18N_H

#include <cstddef>
#include <string>
#include <vector>

namespace smas {
namespace i18n {

enum class Language { German, English, Spanish, French, Portuguese };
constexpr int kLanguageCount = 5;

// One text of the program in every language, German first. A missing
// translation is null.
struct Entry {
    const char* text[kLanguageCount];
};
const Entry* entries();
size_t entryCount();

Language current();
void setCurrent(Language language);

// "de", "en", ...
const char* code(Language language);
// The language's name in that language: "Deutsch", "English", ...
const char* nativeName(Language language);
// Language for a code such as "en" or "pt-BR"; the fallback when none fits.
Language fromCode(const std::string& code, Language fallback);
// First supported language among preferred locale codes; English when none fits.
Language preferred(const std::vector<std::string>& codes);

// The German source text in the current language. A "##id" tail stays as it
// is, so that ImGui ids keep working. Without a translation the English one is
// used, and without that the input itself.
const char* tr(const char* german);
std::string tr(const std::string& german);
// The same for a given language.
const char* tr(const char* german, Language language);

} // namespace i18n
} // namespace smas

#endif // SMAS_I18N_I18N_H
