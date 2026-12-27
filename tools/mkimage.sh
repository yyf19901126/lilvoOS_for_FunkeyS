#!/bin/bash
# tools/mkimage.sh <root file system folder> <boot folder> <output.img>: a card image for the FunKey S. Run as root.
#   boot folder: zImage, sun8i-v3s-lilvo-funkey-s.dtb, u-boot-sunxi-with-spl.bin (see docs/BUILDING.md, or the release page)
#   MBR; U-Boot at 8 KB; p1 FAT32 "LILVO-BOOT" 128 MB; p2 ext4 800 MB; the console makes p3 (exFAT "LILVO S", games) on its first start.
set -e
[ $# = 3 ] && ROOT=$(realpath -m "$1") && BOOT=$(realpath -m "$2") && IMG=$(realpath -m "$3"); cd "$(dirname "$0")/.."
[ -d "$ROOT/opt/fkds" ] && [ -f "$BOOT/zImage" ] && [ -n "$IMG" ] || { echo "usage: $0 <rootfs folder> <boot folder> <output.img>"; exit 2; }
[ ! -e "$IMG" ] || { echo "$IMG exists already"; exit 1; }
FAT_MB=128; ROOT_MB=800; T=$(mktemp -d)
mkdir -p "$T/boot/dtb"
# the same kernel in both slots: U-Boot falls back to the .prev one after three failed starts, updates replace the main one
cp "$BOOT/zImage" "$T/boot/zImage"; cp "$BOOT/zImage" "$T/boot/zImage.prev"
cp "$BOOT/sun8i-v3s-lilvo-funkey-s.dtb" "$T/boot/dtb/"; cp "$BOOT/sun8i-v3s-lilvo-funkey-s.dtb" "$T/boot/dtb/lilvo-s.prev.dtb"
cp -r boot/extlinux "$T/boot/"
truncate -s $((1 + FAT_MB + ROOT_MB))M "$IMG"
sfdisk -q "$IMG" <<EOT
label: dos
label-id: 0x4c565353
start=1MiB, size=${FAT_MB}MiB, type=c, bootable
start=$((1 + FAT_MB))MiB, size=${ROOT_MB}MiB, type=83
EOT
dd if="$BOOT/u-boot-sunxi-with-spl.bin" of="$IMG" bs=1024 seek=8 conv=notrunc status=none
export MTOOLS_SKIP_CHECK=1
mkfs.vfat -C -F 32 -n LILVO-BOOT "$T/p1.img" $((FAT_MB * 1024)) > /dev/null
mcopy -s -i "$T/p1.img" "$T/boot/"* ::/
dd if="$T/p1.img" of="$IMG" bs=1M seek=1 conv=notrunc status=none
mkfs.ext4 -q -L lilvo-s-root -O ^metadata_csum_seed -E root_owner=0:0 -d "$ROOT" "$T/p2.img" ${ROOT_MB}M
e2fsck -fn "$T/p2.img" > /dev/null
dd if="$T/p2.img" of="$IMG" bs=1M seek=$((1 + FAT_MB)) conv=notrunc,sparse status=none
rm -r "${T:?}"
ls -la "$IMG"
