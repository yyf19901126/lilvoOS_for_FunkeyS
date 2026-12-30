# AGENTS.md: project guide for AI assistants

Read this first. It explains what LILVO S is, how the parts fit together, how to build and test, and which mistakes can brick or damage a console. Humans should start with [README.md](README.md). Code comments are mostly Chinese; keep that style in existing files. Reply to the user in the user's language.

## In one minute

- LILVO S is a complete system for the **original FunKey S** handheld: Allwinner V3s (one Cortex-A7, 1008 MHz), **64 MB RAM**, 240×240 SPI screen, one speaker, 420 mAh battery.
- Mainline Linux 6.18.55 (no modules) and U-Boot v2026.07, a small Debian 13 base, busybox init. No X, no SDL, no GPU: everything is drawn by the CPU in C.
- 11 libretro cores, each linked **statically** with our own front end into one program per core.
- Games, saves and updates go through a web page over USB. The user never needs a card reader after the first install.
- It grew out of a sister system for another handheld, "DS Micro" (dual screen). Names starting with `fkds` come from there, and some shared scripts have branches for both. On this console, the branch with `FKS=1` or `lilvo,funkey-s` in the device tree applies.

## Where to look

| You want to change | Go to |
|---|---|
| Pages, keys, settings, starting games, lid resume | `launcher/sl_main.c` (state machine), `launcher/sl.h` (read this header first) |
| Scanning games, file types, recent list | `launcher/sl_lib.c` |
| How a theme looks | `launcher/th_basic.c`, `th_tty.c`, `th_neon.c`; 3D consoles in `model3d.c` |
| In-game menu, volume bar, messages | `launcher/skin.c`, `launcher/osd.c` (shared with the emulators) |
| Translations | `launcher/i18n.c` (console), `web/www/zh.js` and the pages (web) |
| Video, sound, input, states of all emulators | `emulator/s_retro.c`, `emulator/s_snd.c` |
| A single core | `cores/cores.txt` (commit), `cores/patches/`, build rules in `cores/build.sh`, default options `DEF_*` in `Makefile` |
| Pushing pixels to the screen, tearing | `display/lilvo_s_dispd.c`, `te_sched.h` |
| Buttons, lid, battery, power key, clock | `system/lilvo_s_keyd.c` |
| Web server and file manager | `web/fkds_webd.c`, `web/fkds_fm.c` (endpoints are listed at the top), `web/www/index.html` |
| Boot order | `rootfs/opt/fkds/etc/rcS` |
| USB network, first boot, storage, power off | `rootfs/opt/fkds/bin/fkds-gadget`, `fkds-firstboot`, `fkds-storage`, `lilvo-s-poweroff` |
| Update package | `package/mkupdate.sh`, `package/install.sh` |
| Card image | `tools/mkrootfs.sh`, `tools/mkimage.sh` |

Every C file starts with a comment on what it does and why. Read it before editing. A number such as `(31)` or `19:` in a comment is the update in which that part was added.

Generated, don't edit by hand: `launcher/fonts.c`, `tty_font12.c`, `tty_ascii12.h`, `tty_zh12.h`, `assets/lilvo-zh.bin`.

## How it runs

```
U-Boot ─ zImage ─ busybox init ─ /opt/fkds/etc/rcS
                                   ├─ lilvo_s_keyd    I2C buttons, lid, battery → virtual keyboard "LILVO keys"
                                   ├─ lilvo_s_dispd   owns the screen (SPI) and backlight
                                   ├─ lilvo_s         launcher ──fork/exec──> s-emu/fkds_retro_<core> <game>
                                   ├─ fkds_webd, fkds_mdns   http://lilvo-s.local over USB
                                   └─ fkds_wdog, dropbear (SSH)
```

- **Screen:** clients write RGB565 frames into shared memory (`/run/fkds/sdisp.fb`, two buffers) and send `flip N` to `/run/fkds/sdisp.sock`. The protocol is in `launcher/sdisp.h`. Only `lilvo_s_dispd` touches SPI.
- **Input:** launcher and emulators read evdev. Key codes are listed in `lilvo_s_keyd.c`.
- **Launcher → emulator:** one process at a time, options passed as `LILVO_S_*` environment variables (`emu_spawn` in `sl_main.c`). The launcher frees NEON's cached pictures first, because memory is tight.
- **Lid closed:** the hardware cuts power about 3 seconds later. The emulator saves its state at once and leaves a resume mark; the next boot goes straight back into the game. Anything added to this path must be fast.
- **Failed boots:** a boot counts as good only when USB, web server, screen, sound and backlight are up (end of `rcS`). After three bad ones U-Boot starts `zImage.prev`.

### Storage

| Partition | Mounted at | Contents |
|---|---|---|
| p1 FAT32 `LILVO-BOOT` | not mounted | kernel, device tree, `extlinux/` |
| p2 ext4 | `/` | system in `/opt/fkds`; settings in `/var/lib/fkds/lilvo`; logs in `/var/lib/fkds/logs` |
| p3 exFAT `LILVO S` | `/boot/fkds` | `roms/<SYSTEM>/`, `saves/`, `bios/`, `lilvo/states/` |

System folders: `GB GBC GBA NES SNES MD SMS GG PCE PS1 NGP WS LYNX`. `/run/fkds` is in RAM and holds live logs and sockets.

## Build and test

```
sudo apt install build-essential git gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf
make system        # everything except the emulators, seconds
make               # also downloads and builds the cores the first time
make host          # launcher for the PC
make host-gba      # one emulator for the PC
make package V=34  # build/lilvo-s-update-34.tgz
```

You can check most changes without a console. Do so before asking the user to test:

- **Launcher and themes:** `build/host/lilvo_s script <out> "<keys and shots>"` plays keys and saves screenshots. Full command in [docs/BUILDING.md](docs/BUILDING.md). Look at the pictures in all three themes and both languages.
- **Emulators:** `S_RETRO_DUMP`, `S_RETRO_FRAMES`, `S_RETRO_KEYS`, `S_RETRO_SHOTS` run them without a screen, on the PC or as ARM programs under `qemu-arm-static`. PC speed says nothing about the V3s.
- **Update package:** unpack it and run `LILVO_ROOT=<folder> sh install.sh`.
- **Screen timing:** the simulations in `display/test/`.

A PC cannot tell you about real speed, SPI, sound, USB, the lid or power. Say clearly what was only tested on a PC.

## Rules that protect the hardware

Details in [docs/HARDWARE.md](docs/HARDWARE.md).

1. **Never** make PCAL6416 pins **P0_5** (system reset) or **P1_2** (lid switch) outputs or enable their pull-ups. Our code never writes the direction registers.
2. Keep the charge current at **400 mA** (AXP209 REG33 = 0xC1).
3. Don't let the kernel manage AXP209 regulators. They power the whole board.
4. The screen needs SPI **mode 3**, 60 MHz.
5. A warm reset can hang. `reboot` powers off on purpose; the user turns the console on again.

6. There are two button chips: PCAL9539A at 0x76 and PCAL6416A at 0x20, with the same registers. Support both, as `lilvo_s_keyd` does, and test changes with `system/test/keyd_test.c`.

## Rules that protect the user's data

1. Update packages must never touch games, saves, states or settings.
2. Don't change file names or the layout of saves and states. The web page and the backups depend on them.
3. PS1 states contain the core's version string. `cores/build.sh` keeps git versions out of it on purpose. Moving to another core commit can make old states unreadable: test loading one first.
4. Write important files to a temporary name, then rename: power can disappear at any moment.
5. New kernels go in with `lilvo-s-kernel-install`, which keeps the old one as the fallback. Never overwrite `zImage.prev` yourself.
6. The default root password in `rootfs-password` is public on purpose. An update must not replace a password the user set.

## Limits to design for

- About 36 MB of RAM is free before a game starts. Don't add caches or background services without counting them.
- One core at 1 GHz. BASIC and TTY redraw only when something changes; NEON sets its own frame interval and stops after 30 s without keys. Keep it that way.
- `make package` ships only the launcher, web server, button service, emulators, web pages and Chinese font. If you change the display service, `lilvo_s_hw`, `lilvo_s_mix`, boot scripts, kernel or U-Boot, extend `mkupdate.sh` **and** `install.sh`.
- Text goes through `T("English")`. Add the Chinese to `i18n.c`, then run `python3 tools/gen_ttyzh.py` in `launcher/`.
- User-facing text is short and plain, in English and Chinese. Call the console "FunKey S".

## Common tasks

**Add a system:** core line in `cores/cores.txt`, build rule in `cores/build.sh`, name in `CORES` (`Makefile`); then platform enum in `sl.h`, folder, file types and program in `sl_lib.c`; art for all themes (`tty_art.h`, `model3d.c`); platform lists in `web/fkds_fm.c` and `web/www/`; licence in `licenses/` and `THIRD_PARTY.md`.

**Release an update:** raise the number in `DEV`, `make`, `make package`, trial-install, then test on a console. `install.sh` accepts consoles from dev 22 up to that number.

**Debug a report from a user:** ask for `/var/lib/fkds/logs/s-ui.txt` (self-check after each boot) and, for a game, `s-emu.txt` and `s-emu-prev.txt` (last two games). Buttons: `s-keys.txt` (which chip was found). USB: `s-usb.txt`. Screen: `s-panel.txt`. Live: `/opt/fkds/bin/lilvo-s-ui report`. Over USB: `ssh root@lilvo-s.local`, password in the README.

## Known limits

- Never tested with a real game: Atari Lynx.
- The PS1 game Alpha (one particular disc image) stays on its loading screen. Investigated and set aside.
- Heavy SNES and PS1 games are too slow for this CPU.
- Warm reset is unsolved, see above.

## Don't commit

Games, BIOS files, saves, card images, tokens, personal paths. Two cores (snes9x2005, PicoDrive) are non-commercial, so the whole system may not be sold. No licence is chosen for LILVO's own code: don't add one unless the owner asks.
