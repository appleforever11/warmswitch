# warmswitch: a warm night tint for Nintendo Switch 2 (kaiHEN).
#
# Two halves, one package name (change PKG to rename everything):
#   PKG-ctl.nro      the config UI (screen0 app; previews the tint live)
#   PKG-daemon.nso   the persistent kaiHEN plugin (holds the vi2 overlay)
#
#   make            builds both
#   make nro        config UI only
#   make plugin     persistent kaiHEN plugin only
#   make clean
#
# Build in the ounce-devkit container:
#   docker run --rm -v /home/habs/swi/redtint/warmswitch:/work -w /work \
#     -e DEVKITPRO=/opt/devkitpro ounce-devkit:latest make
ifeq ($(strip $(DEVKITPRO)),)
$(error "DEVKITPRO is not set")
endif
include $(DEVKITPRO)/libounce/switch2_rules

# Package name: the NRO is PKG-ctl, the plugin PKG-daemon (its SD folder
# /kaihen/plugins/PKG-daemon/ and the HEN plugin name must match).
PKG       ?= warmswitch
# Display name shown at the top of warmswitch-ctl's panel and in the homebrew menu.
PKG_TITLE ?= WarmSwitch
CTL       := $(PKG)-ctl
DAEMON    := $(PKG)-daemon

ARCH      := $(SWITCH2_CPU) -mtp=soft -fPIE
CPPFLAGS  += -I$(LIBNX)/include -I$(PORTLIBS_SWITCH2)/include -Icommon -I. -D__SWITCH2__ -DPKG_NAME=\"$(PKG)\" -DPKG_TITLE=\"$(PKG_TITLE)\"
CFLAGS    += -g -O2 -Wall -ffunction-sections $(ARCH)
LDFLAGS   := -specs=$(LIBNX)/switch.specs $(ARCH) -L$(PORTLIBS_SWITCH2)/lib -L$(LIBNX)/lib

# libounce provides vi2MakeBasicPresentOptions; -lnx brings the rest of libnx.
LIBS      := -lounce -lnx

# Shared render math + config live in common/ (also used by plugins/redtint -
# the math exists in exactly one place).  common/vi2_overlay.c is compiled
# ONLY into the plugin: the ctl NRO renders on screen0 and never touches the
# vi2/grvisor overlay (its session is a single shared instance the plugin
# holds).
COMMON_C  := common/tint_common.c common/tint_config.c common/tint_math.c \
             common/refcard.c
# Van Gogh's Starry Night (public domain), raw RGB888 640x507, embedded via
# .incbin so the config UI needs no image decoder on console.
ASSETS    := common/starry_640x507.rgb
OBJS      := build/main.o $(patsubst common/%.c,build/common_%.o,$(COMMON_C)) \
             build/starry_data.o

.PHONY: all nro plugin clean

all: $(CTL).nro plugin

nro: $(CTL).nro

plugin:
	@$(MAKE) -C plugins/$(DAEMON) PKG=$(PKG)

build:
	@mkdir -p build

build/main.o: source/main.c | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/common_%.o: common/%.c | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/starry_data.o: common/starry.S $(ASSETS) | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/$(CTL).elf: $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/$(CTL).nacp:
	nacptool --create "$(PKG_TITLE)" "$(PKG)" "0.3.0" build/$(CTL).nacp

$(CTL).nro: build/$(CTL).elf build/$(CTL).nacp icon.jpg
	elf2nro $< $@ --nacp=build/$(CTL).nacp --icon=$(CURDIR)/icon.jpg

clean:
	rm -rf build $(CTL).nro
	@$(MAKE) -C plugins/$(DAEMON) clean

-include $(OBJS:.o=.d)
