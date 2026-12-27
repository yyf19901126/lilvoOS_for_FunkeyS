# FunKey S hardware notes

Checked against the FunKey-S-Hardware netlist (Rev. E), the original kernel's device tree, and a real console.

| Part | Details |
|---|---|
| SoC | Allwinner V3s, one Cortex-A7 at 1008 MHz, 64 MB RAM |
| Screen | ST7789V 240×240 on SPI0 at 60 MHz, SPI **mode 3**. D/C = PC0, RESET = PB2, TE = PB1 |
| Backlight | PB4 (PWM). Low or floating = on, high = off |
| Buttons | PCAL6416 at 0x20 (some units: PCAL9539A at 0x76), active low |
| Power | AXP209 at 0x34. The MENU button is its power key |
| Sound | V3s codec, right channel only (one speaker), amplifier enable = PF6 |
| USB | Micro-USB, device only |
| Clock | 32.768 kHz crystal, keeps running while the battery has charge |
| Serial | PB8 / PB9, 115200, unpopulated pads |

## Things that can damage or lock up a console

- **Never** set PCAL6416 pins P0_5 (system reset) or P1_2 (N_OE, lid switch) as outputs or enable their pull-ups. Pull-up masks: P0 = 0xDF, P1 = 0xF8.
- The battery is 420 mAh. Set the AXP209 charge current to 400 mA (REG33 = 0xC1) as early as possible; the chip's default is too high. U-Boot does it first, the boot script again.
- The kernel must not manage the AXP209 regulators: they power the whole board.
- A warm reset can hang, so `reboot` powers the console off instead.

## Button map (measured)

Right P0_0, Down P0_1, L P0_2, Up P0_3, Left P0_4, START P0_6, Fn P0_7, X P1_3, A P1_4, Y P1_5, B P1_6, R P1_7. X/Y and A/B are swapped compared with the netlist names.
