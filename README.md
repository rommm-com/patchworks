# Patchworks by rommm.com

Patchworks puts a patch into your own copy of a game. You pick the patch, you pick your ROM, and you get a new file to play. Your ROM and the patch stay as they are.

There are versions for macOS, Windows, the web browser and the command line. They speak English, German, Spanish, French and Portuguese.

**No games here.** Patchworks comes without ROMs and doesn't help you find any. You need your own copy.

## Download

The programs for macOS and Windows are on the [releases page](https://github.com/rommm-com/patchworks/releases/latest). Both are signed.

- **macOS:** version 11 or newer, on Apple and Intel Macs.
- **Windows:** Windows 10 or 11, 64 bit. Unpack the archive and start `Patchworks.exe`, there is nothing to install.

## What it does

- Applies BPS and IPS patches.
- Checks that your ROM is the one the patch was made for, and says what is wrong if it isn't.
- Copes with ROM files that still carry the 512 byte header of an old copier.
- Warns you when an IPS patch can’t be checked. IPS files carry no checksum of the game, BPS files do.
- Shows the name, version, author, description and picture of a patch if the patch brings them along.
- Saves a PNG or JPG that lies next to the patch and has its name beside the new game, under the name of the game. You can switch that off.
- Shows a list if a folder called `patches` lies next to the program.
- Keeps everything on your computer. The browser version doesn't upload your ROM either.

The patch files are ordinary [BPS](https://github.com/Alcaro/Flips/blob/master/bps_spec.md) files, so other BPS patchers can apply them too.

## Build it

On a Mac with the Xcode command line tools:

```bash
scripts/build.sh              # icons, command line, macOS app, tests
scripts/build.sh win          # Windows program, needs mingw-w64
scripts/build.sh web          # web page, needs an activated Emscripten SDK
```

Everything lands in `build/`. The tests run on made-up data, so you don't need a game for them.

## Command line

```bash
patchwerk <rom> <patch> <target>
```

A picture next to the patch is saved beside the target. `--no-picture` leaves it out. A picture that is there already is never replaced.

`patchwerk_pack` adds a name, an author, a version, a description and a picture to an existing patch, and writes the list for a folder of patches:

```bash
patchwerk_pack my.bps new.bps --name "My patch" --author "Me" --version 1.0 --description "What it changes" --preview picture.png
patchwerk_pack --show new.bps
patchwerk_pack --list patches
```

The tools and source files still carry the working title `patchwerk`.

## How the details get into a patch

BPS has a field for metadata that patchers skip. Patchworks writes plain UTF-8 text there: the line `patchwerk 1`, then one `key: value` per line. The keys are `name`, `author`, `version`, `description`, `preview` (a PNG in Base64, at most 256 KiB), `source-crc` and `result-crc`. Unknown keys are ignored.

IPS has no such field. The same lines go into a file called `<patch>.ips.info` next to the patch.

## Licence

[MIT](LICENSE). See [NOTICE](NOTICE.md) for the one symbol that comes from elsewhere.

Patchworks is an independent project. It has no connection to the makers of the games or consoles, and their names belong to them.

Questions: hello@rommm.com, or open an issue.
