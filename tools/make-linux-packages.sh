#!/bin/sh
# The Linux packages: build/nexplay-linux-x86_64.tar.gz, -arm64 and -armhf, each a nexplay/ folder with the player, an
# SDL2 for machines that have none (nexplay uses the system's own first), the licences and a short read-me.
# Run on Linux or in WSL (a tarball keeps nexplay executable, a zip made on Windows wouldn't), after:
#   sh build.sh                                                      build/x86_64, arm64, arm: nexplay
#   python tools/build-sdl2.py <SDL2 source> <headers> zig build/sdl2   build/sdl2/*/libSDL2-2.0.so.0
# SDL2_LICENSE=path/to/SDL2/LICENSE.txt (zlib's licence, which goes in beside the library).
set -e
cd "$(dirname "$0")/.."
: "${SDL2_LICENSE:?SDL2_LICENSE=the SDL2 source's LICENSE.txt}"
tmp=$(mktemp -d)
for p in x86_64:x86_64 arm64:arm64 armhf:arm; do
  name=${p%%:*}; dir=${p#*:}
  d="$tmp/$name/nexplay"; mkdir -p "$d"
  cp "build/$dir/nexplay" "build/sdl2/$dir/libSDL2-2.0.so.0" "$d/"
  cp LICENSE "$d/LICENSE"; cp "$SDL2_LICENSE" "$d/SDL2-LICENSE.txt"
  cat > "$d/README.txt" <<EOF
nexplay: ZX Spectrum Next games (.nex) on Linux ($name).  https://github.com/doohan-a/nexplay

  ./nexplay --window game.nex     a game in a window (without --window: the full screen)
  ./nexplay folder                a menu of the .nex files in a folder and the folders in it

Esc, Home or F5 leaves a game. The menu's SHUT DOWN really switches the machine off.
It uses the system's SDL2 if there is one, otherwise libSDL2-2.0.so.0 here (SDL 2.32.10, zlib licence: SDL2-LICENSE.txt).
For the CRT look it needs OpenGL ES 2 (Debian: libgles2); without it the picture is drawn plainly.
Keys, options and the rest: docs/PLAYING.md on GitHub. nexplay is GPL v3 (LICENSE).
EOF
  chmod 755 "$d/nexplay"; chmod 644 "$d/libSDL2-2.0.so.0" "$d/LICENSE" "$d/SDL2-LICENSE.txt" "$d/README.txt"
  tar -C "$tmp/$name" --owner=0 --group=0 -czf "build/nexplay-linux-$name.tar.gz" nexplay
done
rm -rf "$tmp"
ls -l build/nexplay-linux-*.tar.gz
