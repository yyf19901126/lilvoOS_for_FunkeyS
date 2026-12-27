# Building

Everything goes to `build/`. `make system` builds everything except the emulators and takes seconds. `make` also downloads and builds the cores.

## Update packages

`make package V=<number>` makes `build/lilvo-s-update-<number>.tgz`. The console accepts it if it runs dev 22 up to that number. It replaces the launcher, web server, button service, emulators, web pages and Chinese font.

It does **not** contain the display service, `lilvo_s_hw`, `lilvo_s_mix`, boot scripts, kernel or U-Boot. If you change those, add them to `package/mkupdate.sh` and `package/install.sh`.

Try a package on a PC first: unpack it and run `LILVO_ROOT=/some/folder sh install.sh`, where the folder has `opt/fkds/etc/version`, `opt/fkds/bin/fkds_webd` and `opt/fkds/www`.

## On a PC

```
make host
mkdir -p /tmp/s/out /tmp/s/data
LILVO_S_ROMS=/path/to/roms LILVO_S_DATA=/tmp/s/data LILVO_S_RECENT=/tmp/s/recent.txt LILVO_S_LIBCACHE=/tmp/s/cache.txt \
LILVO_CJK=assets/lilvo-zh.bin LILVO_S_THEME=neon LILVO_S_LANG=en \
  build/host/lilvo_s script /tmp/s/out "home run:900 shot:home r r run:900 a run:300 shot:games"
```

This plays the keys and saves 240×240 BGRA pictures as `.raw`. Games go into one folder per system: `GB GBC GBA NES SNES MD SMS GG PCE PS1 NGP WS LYNX`.

`make host-gba` (or `nes`, `ps1` ...) builds one emulator for the PC. With `S_RETRO_DUMP=<folder> S_RETRO_FRAMES=600 S_RETRO_SHOTS=300,600` it runs without a screen and saves frames as RGB565. The ARM programs do the same under `qemu-arm-static`.

After changing `launcher/i18n.c`, run `python3 tools/gen_ttyzh.py` in `launcher/`.

`display/test/` has a simulation of tearing against panel timing (`te_test.c`) and a test of the TE measurement (`te_unit.c`):

```
gcc -w -Ilauncher -o /tmp/te_test display/test/te_test.c -lm && /tmp/te_test
```

## Cores

`cores/build.sh arm ps1` rebuilds one core from a fresh copy with `cores/patches/ps1.patch` applied. PS1 save states contain the core's version string, so the script keeps git versions out of the build. Don't change that, or older saves may stop loading.

## Kernel

Linux 6.18.55, unmodified, plus our device tree:

```
cp kernel/sun8i-v3s-lilvo-funkey-s.dts linux/arch/arm/boot/dts/allwinner/      # add it to that folder's Makefile
cp kernel/lilvos.config linux/.config
make -C linux ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- olddefconfig zImage dtbs
```

## U-Boot

v2026.07: copy the `.dtsi` to `arch/arm/dts/` and the defconfig to `configs/`, apply `u-boot-lilvo-s.patch`, then `make lilvo_s_funkey_defconfig && make`.

## Card image

Needs `lilvo-s-base-rootfs.tar.xz` from the release, everything above built, and a `boot/` folder with `zImage`, `sun8i-v3s-lilvo-funkey-s.dtb` and `u-boot-sunxi-with-spl.bin` (your own, or `lilvo-s-boot-files.tar.xz` from the release).

```
make all
sudo tools/mkrootfs.sh lilvo-s-base-rootfs.tar.xz build/root
sudo tools/mkimage.sh build/root boot-files build/lilvo-s.img
```

The image is under 1 GB. On its first start the console makes the games partition ("LILVO S", exFAT) in the rest of the card. The default root password is stored as a hash in `rootfs-password`.
