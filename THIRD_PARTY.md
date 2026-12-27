# Third-party software

Emulator cores are downloaded at build time (`cores/cores.txt` has the exact commits) and linked statically with `emulator/`. Their licences apply to the resulting programs.

| Part | Source | Licence |
|---|---|---|
| gpSP (GBA) | libretro/gpsp, patched | GPL-2.0 |
| Gambatte (GB, GBC) | libretro/gambatte-libretro | GPL-2.0 |
| FCEUmm (NES) | libretro/libretro-fceumm | GPL-2.0 |
| Beetle PCE Fast / NGP / WonderSwan | libretro/beetle-* | GPL-2.0 |
| Handy (Lynx) | libretro/libretro-handy | zlib |
| Gearsystem (SMS, GG) | drhelius/Gearsystem | GPL-3.0 |
| PCSX-ReARMed (PS1) | libretro/pcsx_rearmed, patched | GPL-2.0 |
| **Snes9x 2005 (SNES)** | libretro/snes9x2005 | **non-commercial** |
| **PicoDrive (MD)** | libretro/picodrive | **non-commercial** |
| `emulator/libretro.h` | RetroArch | MIT |
| Nunito (`launcher/fonts.c`) | Google Fonts | OFL-1.1 |
| Fusion Pixel 12px (`launcher/tty_font12.c` and the headers made from it) | TakWolf | OFL-1.1 |
| Noto Sans CJK SC (`assets/lilvo-zh.bin`) | Google / Adobe | OFL-1.1 |
| Linux, U-Boot (patch, device tree, configs) | kernel.org, u-boot.org | GPL-2.0 |

Licence texts are in `licenses/`. The BASIC theme takes its look from [MinUI](https://github.com/shauninman/MinUI); no MinUI code is used. Pin assignments and panel settings come from the FunKey Project's hardware files and kernel.
