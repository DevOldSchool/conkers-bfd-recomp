#!/usr/bin/env bash
# Run inside the disposable Linux builder. Keep the host staging tree unchanged.
set -euo pipefail
game=ConkersBadFurDayRecompiled
icon=conkers-bad-fur-day-recompiled
mkdir AppDir
cp -R /stage/. AppDir/
cp /scripts/appimage-runtime-LICENSE.txt AppDir/licenses/
cat > AppDir/AppRun <<'RUN'
#!/bin/sh
# Preserve the caller's working directory for relative ROM arguments.
exec "$(dirname "$0")/ConkersBadFurDayRecompiled" "$@"
RUN
chmod +x AppDir/AppRun
cat > "AppDir/$icon.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=Conker's Bad Fur Day Recompiled
Exec=$game
Icon=$icon
Terminal=false
Categories=Game;
StartupWMClass=$game
DESKTOP

# Docker Desktop's x86-64 emulator can reject the AI marker in ELF padding
# before the runtime executes. Only in that case use a temporary execution
# copy with ordinary ELF padding. Never change the runtime or published image.
execution_copy() {
    local status=0
    "$1" --appimage-version >/dev/null 2>&1 || status=$?
    case "$status" in
        0) printf '%s\n' "$1" ;;
        126)
            echo "Emulator rejected the AppImage header, using a temporary ELF copy" >&2
            cp "$1" "$1.elf"
            dd if=/dev/zero of="$1.elf" bs=1 seek=8 count=3 conv=notrunc status=none
            printf '%s.elf\n' "$1"
            ;;
        *) return "$status" ;;
    esac
}
cp "/tools/appimagetool-$ARCH.AppImage" tool
chmod +x tool
tool=$(execution_copy "$PWD/tool")
"$tool" --appimage-extract-and-run --no-appstream --comp zstd \
    --runtime-file "/tools/runtime-$ARCH" AppDir game.AppImage

# Exercise the actual output without FUSE or a display. A missing ROM must reach
# the game's validation code with the original path, before graphics startup.
test "$(od -An -tx1 -j8 -N3 game.AppImage | tr -d ' ')" = 414902
image=$(execution_copy "$PWD/game.AppImage")
"$image" --appimage-extract >/dev/null
mv squashfs-root "Installed Game"
export APPDIR="$PWD/Installed Game"
cmp /stage/recomplauncher.json "$APPDIR/recomplauncher.json"
grep -q '"Conkers-Bad-Fur-Day-Recompiled.AppImage"' "$APPDIR/recomplauncher.json"
test -x "$APPDIR/AppRun"
test -x "$APPDIR/$game"
test -f "$APPDIR/libs/libSDL2-2.0.so.0"
test -f "$APPDIR/$icon.png"
test -d "$APPDIR/uncensored"
mkdir caller
cd caller
export SDL_VIDEODRIVER=dummy XDG_DATA_HOME="$PWD/standalone"
missing_rom() {
    local status=0
    timeout 20 "$@" 'missing game.z64' || status=$?
    test "$status" = 1
}
missing_rom "$image" --appimage-extract-and-run
log=conker-recomp-data/last-run.log
grep -F "$PWD/missing game.z64" "$XDG_DATA_HOME/$game/$log"
unset APPIMAGE
export RECOMPLAUNCHER=1 RECOMPLAUNCHER_DATA="$APPDIR/recompdata" OWD="$PWD" ARGV0="$APPDIR/AppRun"
missing_rom "$APPDIR/AppRun"
grep -Fq "ROM: failed to open" "$RECOMPLAUNCHER_DATA/$log"
if grep -Fq 'missing game.z64' "$RECOMPLAUNCHER_DATA/$log"; then
    echo "Launcher log contains a ROM path" >&2
    exit 1
fi
test ! -e "$APPDIR/conker-recomp-data"
test ! -e conker-recomp-data
cp ../game.AppImage "/out/$1"
chmod +x "/out/$1"
