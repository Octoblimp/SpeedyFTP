#!/usr/bin/env bash
# Builds SpeedyFTP for the 3DS: SpeedyFTP.3dsx and, when makerom and
# bannertool are available, SpeedyFTP.cia. Output goes to dist/.
#
# Run from devkitPro's msys2 shell (or any shell with DEVKITPRO set):
#   tools/build-3ds.sh
#
# Needs the 3ds-dev group plus 3ds-curl, 3ds-jansson and patch
# (dkp-pacman -S 3ds-dev 3ds-curl 3ds-jansson patch).
# makerom/bannertool are not in devkitPro's repos; put them on PATH or point
# MAKEROM / BANNERTOOL at them. Without them only the .3dsx is built.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build-3ds"
dist="$root/dist"
DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
# under msys2, stop -DFTPDCONFIG="/config/..." being rewritten into a Windows path
export MSYS2_ARG_CONV_EXCL="-DFTPDCONFIG${MSYS2_ARG_CONV_EXCL:+;$MSYS2_ARG_CONV_EXCL}"

"$DEVKITPRO/portlibs/3ds/bin/arm-none-eabi-cmake" -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$build"

mkdir -p "$dist"
cp "$build/ftpd.3dsx" "$dist/SpeedyFTP.3dsx"
echo "built $dist/SpeedyFTP.3dsx"

MAKEROM="${MAKEROM:-$(command -v makerom || true)}"
BANNERTOOL="${BANNERTOOL:-$(command -v bannertool || true)}"
if [[ -z "$MAKEROM" || -z "$BANNERTOOL" ]]; then
	echo "makerom/bannertool not found: skipping the .cia"
	exit 0
fi

# title version for FBI / the HOME Menu, from CMakeLists.txt's SPEEDYFTP_VERSION
version="$(sed -n 's/^set(SPEEDYFTP_VERSION "\([0-9.]*\)")/\1/p' "$root/CMakeLists.txt")"
IFS=. read -r vmajor vminor vmicro <<< "$version"
titlever=$(( (vmajor << 10) | (vminor << 4) | vmicro ))

meta="$build/cia-meta"
mkdir -p "$meta"
"$BANNERTOOL" makebanner -i "$root/meta/banner.png" -a "$root/meta/audio.wav" -o "$meta/banner.bnr"
"$BANNERTOOL" makesmdh -s "SpeedyFTP" -l "SpeedyFTP: fast, steady FTP server" -p "Octoblimp; ftpd by mtheall" \
	-i "$root/meta/icon.png" -o "$meta/icon.icn"

# makerom resolves the rsf's RomFs path from the working directory
cd "$build"
"$MAKEROM" -f cia -o "$dist/SpeedyFTP.cia" -target t -exefslogo \
	-elf "$build/ftpd.elf" -rsf "$root/meta/speedyftp-cia.rsf" \
	-icon "$meta/icon.icn" -banner "$meta/banner.bnr" \
	-ver "$titlever" -DVERSION_MAJOR="$vmajor" -DAPP_ROMFS=romfs
echo "built $dist/SpeedyFTP.cia (v$version, title version $titlever)"
