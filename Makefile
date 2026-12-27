# LILVO S. Everything goes to build/.
#   make            everything that runs on the console
#   make system     without the emulators (seconds)
#   make host       the launcher for a PC; make host-gba (nes, ps1 ...) an emulator for a PC
#   make package    update package for the web page (number in DEV, or V=33)
CROSS   ?= arm-linux-gnueabihf-
CC      := $(CROSS)gcc
CXX     := $(CROSS)g++
STRIP   := $(CROSS)strip
CFLAGS  ?= -O2 -w
ARCH    := -static -march=armv7-a -mfpu=neon
B       := build
V       ?=

LAUNCHER := $(addprefix launcher/,sl_main.c sl_lib.c th_basic.c th_tty.c th_neon.c model3d.c tty_font12.c gfx.c fonts.c osd.c skin.c i18n.c s_states.c savehist.c)
EMU      := emulator/s_retro.c emulator/s_snd.c $(addprefix launcher/,gfx.c fonts.c osd.c skin.c i18n.c s_states.c)
HDRS     := $(wildcard launcher/*.h emulator/*.h display/*.h)
CORES    := gb gba lynx md nes ngp pce ps1 sms snes ws
SMALL    := lilvo_s_keyd lilvo_s_hw lilvo_s_mix fkds_wdog fkds_mdns fkds_storage

# core options that differ from the core's own defaults
DEF_gba  := gpsp_frameskip=auto
DEF_nes  := fceumm_aspect=PP
DEF_ps1  := pcsx_rearmed_frameskip_type=auto
DEF_snes := snes9x_2005_frameskip=auto
DEF_md   := picodrive_frameskip=auto

all: system emulators
system: $(addprefix $(B)/bin/,lilvo_s lilvo_s_dispd fkds_webd $(SMALL))
emulators: $(addprefix $(B)/s-emu/fkds_retro_,$(CORES))

$(B)/bin $(B)/s-emu $(B)/host:
	mkdir -p $@
$(B)/bin/lilvo_s: $(LAUNCHER) $(HDRS) | $(B)/bin
	$(CC) $(CFLAGS) -static -mcpu=cortex-a7 -mfpu=neon-vfpv4 -o $@ $(LAUNCHER) -lm && $(STRIP) $@
$(B)/bin/lilvo_s_dispd: display/lilvo_s_dispd.c $(HDRS) | $(B)/bin
	$(CC) $(CFLAGS) $(ARCH) -Ilauncher -o $@ $< -lm && $(STRIP) $@
$(B)/bin/fkds_webd: web/fkds_webd.c web/fkds_fm.c launcher/savehist.c launcher/savehist.h | $(B)/bin
	$(CC) $(CFLAGS) -static -march=armv7-a -mfpu=neon -Ilauncher -o $@ $(filter %.c,$^) -lm -lpthread && $(STRIP) $@
$(addprefix $(B)/bin/,$(SMALL)): $(B)/bin/%: system/%.c | $(B)/bin
	$(CC) $(CFLAGS) $(ARCH) -o $@ $< -lpthread && $(STRIP) $@

$(B)/cores/arm/lib%.a:
	cores/build.sh arm $*
$(B)/cores/host/lib%.a:
	cores/build.sh host $*
.PRECIOUS: $(B)/cores/arm/lib%.a $(B)/cores/host/lib%.a

# one program per core, linked statically
define EMU_CC
	mkdir -p $(1); set -e; for f in $(EMU); do $(2) $(CFLAGS) -Ilauncher -DCORE_NAME='"$*"' $(if $(DEF_$*),-DCORE_DEFAULTS='"$(DEF_$*)"') -c $$f -o $(1)/$$(basename $$f .c).o; done
endef
A7 := -static -mcpu=cortex-a7 -mfpu=neon-vfpv4
$(B)/s-emu/fkds_retro_%: $(B)/cores/arm/lib%.a $(EMU) $(HDRS) | $(B)/s-emu
	$(call EMU_CC,$(B)/obj/arm-$*,$(CC) $(A7))
	$(CXX) $(A7) -o $@ $(B)/obj/arm-$*/*.o $< -lm -lpthread -ldl && $(STRIP) $@
host-%: $(B)/cores/host/lib%.a $(EMU) $(HDRS) | $(B)/host
	$(call EMU_CC,$(B)/obj/host-$*,gcc)
	g++ -o $(B)/host/fkds_retro_$* $(B)/obj/host-$*/*.o $< -lm -lpthread -ldl

host: $(B)/host/lilvo_s
$(B)/host/lilvo_s: $(LAUNCHER) $(HDRS) | $(B)/host
	gcc -g $(CFLAGS) -o $@ $(LAUNCHER) -lm

package: all
	package/mkupdate.sh $(V)
clean:
	rm -rf build/bin build/s-emu build/obj build/host
.PHONY: all system emulators host package clean
