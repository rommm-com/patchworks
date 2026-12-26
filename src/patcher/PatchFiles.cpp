#include "PatchFiles.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string_view>
#include "../core/PatchNotesFile.h"
#include "../i18n/I18n.h"

using smas::i18n::tr;
namespace fs = std::filesystem;

namespace smas {
namespace patcher {

namespace {

constexpr uintmax_t kLargestSidecar = 1024 * 1024;
constexpr char kTempEnding[] = ".part";
constexpr std::array<std::string_view, 3> kSystemFiles = {".DS_Store", "Thumbs.db", "desktop.ini"};
constexpr std::string_view kMacCompanion = "._";     // macOS puts such files beside others on foreign volumes
constexpr int kMostTempNames = 100;
// Both spellings, for file systems that tell them apart.
constexpr std::array<std::string_view, 6> kPictureEndings = {".png", ".jpg", ".jpeg", ".PNG", ".JPG", ".JPEG"};

fs::path toPath(const std::string& utf8) {
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string fromPath(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

bool sameFile(const fs::path& a, const fs::path& b) {
    std::error_code error;
    return fs::exists(a, error) && fs::exists(b, error) && fs::equivalent(a, b, error);
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool fromSystem(const std::string& name) {
    return name.starts_with(kMacCompanion) || std::ranges::find(kSystemFiles, name) != kSystemFiles.end();
}

// The text beside a patch that says what it changes.
bool holdsNotes(const fs::path& path) {
    const std::string file = fromPath(path);
    std::vector<uint8_t> bytes;
    std::string ignored;
    if (!file.ends_with(core::kPatchNotesEnding) || !readWhole(file, kLargestPatchFile, bytes, ignored)) return false;
    const std::string text(bytes.begin(), bytes.end());
    return core::isPatchNotes(text) && validUtf8(text) == text;
}

// The list file of a folder. False when it is there and no list.
bool readListFile(const std::string& folder, bool& there, std::string& text, PatchList& list) {
    std::error_code error;
    const fs::path path = toPath(folder) / kListFile;
    there = fs::exists(path, error);
    std::vector<uint8_t> bytes;
    std::string ignored;
    if (there && !readWhole(fromPath(path), kLargestListBytes, bytes, ignored)) return false;
    text.assign(bytes.begin(), bytes.end());
    return !there || parseList(text, list);
}

// The picture beside a patch: the first file by its name with the ending of a picture that is one. Asked for by name, as
// macOS would want the person's leave for a look through the folder.
std::vector<uint8_t> pictureBeside(const std::string& patchPath, std::string* name = nullptr) {
    for (const std::string_view ending : kPictureEndings) {
        fs::path place = toPath(patchPath);
        place.replace_extension(ending);
        std::vector<uint8_t> bytes;
        std::string ignored;
        if (!readWhole(fromPath(place), kLargestPictureFile, bytes, ignored) || pictureEnding(bytes).empty()) continue;
        if (name != nullptr) *name = fromPath(place.filename());
        return bytes;
    }
    return {};
}

// Puts the picture of the patch beside the new game. A file that is there already stays, whatever it holds.
void placePicture(const std::vector<uint8_t>& picture, const std::string& gamePath, Outcome& outcome) {
    const std::string ending = pictureEnding(picture);
    if (ending.empty()) return;
    fs::path target = toPath(gamePath);
    target.replace_extension(ending);
    const std::string path = fromPath(target), name = fromPath(target.filename());
    std::vector<uint8_t> there;
    std::string problem;
    if (readWhole(path, kLargestPictureFile, there, problem) && there == picture) return;
    std::error_code error;
    if (fs::symlink_status(target, error).type() != fs::file_type::not_found) outcome.pictureProblem = std::string(tr("Bild gibt es schon")) + ": " + name;
    else if (writeNewFile(path, picture, false, {}, problem)) outcome.picture = path;
    else outcome.pictureProblem = std::string(tr("Bild nicht gespeichert")) + ": " + name;
}

// Whether a file of a folder is the picture of a patch there.
bool belongsToPatch(const fs::path& file) {
    std::error_code error;
    if (!plainPictureName(fromPath(file.filename()))) return false;
    fs::path patch = file;
    for (const std::string_view ending : {".bps", ".BPS"}) {
        if (fs::is_regular_file(patch.replace_extension(ending), error)) return true;
    }
    return false;
}

// Reads one patch of a folder and holds it against `entry`, or against itself when no list names it.
ListedPatch readListed(const std::string& folder, const std::string& file, const ListEntry* entry) {
    std::vector<uint8_t> bytes;
    std::string ignored;
    const std::string path = fromPath(toPath(folder) / toPath(file));
    const bool there = readWhole(path, kLargestPatchFile, bytes, ignored);
    ListedPatch patch = checkListed(entry != nullptr ? *entry : listEntry(file, bytes), there ? &bytes : nullptr);
    if (patch.mark == Mark::Bad) return patch;
    std::string name;
    patch.picture = pictureBeside(path, &name);
    patch.entry.picture = {name, patch.picture.size(), core::crc32(patch.picture.data(), patch.picture.size())};
    return patch;
}

// Whether a patch may stand in a list: a whole one that does not bring the game along.
bool mayBeListed(const ListedPatch& patch, std::string& problem) {
    core::BpsHeader header;
    if (patch.mark == Mark::Bad) problem = patch.entry.file + ": " + patch.problem;
    else if (core::readBpsHeader(patch.bytes, header) && core::bpsOwnBytes(patch.bytes) > header.targetSize / 2) problem = patch.entry.file + ": " + tr("enthält das ganze Spiel");
    else return true;
    return false;
}

// All patches of a folder. False when it holds anything but them, their pictures and their notes.
bool readPatches(const std::string& folder, std::vector<ListedPatch>& patches, std::string& problem) {
    std::error_code error;
    std::vector<std::string> pictures;
    for (fs::directory_iterator it(toPath(folder), error), end; !error && it != end; it.increment(error)) {
        const std::string name = fromPath(it->path().filename());
        if (name == kListFile || fromSystem(name) || holdsNotes(it->path())) continue;
        const bool file = it->is_regular_file(error);
        std::vector<uint8_t> bytes;
        std::string ignored;
        if (file && belongsToPatch(it->path()) && readWhole(fromPath(it->path()), kLargestPictureFile, bytes, ignored) && !pictureEnding(bytes).empty()) {
            pictures.push_back(name);
            continue;
        }
        if (!file || !plainPatchName(name)) {
            problem = std::string(tr("Gehört nicht in den Ordner:")) + " " + name;
            return false;
        }
        patches.push_back(readListed(folder, name, nullptr));
        if (!mayBeListed(patches.back(), problem)) return false;
    }
    // Where a file is found under any spelling, the list still has to name it as it is written, for servers that are stricter.
    for (ListedPatch& patch : patches) {
        const auto written = std::ranges::find_if(pictures, [&](const std::string& name) { return lower(name) == lower(patch.entry.picture.file); });
        if (written != pictures.end()) patch.entry.picture.file = *written;
    }
    if (error) problem = tr("Ordner nicht lesbar");
    return !error;
}

} // namespace

bool readWhole(const std::string& path, uintmax_t most, std::vector<uint8_t>& bytes, std::string& problem) {
    bytes.clear();
    std::error_code error;
    const fs::path file = toPath(path);
    if (!fs::is_regular_file(file, error)) {
        problem = std::string(tr("Datei nicht lesbar")) + ". " + tr("Bitte eine andere Datei wählen.");
        return false;
    }
    const uintmax_t size = fs::file_size(file, error);
    if (error || size > most) {
        problem = std::string(tr("Datei zu groß")) + ". " + tr("Bitte eine andere Datei wählen.");
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    bytes.resize(static_cast<size_t>(size));
    if (size > 0) in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
    if (!in || static_cast<uintmax_t>(in.gcount()) != size) {
        bytes.clear();
        problem = std::string(tr("Datei nicht lesbar")) + ". " + tr("Bitte eine andere Datei wählen.");
        return false;
    }
    return true;
}

bool readPatchFile(const std::string& path, PatchFile& file, std::string& problem) {
    file = PatchFile();
    if (!readWhole(path, kLargestPatchFile, file.bytes, problem)) return false;
    std::vector<uint8_t> text;
    std::string ignored;
    if (readWhole(path + ".info", kLargestSidecar, text, ignored)) file.sidecar.assign(text.begin(), text.end());
    file.picture = pictureBeside(path);
    return true;
}

bool writeNewFile(const std::string& path, const std::vector<uint8_t>& bytes, bool replace, const std::vector<std::string>& forbidden, std::string& problem) {
    const fs::path target = toPath(path);
    std::error_code error;
    for (const std::string& other : forbidden) {
        if (sameFile(target, toPath(other))) {
            problem = std::string(tr("Ziel ist eine der gelesenen Dateien")) + ". " + tr("Bitte einen neuen Namen wählen.");
            return false;
        }
    }
    if (fs::exists(target, error) && !replace) {
        problem = std::string(tr("Zieldatei gibt es schon")) + ". " + tr("Bitte einen neuen Namen wählen.");
        return false;
    }
    // A name nobody has used, so that no file of the person is ever the temporary one.
    fs::path part = toPath(path + kTempEnding);
    for (int number = 1; fs::exists(part, error) && number < kMostTempNames; ++number) part = toPath(path + kTempEnding + std::to_string(number));
    if (fs::exists(part, error)) {
        problem = std::string(tr("Speichern fehlgeschlagen")) + ". " + tr("Bitte einen anderen Ort wählen.");
        return false;
    }
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            problem = std::string(tr("Speichern fehlgeschlagen")) + ". " + tr("Bitte einen anderen Ort wählen.");
            fs::remove(part, error);
            return false;
        }
    }
    if (fs::file_size(part, error) != bytes.size() || error) {
        fs::remove(part, error);
        problem = std::string(tr("Speichern fehlgeschlagen")) + ". " + tr("Bitte einen anderen Ort wählen.");
        return false;
    }
    fs::rename(part, target, error);
    if (error) {
        fs::remove(part, error);
        problem = std::string(tr("Speichern fehlgeschlagen")) + ". " + tr("Bitte einen anderen Ort wählen.");
        return false;
    }
    return true;
}

bool patchFiles(const std::string& romPath, const std::string& patchPath, const std::string& targetPath, bool replace, bool withPicture, Outcome& outcome) {
    outcome = Outcome();
    PatchFile patch;
    return readPatchFile(patchPath, patch, outcome.text) && patchWith(patch, romPath, targetPath, replace, {patchPath}, withPicture, outcome);
}

bool patchWith(const PatchFile& patch, const std::string& romPath, const std::string& targetPath, bool replace, const std::vector<std::string>& forbidden, bool withPicture, Outcome& outcome) {
    outcome = Outcome();
    std::vector<uint8_t> rom;
    if (!readWhole(romPath, kLargestRomFile, rom, outcome.text)) return false;
    outcome = applyJob(rom, patch.bytes, patch.sidecar);
    if (!outcome.ok) return false;
    std::string problem;
    std::vector<std::string> never = forbidden;
    never.push_back(romPath);
    if (!writeNewFile(targetPath, outcome.rom, replace, never, problem)) {
        outcome.ok = false;
        outcome.text = problem;
        return false;
    }
    if (withPicture) placePicture(patch.picture, targetPath, outcome);
    return true;
}

std::string resultText(const Outcome& outcome, const std::string& targetPath) {
    if (!outcome.ok) return outcome.text;
    const auto name = [](const std::string& path) { return fromPath(toPath(path).filename()); };
    std::string text = std::string(label(Label::Done)) + ": " + name(targetPath);
    if (!outcome.picture.empty()) text += "\n" + name(outcome.picture);
    if (!outcome.pictureProblem.empty()) text += "\n" + outcome.pictureProblem;
    return text;
}

std::string onlyPatchIn(const std::string& folder) {
    std::error_code error;
    std::string found;
    int count = 0;
    for (fs::directory_iterator it(toPath(folder), error), end; !error && it != end; it.increment(error)) {
        if (!it->is_regular_file(error)) continue;
        const std::string ending = lower(fromPath(it->path().extension()));
        if (ending != ".ips" && ending != ".bps") continue;
        found = fromPath(it->path());
        ++count;
    }
    return count == 1 ? found : std::string();
}

bool readListFolder(const std::string& folder, std::vector<ListedPatch>& patches, std::string& problem) {
    patches.clear();
    problem.clear();
    bool listed = false;
    std::string text;
    PatchList list;
    if (!readListFile(folder, listed, text, list)) {
        problem = tr("Liste nicht lesbar");
        return false;
    }
    const std::vector<ListEntry>& entries = list.entries;
    for (const ListEntry& entry : entries) patches.push_back(readListed(folder, entry.file, &entry));
    std::vector<ListedPatch> loose;
    std::error_code error;
    for (fs::directory_iterator it(toPath(folder), error), end; !error && it != end; it.increment(error)) {
        const std::string name = fromPath(it->path().filename());
        if (!plainPatchName(name) || std::ranges::find(entries, name, &ListEntry::file) != entries.end()) continue;
        loose.push_back(readListed(folder, name, nullptr));
    }
    std::ranges::sort(loose, listedBefore);
    std::ranges::move(loose, std::back_inserter(patches));
    return listed || !patches.empty();
}

std::string depositFolder(const std::string& folder) {
    std::error_code error;
    for (fs::directory_iterator it(toPath(folder), error), end; !error && it != end; it.increment(error)) {
        const std::string name = fromPath(it->path().filename());
        if (name == kListFile || fromSystem(name) || (it->is_regular_file(error) && (plainPatchName(name) || belongsToPatch(it->path()))) || holdsNotes(it->path())) continue;
        return fromPath(toPath(folder) / kListFolder);
    }
    return folder;
}

bool depositPatch(const std::string& folder, const std::vector<uint8_t>& patch, const PatchPackage& package, std::string& file, std::string& problem,
                  const std::string& notes) {
    file.clear();
    problem.clear();
    PatchPackage named = package;
    named.name = composed(named.name);
    named.description = composed(named.description);
    if (named.name.find_first_not_of(" \t\r\n") == std::string::npos) {
        problem = tr("Name fehlt");
        return false;
    }
    std::error_code error;
    const fs::path place = toPath(folder);
    std::vector<ListedPatch> patches;
    if (fs::exists(place, error) && !readPatches(folder, patches, problem)) return false;
    if (named.version.find_first_not_of(" \t\r\n") == std::string::npos) named.version = nextVersion(patches, named.name);
    const std::string wanted = patchFileName(named.name, named.version);
    const fs::path target = place / toPath(wanted);
    if (fs::exists(target, error) || std::ranges::any_of(patches, [&](const ListedPatch& other) { return sameVersion(other.info.package, named); })) {
        problem = std::string(tr("Version gibt es schon")) + ". " + tr("Frei ist") + " " + nextVersion(patches, named.name);
        return false;
    }
    std::vector<uint8_t> bytes = withMetadata(patch, packageText(named));
    if (bytes.empty()) bytes = patch;       // then it is none, and the check says what is wrong with it
    if (!mayBeListed(checkListed(listEntry(wanted, bytes), &bytes), problem)) return false;
    fs::create_directory(place, error);
    if (!writeNewFile(fromPath(target), bytes, false, {}, problem)) return false;
    if (!writeListFolder(folder, patches, problem)) {
        fs::remove(target, error);
        return false;
    }
    file = wanted;
    const std::vector<uint8_t> text(notes.begin(), notes.end());
    if (!notes.empty() && !writeNewFile(core::patchNotesPath(fromPath(target)), text, true, {}, problem)) problem = tr("Die ASM-Beschreibung lässt sich nicht schreiben.");
    return true;
}

std::string listFolderAddress(const std::string& folder) {
    bool there = false;
    std::string text;
    PatchList list;
    readListFile(folder, there, text, list);
    return list.address;
}

bool writeListFolder(const std::string& folder, std::vector<ListedPatch>& patches, std::string& problem, const std::string* address) {
    patches.clear();
    problem.clear();
    bool listed = false;
    std::string before;
    PatchList old;                      // stays empty when the old list cannot be read: then all patches are new
    readListFile(folder, listed, before, old);
    if (!readPatches(folder, patches, problem)) return false;
    if (patches.empty() && !listed) {
        problem = tr("Keine BPS-Dateien im Ordner");
        return false;
    }
    const auto place = [&](const ListedPatch& patch) {
        const auto at = std::ranges::find(old.entries, patch.entry.file, &ListEntry::file);
        return at == old.entries.end() ? std::ptrdiff_t{-1} : at - old.entries.begin();
    };
    std::ranges::sort(patches, listedBefore);
    std::ranges::stable_sort(patches, {}, place);
    PatchList list;
    list.address = address != nullptr ? listAddress(*address) : old.address;
    if (address != nullptr && list.address.empty() && !address->empty()) {
        problem = tr("Keine gültige Adresse");
        return false;
    }
    for (const ListedPatch& patch : patches) list.entries.push_back(patch.entry);
    const std::string text = listText(list);
    if (listed && text == before) return true;
    return writeNewFile(fromPath(toPath(folder) / kListFile), std::vector<uint8_t>(text.begin(), text.end()), true, {}, problem);
}

} // namespace patcher
} // namespace smas
