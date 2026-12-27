#!/bin/bash
# tools/mkrootfs.sh <base-rootfs.tar.xz or folder> <output folder>: the complete root file system, from the base system and this repository.
#   Run "make" first. Has to run as root (file owners). The base system is on the release page.
set -e
BASE=$(realpath -m "$1"); OUT=$(realpath -m "$2"); [ $# = 2 ] || BASE=; cd "$(dirname "$0")/.."
[ -e "$BASE" ] && [ -n "$OUT" ] || { echo "usage: $0 <base-rootfs.tar.xz or folder> <output folder>"; exit 2; }
[ "$(id -u)" = 0 ] || { echo "run this as root"; exit 1; }
[ ! -e "$OUT" ] || { echo "$OUT exists already"; exit 1; }
[ -x build/bin/lilvo_s ] && [ -x build/s-emu/fkds_retro_gba ] || { echo "run make first"; exit 1; }
N=${V:-$(cat DEV)}
if [ -d "$BASE" ]; then cp -a "$BASE" "$OUT"; else mkdir -p "$OUT"; tar xpf "$BASE" --numeric-owner -C "$OUT"; fi
[ -L "$OUT/bin" ] && [ -L "$OUT/usr/bin/awk" ] || { echo "the links in the base system got lost while unpacking: use GNU tar"; exit 1; }
F=$OUT/opt/fkds
cp -r --no-preserve=ownership rootfs/. "$OUT/"
mkdir -p $F/{bin,s-emu,www,share/u-boot,etc} "$OUT/var/lib/fkds/"{lilvo,logs,backup} "$OUT/boot/fkds"
install -m 755 build/bin/* $F/bin/
install -m 755 build/s-emu/fkds_retro_* $F/s-emu/
cp -r --no-preserve=ownership web/www/. $F/www/
install -m 644 assets/lilvo-zh.bin $F/share/
cp -r --no-preserve=ownership licenses THIRD_PARTY.md $F/share/
chmod 755 $F/bin/* $F/etc/rcS
echo "LILVO S $(cat VERSION) (dev $N, $(date +%Y-%m-%d))" > $F/etc/version
# defaults, and the mark that makes the first start create the games partition
echo 8 > "$OUT/var/lib/fkds/lilvo/brightness"; echo 6 > "$OUT/var/lib/fkds/lilvo/s-volume"; echo new > "$OUT/var/lib/fkds/firstboot"
# root password (see the README)
sed -i "s|^root:[^:]*:|root:$(cat rootfs-password):|" "$OUT/etc/shadow"
# SSH host keys are made on the console itself, never shipped
[ -z "$(ls -A "$OUT/etc/dropbear")" ] || { echo "the base system contains SSH host keys"; exit 1; }
echo "$OUT: $(du -sm "$OUT" | cut -f1) MB, $(cat $F/etc/version)"
