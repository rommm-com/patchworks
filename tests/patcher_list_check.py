#!/usr/bin/env python3
"""The list of patches on the command line, and the guard that keeps games out of lists and packages.

Usage: patcher_list_check.py <folder with patchwerk and patchwerk_pack>
Works on made-up images; no ROM is needed.
"""
import json
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUARD = ROOT / "scripts" / "patcher_rom_guard.py"
SOLD = "F84305B1,925637C7,0B742B33,88DAB27F"
LARGEST = str(1024 * 1024)

checks = failed = 0


def check(good, text):
    global checks, failed
    checks += 1
    failed += not good
    print(("ok: " if good else "FAIL: ") + text)


def crc(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def number(value):
    out = bytearray()
    while True:
        part = value & 0x7F
        value >>= 7
        if value == 0:
            out.append(part | 0x80)
            return bytes(out)
        out.append(part)
        value -= 1


def bps(source, target):
    """A plain writer that shares no code with the program: equal stretches are read, all others written out."""
    body = b"BPS1" + number(len(source)) + number(len(target)) + number(0)
    at = 0
    while at < len(target):
        same = at < len(source) and source[at] == target[at]
        end = at
        while end < len(target) and (end < len(source) and source[end] == target[end]) == same:
            end += 1
        body += number((end - at - 1) << 2 | (0 if same else 1)) + (b"" if same else target[at:end])
        at = end
    body += struct.pack("<II", crc(source), crc(target))
    return body + struct.pack("<I", crc(body))


def png(width, height):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", crc(kind + data))
    rows = b"".join(b"\0" + bytes((x * 255 // width, y * 255 // height, 128)) * 1 + b"\x40\x80\xC0" * (width - 1) for y in range(height) for x in [y % width])
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


def snes(seed, size=0x80000):
    """An image with the header of a game: check sum and complement side by side."""
    data = bytearray(random.Random(seed).randbytes(size))
    data[0x7FDC:0x7FE0] = bytes((0x34, 0x12, 0xCB, 0xED))
    return bytes(data)


def nes(seed):
    return b"NES\x1a\x10\x10\x40\x00" + bytes(8) + random.Random(seed).randbytes(0x60000)


def gba(seed, size=0x80000):
    data = bytearray(random.Random(seed).randbytes(size))
    data[0xB2] = 0x96
    data[0xBD] = -(sum(data[0xA0:0xBD]) + 0x19) & 0xFF
    return bytes(data)


def changed(image, seed):
    data = bytearray(image)
    data[0x3000:0x3100] = random.Random(seed).randbytes(0x100)
    return bytes(data)


def run(*command):
    done = subprocess.run([str(part) for part in command], capture_output=True, text=True, timeout=60)
    return done.returncode, (done.stdout + done.stderr).strip()


def guard(path):
    return run(sys.executable, "-I", GUARD, SOLD, "0", LARGEST, path)


def pack(folder, out):
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(folder.rglob("*")):
            archive.write(path, path.relative_to(folder.parent))
    return out


def main():
    tools = Path(sys.argv[1]).resolve()
    patchwerk, packer = tools / "patchwerk", tools / "patchwerk_pack"
    with tempfile.TemporaryDirectory(prefix="patcher_list_check_") as scratch:
        work = Path(scratch)
        folder = work / "patches"
        folder.mkdir()
        games = {"clouds": snes(1), "bubbles": snes(2)}
        targets = {name: changed(image, 10 + at) for at, (name, image) in enumerate(games.items())}
        (work / "picture.png").write_bytes(png(64, 48))
        for name, version in (("clouds", "1.0"), ("bubbles", "0.4")):
            (work / f"{name}.sfc").write_bytes(games[name])
            (work / f"{name}.bps").write_bytes(bps(games[name], targets[name]))
            code, text = run(packer, work / f"{name}.bps", folder / f"{name}-{version}.bps", "--name", name.capitalize(), "--version", version,
                             "--description", "Only for checks.", "--preview", work / "picture.png")
            check(code == 0, f"{name}: name, version, description and picture go into the patch {text}")

        code, text = run(packer, "--list", folder)
        check(code == 0 and "bubbles-0.4.bps" in text and "clouds-1.0.bps" in text, "one command makes the list of both patches: " + text.replace("\n", " | "))
        index = folder / "index.json"
        lines = json.loads(index.read_text())["patches"] if index.exists() else []
        want = [{"file": path.name, "size": path.stat().st_size, "crc32": "%08X" % crc(path.read_bytes()[:-4])} for path in (folder / "bubbles-0.4.bps", folder / "clouds-1.0.bps")]
        check(lines == want, "the list holds name, size and check sum of each")
        for name, version in (("clouds", "1.0"), ("bubbles", "0.4")):
            out = work / f"{name}-out.sfc"
            code, text = run(patchwerk, work / f"{name}.sfc", folder / f"{name}-{version}.bps", out)
            check(code == 0 and out.read_bytes() == targets[name], f"{name}: the patch makes its game, byte for byte")
        code, text = run(patchwerk, work / "bubbles.sfc", folder / "clouds-1.0.bps", work / "wrong.sfc")
        check(code == 1 and text and not (work / "wrong.sfc").exists(), "with another original nothing is written: " + text)

        plain = index.read_bytes()
        code, text = run(packer, "--list", folder, "--address", "example.invalid/test")
        check(code == 0 and json.loads(index.read_text())["address"] == "https://example.invalid/test/patches/", "the list can tell where newer patches are " + text.replace("\n", " | "))
        code, text = run(packer, "--list", folder, "--address", "file:///etc/")
        check(code == 1 and text, "but not somewhere on the computer: " + text)
        check(run(packer, "--list", folder, "--address", "")[0] == 0 and index.read_bytes() == plain, "and the address can be taken out again")

        code, text = guard(folder)
        check(code == 0, "the guard lets the folder pass " + text)
        code, text = guard(pack(folder, work / "good.zip"))
        check(code == 0, "and its archive " + text)
        check(run(packer, "--list", work / "nowhere")[0] == 1, "a folder that is not there is reported")
        said = "ASM notes: Clouds 1.0\n\nIn short      1 hijack, über alles\n".encode()
        (folder / "clouds-1.0 - ASM notes.txt").write_bytes(said)
        code, text = run(packer, "--list", folder)
        check(code == 0 and index.read_bytes() == plain, "the notes of a patch may lie beside it, and the list stays as it was " + text.replace("\n", " | "))
        code, text = guard(folder)
        check(code == 0, "the guard knows them " + text)
        code, text = guard(pack(folder, work / "described.zip"))
        check(code == 0, "in an archive too " + text)

        # Whatever a game is called and wherever it hides, neither the list nor a package takes it.
        before = index.read_bytes() if index.exists() else b""
        nested = work / "nested.zip"
        with zipfile.ZipFile(nested, "w") as archive:
            archive.writestr("game.sfc", snes(3))
        hidden = {
            "game.sfc": snes(3), "game.nes": nes(4), "game.gba": gba(5), "game.txt": snes(3), "notes.txt": nes(4), "picture.png": gba(5),
            "game.bps": snes(3), "nes.bps": nes(4), "gba.bps": gba(5), "headered.bps": bytes(512) + snes(3), "more.zip": nested.read_bytes(),
            "whole.bps": bps(bytes(64), snes(3)), "whole-nes.bps": bps(b"", nes(4)),
            "game - ASM notes.txt": snes(3), "behind - ASM notes.txt": said + snes(3), "readme.txt": said,
        }
        for name, data in hidden.items():
            (folder / name).write_bytes(data)
            code, text = run(packer, "--list", folder)
            check(code == 1 and name in text and (not index.exists() or index.read_bytes() == before), f"{name}: the list refuses it: {text}")
            code, text = guard(folder)
            check(code == 1 and name in text, f"{name}: the guard finds it in the folder: {text.splitlines()[0] if text else ''}")
            code, text = guard(pack(folder, work / "bad.zip"))
            check(code == 1 and name in text, f"{name}: the guard finds it in the archive")
            (folder / name).unlink()
        check(guard(folder)[0] == 0 and run(packer, "--list", folder)[0] == 0, "without them the folder is fine again")

        # The picture of a patch may lie beside it and goes beside the game.
        cover = png(32, 24)
        (folder / "clouds-1.0.png").write_bytes(cover)
        code, text = run(packer, "--list", folder)
        line = next(line for line in json.loads(index.read_text())["patches"] if line["file"] == "clouds-1.0.bps")
        check(code == 0 and line.get("picture") == {"file": "clouds-1.0.png", "size": len(cover), "crc32": "%08X" % crc(cover)}, f"the list names the picture: {line}")
        check(guard(folder)[0] == 0 and guard(pack(folder, work / "pictures.zip"))[0] == 0, "the guard lets the picture pass")
        out = work / "with picture.sfc"
        code, text = run(patchwerk, work / "clouds.sfc", folder / "clouds-1.0.bps", out)
        check(code == 0 and out.with_suffix(".png").read_bytes() == cover and "with picture.png" in text, "the picture goes beside the game: " + text.replace("\n", " | "))
        code, text = run(patchwerk, "--no-picture", work / "clouds.sfc", folder / "clouds-1.0.bps", work / "bare.sfc")
        check(code == 0 and (work / "bare.sfc").exists() and not (work / "bare.png").exists(), "--no-picture leaves it away")
        (work / "kept.png").write_bytes(b"mine")
        code, text = run(patchwerk, "--replace", work / "clouds.sfc", folder / "clouds-1.0.bps", work / "kept.sfc")
        check(code == 0 and (work / "kept.png").read_bytes() == b"mine" and "kept.png" in text, "a picture that is there stays, even with --replace: " + text.replace("\n", " | "))
        for what, data in (("a game behind a picture", cover + snes(3)), ("a text", b"hello")):
            (folder / "bubbles-0.4.jpg").write_bytes(data)
            check(run(packer, "--list", folder)[0] == 1 and guard(folder)[0] == 1, f"{what} is not taken for a picture")
            (folder / "bubbles-0.4.jpg").unlink()
        (folder / "clouds-1.0.png").unlink()
        run(packer, "--list", folder)

        # A folder of the app itself may hold other files, but no patch folder.
        app = work / "package"
        (app / "patches").mkdir(parents=True)
        shutil.copy(folder / "clouds-1.0.bps", app / "patches")
        (app / "index.html").write_text("<p>page</p>")
        check(guard(app)[0] == 0, "a page beside the patch folder is no concern")
        (app / "patches" / "readme.txt").write_text("text")
        code, text = guard(app)
        check(code == 1 and "readme.txt" in text, "among the patches of a list nothing else may lie: " + text)
    print(f"{checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
