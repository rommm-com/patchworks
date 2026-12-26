#!/usr/bin/env python3
"""Fails when a folder, a zip file or a single file holds a game image, or a patch that brings a whole game along.

Usage: patcher_rom_guard.py <crc32 of the games, hex, with commas> <allow large patches: 0|1> <largest patch bytes> <folder|zip|file>
Looks at the ending, at the checksum of the games (with and without copier header), at the header of a game image and
into archives. Where a list of patches lies, only the list, BPS patches, whole pictures and ASM notes may lie.
"""
import io
import json
import os
import sys
import zipfile
import zlib

COPIER_HEADER = 512
HEADER_PLACES = (0x7FDC, 0xFFDC, 0x40FFDC)     # LoROM, HiROM, ExHiROM: checksum complement and checksum side by side
NES_START = b"NES\x1a"
GBA_FIXED, GBA_FIXED_AT, GBA_CHECKED, GBA_COMPLEMENT = 0x96, 0xB2, range(0xA0, 0xBD), 0x19
SMALLEST_GAME = 0x40000
ENDINGS = {".sfc", ".smc", ".fig", ".swc", ".rom", ".bin", ".gd3", ".nes", ".unf", ".unif", ".fds", ".gba", ".agb"}
PATCH_ENDINGS = (".ips", ".bps")
PICTURE_ENDINGS = (".png", ".jpg", ".jpeg")
PNG_START, PNG_FRAME = b"\x89PNG\r\n\x1a\n", 12
LIST_FOLDER, LIST_FILE = "patches", "index.json"
NOTES_ENDING, NOTES_START = " - ASM notes.txt", "ASM notes: "
SYSTEM_FILES = {".DS_Store", "Thumbs.db", "desktop.ini"}
BPS_FOOTER = 12


def has_game_header(data):
    if data.startswith(NES_START):
        return True
    checked = GBA_CHECKED.stop
    if len(data) > checked and data[GBA_FIXED_AT] == GBA_FIXED and data[checked] == -(sum(data[GBA_CHECKED.start:checked]) + GBA_COMPLEMENT) & 0xFF:
        return True
    for header in (0, COPIER_HEADER):
        for place in HEADER_PLACES:
            at = header + place
            if at + 4 <= len(data) and int.from_bytes(data[at:at + 2], "little") ^ int.from_bytes(data[at + 2:at + 4], "little") == 0xFFFF:
                return True
    return False


def bps_brings_game(data):
    """Whether more than half of the result comes out of the patch itself."""
    at = 4

    def number():
        nonlocal at
        value, shift = 0, 1
        while True:
            byte = data[at]
            at += 1
            value += (byte & 0x7F) * shift
            if byte & 0x80:
                return value
            shift <<= 7
            value += shift

    number()
    target = number()
    metadata = number()     # moves `at` itself, so it stands on its own line
    at += metadata
    own = 0
    while at < len(data) - BPS_FOOTER:
        action = number()
        length = (action >> 2) + 1
        if action & 3 == 1:
            own += length
            at += length
        elif action & 3 > 1:
            number()
    return own > target // 2


def ips_brings_game(data):
    """Whether the patch alone, without any original, already makes most of a game image."""
    image, own, at = bytearray(), 0, 5
    while data[at:at + 3] != b"EOF":
        place, length = int.from_bytes(data[at:at + 3], "big"), int.from_bytes(data[at + 3:at + 5], "big")
        at += 5
        part = data[at:at + length] if length else data[at + 2:at + 3] * int.from_bytes(data[at:at + 2], "big")
        at += length or 3
        if at >= len(data):
            break
        image.extend(bytes(max(0, place + len(part) - len(image))))
        image[place:place + len(part)] = part
        own += length
    return len(image) >= SMALLEST_GAME and own > len(image) // 2 and has_game_header(bytes(image))


def brings_game(data):
    try:
        return data.startswith(b"BPS1") and bps_brings_game(data) or data.startswith(b"PATCH") and ips_brings_game(data)
    except IndexError:
        return False


def whole_picture(data):
    """A PNG or JPEG file with nothing behind its end."""
    if data.startswith(b"\xFF\xD8\xFF"):
        return data.endswith(b"\xFF\xD9")
    at = len(PNG_START)
    while data.startswith(PNG_START) and at + PNG_FRAME <= len(data):
        last = data[at + 4:at + 8] == b"IEND"
        at += PNG_FRAME + int.from_bytes(data[at:at + 4], "big")
        if last:
            return at == len(data)
    return False


def is_notes(plain, data):
    """The text beside a patch that says what it changes. A game never reads as text."""
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        return False
    return plain.endswith(NOTES_ENDING) and text.startswith(NOTES_START) and all(letter >= " " or letter in "\t\r\n" for letter in text)


def beside_list(name, data):
    """What must not lie in a folder of patches to choose from."""
    parts = name.replace("\\", "/").split("/")
    if LIST_FOLDER not in parts[:-1]:
        return False
    inside = parts[parts.index(LIST_FOLDER) + 1:]
    plain = inside[-1]
    allowed = plain == LIST_FILE or plain in SYSTEM_FILES or plain.startswith("._") or plain.lower().endswith(".bps")
    picture = plain.lower().endswith(PICTURE_ENDINGS) and whole_picture(data)
    return len(inside) > 1 or not (allowed or picture or is_notes(plain, data))


def names_other_files(data):
    try:
        names = [line["file"] for line in json.loads(data)["patches"]]
    except (ValueError, KeyError, TypeError):
        return True
    return any("/" in name or "\\" in name or not name.lower().endswith(".bps") for name in names)


def problems_of(name, data, games, allow_large, largest):
    found = []
    ending = os.path.splitext(name)[1].lower()
    if ending in ENDINGS:
        found.append("%s: a ROM file ending" % name)
    if zlib.crc32(data) & 0xFFFFFFFF in games or zlib.crc32(data[COPIER_HEADER:]) & 0xFFFFFFFF in games:
        found.append("%s: has the checksum of the game" % name)
    if has_game_header(data):
        found.append("%s: has the header of a game image" % name)
    if brings_game(data):
        found.append("%s: a patch that brings the whole game along" % name)
    if ending in PATCH_ENDINGS and len(data) >= largest and not allow_large:
        found.append("%s: a patch of %d bytes or more" % (name, largest))
    if beside_list(name, data):
        found.append("%s: does not belong among the patches" % name)
    if name.replace("\\", "/").endswith(LIST_FOLDER + "/" + LIST_FILE) and names_other_files(data):
        found.append("%s: names something else than patches" % name)
    if zipfile.is_zipfile(io.BytesIO(data)):
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for item in archive.infolist():
                if not item.is_dir():
                    found += ["%s: %s" % (name, line) for line in problems_of(item.filename, archive.read(item), games, allow_large, largest)]
    return found


def files_of(root):
    """Name and bytes of every file. A folder of patches keeps its own name, so that its rule holds for it alone too."""
    if os.path.isfile(root):
        if zipfile.is_zipfile(root):
            with zipfile.ZipFile(root) as archive:
                yield from ((item.filename, archive.read(item)) for item in archive.infolist() if not item.is_dir())
            return
        with open(root, "rb") as handle:
            yield os.path.basename(root), handle.read()
        return
    root = os.path.abspath(root)
    base = os.path.dirname(root) if os.path.basename(root) == LIST_FOLDER else root
    for folder, _, files in os.walk(root):
        for name in files:
            path = os.path.join(folder, name)
            with open(path, "rb") as handle:
                yield os.path.relpath(path, base), handle.read()


def main():
    games, allow_large, largest, root = {int(crc, 16) for crc in sys.argv[1].split(",")}, sys.argv[2] == "1", int(sys.argv[3]), sys.argv[4]
    if not os.path.exists(root):
        print("ROM guard: %s is not there" % root)
        return 1
    problems = [line for name, data in files_of(root) for line in problems_of(name, data, games, allow_large, largest)]
    for line in problems:
        print("ROM guard:", line)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
