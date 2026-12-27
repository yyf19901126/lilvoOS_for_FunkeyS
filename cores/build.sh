#!/bin/bash
# Fetch, patch and build the libretro cores as static libraries: build/cores/<arm|host>/lib<name>.a
#   cores/build.sh [arm|host] [name ...]      (default: arm, all cores in cores.txt)
# "host" builds are for testing on a PC.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); mkdir -p "$HERE/../build/cores"; OUT=$(cd "$HERE/../build/cores" && pwd)
T=${1:-arm}; shift || true
case $T in arm) X=${CROSS:-arm-linux-gnueabihf-};; host) X="";; *) echo "usage: $0 [arm|host] [name ...]"; exit 2;; esac
J=-j$(nproc); [ $# -gt 0 ] || set -- $(awk '!/^#/ && NF { print $1 }' "$HERE/cores.txt")
mkdir -p "$OUT/src" "$OUT/$T" "$OUT/log"
# The makefiles put "git describe" into the binaries, and PS1 save states carry that string: keep it empty so states stay
# readable across builds (and so this repository's own hash never ends up there).

fetch() {      # the exact commit, once, into src/<name>
  read -r _ url rev _ <<< "$(awk -v n="$1" '$1 == n' "$HERE/cores.txt")"; [ -n "$url" ] || { echo "unknown core: $1"; exit 2; }
  local d=$OUT/src/$1; [ -f "$d/.fetched" ] && return
  git init -q "$d"; git -C "$d" remote add origin "$url" 2>/dev/null || true
  git -C "$d" fetch -q --depth 1 origin "$rev"; git -C "$d" checkout -q FETCH_HEAD; git -C "$d" submodule -q update --init --recursive --depth 1
  touch "$d/.fetched"
}
mk() {         # make with the right compiler and flags
  if [ $T = arm ]; then make $J "$@" CC="${X}gcc $A $CF" CXX="${X}g++ $A $CF" AR=${X}ar AS=${X}as
  elif [ -n "$CF" ]; then make $J "$@" CC="gcc $CF" CXX="g++ $CF"
  else make $J "$@"; fi
}
plat() { if [ $T = arm ]; then echo "platform=$1"; else echo platform=unix; fi; }

build() {      # build <name>, in the current directory (a fresh patched copy)
  A=""; CF=""; [ $T = arm ] && A="-mcpu=cortex-a7 -mfpu=neon-vfpv4"
  case $1 in
    gba)  CF="-DROM_BUFFER_SIZE=8"            # 8 MB cartridge buffer, bigger games are paged in from the card
          mk $(plat armv-hardfloat) STATIC_LINKING=1 ;;
    gb)   mk -f Makefile.libretro platform=unix ;;
    nes)  mk -f Makefile.libretro $(plat armv-hardfloat)
          ${X}objcopy --redefine-sym sync=fceumm_jyasic_sync src/boards/jyasic.o ;;      # clashes with sync() when linked statically
    pce|ngp|ws|lynx) mk $(plat armv-hardfloat) ;;
    sms)  ( cd platforms/libretro; mk platform=unix ) ;;
    ps1)  mk -f Makefile.libretro $(plat armv-cortexa7-neon-hardfloat)
          local L; L=$(find . -type d -name libretro-common | head -1)                   # two files its makefile leaves out
          for f in lists/dir_list compat/compat_strcasestr; do ${X}gcc $A -O2 -I$L/include -c $L/$f.c -o x_${f#*/}.o; done ;;
    snes) [ $T = arm ] && A="-marm $A -mfloat-abi=hard"
          mk platform=unix ;;
    md)   sed -i 's/ -flto\b//g' Makefile Makefile.libretro
          if [ $T = arm ]; then A="-marm $A -mfloat-abi=hard"
            make -C cpu/cyclone CONFIG_FILE=../cyclone_config.h HAVE_ARMv6=1             # its generator has to run on the PC
            mk -f Makefile.libretro platform=armv-neon-hardfloat-armasm ARCH=arm CYCLONE_CC=gcc CYCLONE_CXX=g++ HAVE_ARMv6=1
          else mk -f Makefile.libretro platform=unix; fi ;;
    *)    echo "no build rule for $1"; exit 1 ;;
  esac
}

for c in "$@"; do
  fetch "$c"; w=$OUT/$T/$c; lib=$OUT/$T/lib$c.a; log=$OUT/log/$T-$c.log
  rm -rf "${OUT:?}/${T:?}/${c:?}" "${OUT:?}/${T:?}/lib${c:?}.a"
  cp -r "$OUT/src/$c" "$w"
  [ -f "$HERE/patches/$c.patch" ] && patch -s -p1 -d "$w" < "$HERE/patches/$c.patch"
  # Only the object files are used. Some upstream makefiles cannot link their own shared library for this platform; that alone is fine.
  ( set -e; export GIT_DIR=/nonexistent; cd "$w"; find . -name '*.o' -delete; build "$c" ) > "$log" 2>&1 || { grep -q 'ld returned' "$log" && ! grep -E ' error: |Error 127' "$log" | grep -qv collect2; } || { echo "$c: FAILED, see $log"; exit 1; }
  ( cd "$w"; find . -name '*.o' -not -path './cpu/cyclone/*' | xargs ${X}ar rcs "$lib" )
  if [ $T$c = armmd ]; then ${X}ar rs "$lib" "$w/cpu/cyclone/Cyclone.o" "$w/cpu/cyclone/tools/idle.o"; fi
  echo "$c: $(stat -c %s "$lib") bytes"
done
