#include "PatchJob.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include "../i18n/I18n.h"

using smas::i18n::tr;

namespace smas {
namespace patcher {

namespace {

constexpr size_t kLeastRomBytes = 1024;

void stop(PatchInfo& info, const char* text, const char* advice) {
    info.mark = Mark::Bad;
    info.text = tr(text);
    info.advice = tr(advice);
}

void stop(RomInfo& rom, const char* text, const char* advice) {
    rom.mark = Mark::Bad;
    rom.text = tr(text);
    rom.advice = tr(advice);
}

std::string sentence(const std::string& text, const std::string& advice) {
    return advice.empty() ? text : text + ". " + advice;
}

bool patchChangesNothing(const std::vector<uint8_t>& image, const std::vector<uint8_t>& patch) {
    std::vector<uint8_t> copy = image;
    std::string problem;
    return core::applyPatch(copy, patch, problem) && copy == image;
}

// The image the patch is applied to: the one it asks for by its checksum, or else whatever the file holds.
std::vector<uint8_t> imageFor(const std::vector<uint8_t>& file, const PatchInfo& info) {
    if (info.mark == Mark::Bad || !info.hasSourceChecksum) return core::cartridgeImage(file);
    std::vector<uint8_t> image = core::cartridgeImage(file, info.sourceChecksum);
    if (core::crc32(image) == info.sourceChecksum) return image;
    return info.hasResultChecksum ? core::cartridgeImage(file, info.resultChecksum) : image;
}

} // namespace

std::string originalName(uint32_t checksum) {
    switch (checksum) {
        case core::kOriginalChecksum: return "All-Stars + World (USA)";
        case core::kStandaloneOriginalChecksum: return "All-Stars (USA)";
        case core::kNesOriginalChecksum: return "SMB3 NES (USA, Rev 1)";
        case core::kGbaOriginalChecksum: return "Advance 4 (USA, Rev 1)";
        default: return {};
    }
}

PatchInfo inspectPatch(const std::vector<uint8_t>& patch, const std::string& sidecar) {
    PatchInfo info;
    info.format = core::patchFormat(patch);
    switch (info.format) {
        case core::PatchFormat::None:
            stop(info, "kein Patch", "Bitte eine IPS- oder BPS-Datei wählen.");
            return info;
        case core::PatchFormat::Ups:
            stop(info, "UPS-Patch", "UPS wird nicht unterstützt. Bitte den Patch als IPS oder BPS besorgen.");
            return info;
        case core::PatchFormat::Xdelta:
            stop(info, "xdelta-Patch", "xdelta wird nicht unterstützt. Bitte den Patch als IPS oder BPS besorgen.");
            return info;
        case core::PatchFormat::Ips:
            if (!core::ipsWellFormed(patch)) {
                stop(info, "Patch beschädigt", "Bitte den Patch neu herunterladen.");
                return info;
            }
            info.package = parsePackage(sidecar);
            info.text = tr("IPS-Patch");
            break;
        case core::PatchFormat::Bps: {
            core::BpsHeader header;
            if (!core::readBpsHeader(patch, header) || !header.patchChecksumOk) {
                stop(info, "Patch beschädigt", "Bitte den Patch neu herunterladen.");
                return info;
            }
            if (header.sourceSize > core::kLargestImage || header.targetSize > core::kLargestImage) {
                stop(info, "Patch zu groß", "Dieser Patch ist für ein größeres Spiel.");
                return info;
            }
            info.package = parsePackage(header.metadata);
            info.package.hasSourceChecksum = true;
            info.package.sourceChecksum = header.sourceChecksum;
            info.package.hasResultChecksum = true;
            info.package.resultChecksum = header.targetChecksum;
            info.text = tr("BPS-Patch");
            break;
        }
    }
    info.mark = Mark::Good;
    info.hasSourceChecksum = info.package.hasSourceChecksum;
    info.sourceChecksum = info.package.sourceChecksum;
    info.hasResultChecksum = info.package.hasResultChecksum;
    info.resultChecksum = info.package.resultChecksum;
    return info;
}

RomInfo inspectRom(const std::vector<uint8_t>& file, const std::vector<uint8_t>& patch, const PatchInfo& info) {
    RomInfo rom;
    if (file.empty()) {
        stop(rom, "ROM leer", "Bitte die ROM-Datei des Spiels wählen.");
        return rom;
    }
    if (file.size() < kLeastRomBytes || file.size() > core::kLargestImage + core::kCopierHeader) {
        stop(rom, "keine ROM", "Das ist keine ROM-Datei eines Spiels. Bitte die ROM-Datei wählen.");
        return rom;
    }
    const std::vector<uint8_t> image = imageFor(file, info);
    rom.hasCopierHeader = image.size() != file.size();
    rom.checksum = core::crc32(image);
    const bool original = !originalName(rom.checksum).empty();
    const bool usable = info.mark != Mark::Bad && !patch.empty();
    const bool knowsSource = usable && info.hasSourceChecksum;
    const std::string good = rom.hasCopierHeader ? tr("ROM passt, Kopf entfällt") : tr("ROM passt");

    if (usable && info.hasResultChecksum && rom.checksum == info.resultChecksum && !(knowsSource && info.sourceChecksum == info.resultChecksum)) {
        rom.alreadyPatched = true;
        stop(rom, "schon gepatcht", "Bitte die unveränderte ROM wählen.");
        return rom;
    }
    if (knowsSource) {
        if (rom.checksum == info.sourceChecksum) {
            rom.mark = Mark::Good;
            rom.text = good;
        } else {
            stop(rom, "andere Fassung", "Der Patch ist für eine andere Fassung der ROM. Bitte die passende Fassung wählen.");
            if (const std::string name = originalName(info.sourceChecksum); !name.empty()) rom.advice = std::string(tr("Bitte diese Fassung wählen:")) + " " + name;
        }
        return rom;
    }
    if (original) {
        const bool unproven = usable && !core::ipsProvesGame(image, patch);
        rom.mark = unproven ? Mark::Warning : Mark::Good;
        rom.text = unproven ? tr("Nicht prüfbar") : good;
        if (unproven) rom.advice = tr("Der Patch enthält keine Prüfsumme. Das Ergebnis kann fehlerhaft sein.");
        return rom;
    }
    if (usable && patchChangesNothing(image, patch)) {
        rom.alreadyPatched = true;
        stop(rom, "schon gepatcht", "Bitte die unveränderte ROM wählen.");
        return rom;
    }
    rom.mark = Mark::Warning;
    rom.text = tr("ROM unbekannt");
    rom.advice = tr("Das ist nicht die unveränderte Original-ROM. Das Ergebnis kann fehlerhaft sein.");
    return rom;
}

Outcome applyJob(const std::vector<uint8_t>& romFile, const std::vector<uint8_t>& patch, const std::string& sidecar) {
    Outcome out;
    const PatchInfo info = inspectPatch(patch, sidecar);
    if (info.mark == Mark::Bad) {
        out.text = sentence(info.text, info.advice);
        return out;
    }
    const RomInfo rom = inspectRom(romFile, patch, info);
    if (rom.mark == Mark::Bad) {
        out.text = sentence(rom.text, rom.advice);
        return out;
    }
    std::vector<uint8_t> image = imageFor(romFile, info);
    std::string problem;
    if (!core::applyPatch(image, patch, problem)) {
        out.text = std::string(tr("Patchen nicht möglich")) + ": " + problem + ". " + tr("Bitte Patch und ROM prüfen.");
        return out;
    }
    out.checksum = core::crc32(image);
    if (info.hasResultChecksum && out.checksum != info.resultChecksum) {
        out.text = std::string(tr("Ergebnis stimmt nicht mit dem Patch überein")) + ". " + tr("Bitte Patch und ROM prüfen.");
        return out;
    }
    out.ok = true;
    out.text = tr("Fertig");
    if (rom.mark == Mark::Warning) out.warning = rom.advice;
    out.rom = std::move(image);
    return out;
}

std::string outputExtension(const std::string& romFileName) {
    const size_t dot = romFileName.find_last_of('.');
    if (dot == std::string::npos) return "sfc";
    std::string extension = romFileName.substr(dot + 1);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
    if (extension == "nes" || extension == "gba") return extension;
    return "sfc";
}

std::string outputFileName(const std::string& patchFileName, const std::string& romFileName) {
    size_t from = patchFileName.find_last_of("/\\");
    from = from == std::string::npos ? 0 : from + 1;
    size_t dot = patchFileName.find_last_of('.');
    if (dot == std::string::npos || dot <= from) dot = patchFileName.size();
    const std::string base = patchFileName.substr(from, dot - from);
    const std::string suffix = "." + outputExtension(romFileName);
    if (base.ends_with(suffix)) return base;
    return (base.empty() ? std::string("patched") : base) + suffix;
}

bool looksLikePatch(const std::vector<uint8_t>& head) {
    return core::patchFormat(head) != core::PatchFormat::None;
}

void useSystemLanguage(const std::vector<std::string>& codes) {
    i18n::setCurrent(i18n::preferred(codes));
}

const char* label(Label which) {
    switch (which) {
        case Label::Patch: return tr("Patch");
        case Label::Rom: return tr("ROM");
        case Label::Apply: return tr("Patchen");
        case Label::Drop: return tr("Wählen oder hierher ziehen");
        case Label::Done: return tr("Fertig");
        case Label::Save: return tr("Speichern unter");
        case Label::Quit: return tr("Patchworks beenden");
        case Label::Patches: return tr("Patches");
        case Label::NoPatches: return tr("Noch keine Patches");
        case Label::BadList: return tr("Liste nicht lesbar");
        case Label::WithPicture: return tr("Bild mitspeichern");
        case Label::SavePicture: return tr("Bild speichern");
    }
    return "";
}

} // namespace patcher
} // namespace smas
