#!/bin/sh
# Builds waze_nav for the Audi MH2p and copies it, with waze_nav.sh (keeps it
# running, see waze_turns in the installer) and the licence files, to the
# ModKit overlay, Update/waze_nav/.   sh build.sh [VERSION]
#
# Needs Docker and the QNX 6.5 ARMv7 toolchain image from
# https://github.com/luka-dev/qnx65-armv7-toolchain, built once as
#   docker build --platform linux/amd64 -t qnx65-armv7-toolchain:4.9 .
# (GCC 4.9; the binary runs on the MH2p's QNX 6.6). GPL-3.0-or-later.
set -e
cd "$(dirname "$0")"
V=${1:-1}
# libscreen.so.1 is on the unit but not in the image: linked against
# maneuver_render's stub with the same name, which is not shipped.
docker run --rm --platform linux/amd64 -v "$PWD/..":/src -w /src/waze_nav -e V="$V" qnx65-armv7-toolchain:4.9 sh -ec '
  Q=arm-unknown-nto-qnx6.5.0eabi
  mkdir -p out
  $Q-gcc -shared -fPIC -I../maneuver_render/mh2p -Wl,-soname,libscreen.so.1 ../maneuver_render/mh2p/screen_stub.c -o out/libscreen.so
  $Q-gcc -std=gnu99 -O2 -Wall -Wextra "-DWN_VERSION=\"$V\"" -o out/waze_nav \
    main.c wn_reader.c wn_filter.c wn_state.c wn_shot.c wn_health.c wn_video.c source_screen.c -lgcc -Lout -lscreen -lm
  $Q-strip out/waze_nav'
DEST=../../modkit/Mods/ClusterIntegration/Update/waze_nav
mkdir -p "$DEST"
cp out/waze_nav waze_nav.sh collect.sh NOTICE.txt "$DEST/"
cp ../maneuver_render/COPYING "$DEST/COPYING"
cp tools/Inter-OFL.txt "$DEST/FONT-OFL.txt"
chmod 755 "$DEST/waze_nav" "$DEST/waze_nav.sh"
rm -rf out
ls -l "$DEST"
