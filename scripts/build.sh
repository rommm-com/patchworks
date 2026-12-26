#!/bin/bash
# Builds Patchworks: the macOS app (arm64 and x86_64), the Windows program, the web page and the command line tools.
#
# Usage: scripts/build.sh [icons|cli|mac|win|web|check ...]     (default: icons cli mac check)
#        Results land in build/. Set OUT for another folder.
#        win needs mingw-w64, web needs an activated Emscripten SDK (em++ in the PATH).
#        check takes a game image in ROM for one more test; without it all tests run on made-up data.
P="$(cd "$(dirname "$0")/.." && pwd)"
O="${OUT:-$P/build}"
MINGW="${MINGW:-x86_64-w64-mingw32}"
VERSION="$(cat "$P/VERSION")"
MACOS_MINIMUM="11.0"
CORE_WEB=("$P/src/core/Patch.cpp" "$P/src/patcher/PatchJob.cpp" "$P/src/patcher/PatchPackage.cpp" "$P/src/patcher/PatchList.cpp" "$P/src/server/Json.cpp" "$P/src/i18n/I18n.cpp" "$P/src/i18n/Strings.cpp")
CORE=("${CORE_WEB[@]}" "$P/src/patcher/PatchFiles.cpp")
FLAGS=(-std=c++20 -O2 -DNDEBUG -Wall -Wextra -I"$P/src")
MAC=(-arch arm64 -arch x86_64 "-mmacosx-version-min=$MACOS_MINIMUM")
[ $# -gt 0 ] || set -- icons cli mac check

stop() { echo "STOP: $1"; exit 1; }

icons() {
  mkdir -p "$O/icons"
  clang++ "${FLAGS[@]}" "$P/src/patcher/IconMaker.cpp" "$P/src/image/Picture.cpp" -lz -o "$O/icons/patchwerk_icon" || stop "icon tool"
  "$O/icons/patchwerk_icon" "$O/icons" || stop "icon drawing"
  iconutil -c icns "$O/icons/Patchwerk.iconset" -o "$O/icons/AppIcon.icns" || stop "iconutil"
  echo "icons: $O/icons"
}

cli() {
  mkdir -p "$O/cli"
  clang++ "${FLAGS[@]}" "${MAC[@]}" "$P/src/patcher/cli/patchwerk_main.cpp" "${CORE[@]}" -o "$O/cli/patchwerk" || stop "patchwerk"
  clang++ "${FLAGS[@]}" "${MAC[@]}" "$P/src/patcher/cli/patchwerk_pack.cpp" "${CORE[@]}" -o "$O/cli/patchwerk_pack" || stop "patchwerk_pack"
  echo "cli: $O/cli"
}

mac() {
  [ -f "$O/icons/AppIcon.icns" ] || icons
  APP="$O/mac/Patchworks.app"
  mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
  clang++ "${FLAGS[@]}" "${MAC[@]}" -fobjc-arc "$P"/src/patcher/mac/*.mm "${CORE[@]}" \
    -framework Cocoa -framework UniformTypeIdentifiers -o "$APP/Contents/MacOS/Patchworks" || stop "macOS app"
  cp "$O/icons/AppIcon.icns" "$APP/Contents/Resources/"
  sed -e "s/@VERSION@/$VERSION/g" -e "s/@MINIMUM@/$MACOS_MINIMUM/g" "$P/packaging/patchwerk.Info.plist.in" > "$APP/Contents/Info.plist"
  plutil -lint -s "$APP/Contents/Info.plist" || stop "Info.plist is broken"
  echo "mac: $APP"
}

win() {
  [ -f "$O/icons/patchwerk.ico" ] || icons
  mkdir -p "$O/win"
  WFLAGS=(-s "${FLAGS[@]}" -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -static -static-libgcc -static-libstdc++)
  sed -e "s/@VERSION_COMMAS@/$(echo "$VERSION.0" | tr . ,)/g" -e "s/@VERSION@/$VERSION/g" -e "s#@ICON@#../icons/patchwerk.ico#" "$P/packaging/patchwerk.rc.in" > "$O/win/patchwerk.rc"
  cp "$P/packaging/patchwerk.manifest" "$O/win/"
  (cd "$O/win" && "$MINGW-windres" -O coff patchwerk.rc -o patchwerk_res.o) || stop "resources"
  "$MINGW-g++" "${WFLAGS[@]}" -municode -mwindows "$P"/src/patcher/win/*.cpp "${CORE[@]}" "$O/win/patchwerk_res.o" \
    -lcomctl32 -lcomdlg32 -lole32 -luuid -lwindowscodecs -lwinhttp -lshell32 -lmsimg32 -lgdi32 -luser32 -o "$O/win/Patchworks.exe" || stop "Windows program"
  "$MINGW-g++" "${WFLAGS[@]}" "$P/src/patcher/cli/patchwerk_main.cpp" "${CORE[@]}" -o "$O/win/patchwerk-cli.exe" || stop "Windows command line"
  echo "win: $O/win/Patchworks.exe"
}

web() {
  command -v em++ > /dev/null || stop "em++ is not in the PATH; activate the Emscripten SDK first"
  [ -f "$O/icons/icon-256.png" ] || icons
  mkdir -p "$O/web"
  em++ "${FLAGS[@]}" "$P/src/patcher/web/patchwerk_web.cpp" "${CORE_WEB[@]}" -sMODULARIZE=1 -sEXPORT_NAME=createPatchwerk -sENVIRONMENT=web \
    -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=33554432 -sEXPORTED_RUNTIME_METHODS=UTF8ToString,stringToUTF8,lengthBytesUTF8,HEAPU8 -sEXPORTED_FUNCTIONS=_malloc,_free \
    -o "$O/web/patchwerk.js" || stop "web build"
  cp "$P/src/patcher/web/index.html" "$P/src/patcher/web/app.js" "$P/src/patcher/web/style.css" "$O/web/"
  cp "$O/icons/icon-256.png" "$O/web/icon.png"
  echo "web: $O/web (put it on a web server, opening index.html from disk is not enough)"
}

check() {
  [ -x "$O/cli/patchwerk_pack" ] || cli
  mkdir -p "$O/check"
  clang++ "${FLAGS[@]}" "$P/tests/patcher_check.cpp" "${CORE[@]}" -o "$O/check/patcher_check" || stop "patcher_check build"
  ARGS=()
  [ -z "$ROM" ] || ARGS=(--rom "$ROM")
  "$O/check/patcher_check" ${ARGS[@]+"${ARGS[@]}"} > "$O/check/patcher_check.log"; STATUS=$?
  grep -v "^ok" "$O/check/patcher_check.log"
  [ $STATUS = 0 ] || stop "patcher_check failed"
  python3 -B "$P/tests/patcher_list_check.py" "$O/cli" > "$O/check/patcher_list_check.log"; STATUS=$?
  grep -v "^ok" "$O/check/patcher_list_check.log"
  [ $STATUS = 0 ] || stop "patcher_list_check failed"
}

for STEP in "$@"; do
  case "$STEP" in
    icons|cli|mac|win|web|check) "$STEP" ;;
    *) stop "unknown step $STEP" ;;
  esac
done
