#!/bin/bash
# package/mkupdate.sh <number>: build/lilvo-s-update-<number>.tgz from build/bin, build/s-emu, web/www, assets and licenses
set -e
cd "$(dirname "$0")/.."; N=${1:-$(cat DEV)}; [[ $N =~ ^[0-9]+$ ]] || { echo "usage: make package [V=<number>]"; exit 2; }
P=lilvo-s-update-$N; D=build/$P; [ ! -e "$D" ] || { echo "$D exists already: remove it or use another number"; exit 1; }
mkdir -p $D/files/{bin,s-emu,www,licenses}
sed "s/@N@/$N/g; s/@VERSION@/$(cat VERSION)/g; s/@DATE@/$(date +%Y-%m-%d)/g" package/install.sh > $D/install.sh
cp build/bin/{lilvo_s,fkds_webd,lilvo_s_keyd} $D/files/bin/
cp build/s-emu/fkds_retro_* $D/files/s-emu/
cp web/www/*.* $D/files/www/        # the fonts never change, they are in the card image
cp assets/lilvo-zh.bin $D/files/
cp rootfs-password $D/files/root-password
cp -r licenses/{noto-sans-cjk,picodrive,snes9x2005} $D/files/licenses/
( cd $D; find install.sh files -type f | sort | xargs -d '\n' md5sum > MD5SUMS )
tar czf build/$P.tgz --owner=0 --group=0 -C build $P
ls -la build/$P.tgz
