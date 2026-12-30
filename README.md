# LILVO S

A small operating system for the original [FunKey S](https://www.funkey-project.com/) keychain handheld (Allwinner V3s, 64 MB RAM, 240×240 screen), built on mainline Linux 6.18.

[中文说明](README.zh.md)

![BASIC, TTY and NEON themes](docs/images/themes.png)

## What it does

- **12 systems, one launcher**: Game Boy, Game Boy Color, Game Boy Advance, NES, Super Nintendo, Mega Drive, Master System, Game Gear, PC Engine, PlayStation, Neo Geo Pocket, WonderSwan, plus Atari Lynx (never tested with a real game).
- **Three themes**: BASIC (plain list), TTY (terminal), NEON (one console per screen, 3D wireframes).
- **Close the lid and carry on later**: closing the lid saves the state and powers off; opening it resumes the game.
- **Game Manager in the browser**: plug in USB and open `http://lilvo-s.local` (or `http://10.42.1.1`) to add games, covers and BIOS files, manage saves and install system updates. No card reader needed.
- **English and Simplified Chinese**, on the console and on the web page.
- **Two kernels on the card**: if the new one fails to boot three times, U-Boot goes back to the previous one.

No games and no BIOS files are included. Use your own.

## Install

Download the image from [Releases](https://github.com/yyf19901126/lilvoOS_for_FunkeyS/releases) and follow the [flashing guide](docs/FLASHING.md): balenaEtcher or the command line, on a Mac or Windows. Use a separate card and keep the original one.

## Layout

| Folder | Contents |
|---|---|
| `launcher/` | Launcher, themes, fonts, drawing library, translations |
| `emulator/` | libretro front end: one static program per core |
| `cores/` | Upstream commits (`cores.txt`), our patches, build script |
| `display/` | Display service: pushes frames to the ST7789V over SPI, in step with the panel's TE signal |
| `system/` | Buttons, battery and lid (`lilvo_s_keyd`), hardware tool, mixer, watchdog, mDNS, card check |
| `web/` | Web server and the Game Manager page |
| `kernel/`, `u-boot/`, `boot/` | Device tree, kernel config, U-Boot patch and boot menu |
| `rootfs/` | Our files on top of the base root file system |
| `package/` | Update packages for the web page |
| `docs/` | [Building](docs/BUILDING.md), [hardware notes](docs/HARDWARE.md) |

Most code comments are in Chinese. Working on this with an AI assistant? Point it to [AGENTS.md](AGENTS.md) first.

## Build

On Ubuntu 24.04 or similar:

```
sudo apt install build-essential git gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf
make                  # downloads and builds the cores the first time
make package V=34     # build/lilvo-s-update-34.tgz, install it from System update on the web page
```

To try the launcher on a PC, see [docs/BUILDING.md](docs/BUILDING.md).

The base root file system (a small Debian 13 with busybox, dropbear and exFAT tools) is too large for git. It is attached to the release as `lilvo-s-base-rootfs.tar.xz`, together with a ready-made card image. See [docs/BUILDING.md](docs/BUILDING.md).

## Security

The console runs an SSH server and the web page has no password. Both are reachable only over the USB cable, but anyone who can plug it in has full access. You get root on your own console: `ssh root@lilvo-s.local`, password `funkeyfan4`. This password is public on purpose; change it with `passwd` if you like, updates keep your own password.

## Licences

See [THIRD_PARTY.md](THIRD_PARTY.md). Two cores, snes9x2005 and PicoDrive, may **not** be used commercially. LILVO's own code is shared free of charge with fellow FunKey S owners; no formal licence has been chosen yet.

LILVO S is an independent project and is not affiliated with the FunKey Project.
