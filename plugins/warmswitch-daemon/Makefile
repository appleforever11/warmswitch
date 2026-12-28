# warmswitch-daemon: the kaiHEN plugin (NSO) half of warmswitch, libounce.
#
#   make            builds PKG-daemon.nso   (PKG defaults to warmswitch)
#   make clean
#
# Install: copy PKG-daemon.nso to /kaihen/plugins/PKG-daemon/PKG-daemon.nso on
# the SD card (kaiHEN moves a .nso dropped directly in /kaihen/plugins/ into
# its own folder at boot; see ../../README.md).  The folder name MUST equal the
# plugin name HEN registers (the ctl NRO starts/stops it by that name).
#
# The plugin renders the persistent transparent warm tint from
# /kaihen/plugins/PKG-daemon/config.ini (fallback /switch/PKG-daemon/config.ini),
# which PKG-ctl.nro writes.  Shared code lives in ../../common.
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

include $(DEVKITPRO)/libounce/switch2_rules

PKG      ?= warmswitch
TARGET   := $(PKG)-daemon
BUILD    := build
COMMON   := ../../common

ARCH     := $(SWITCH2_CPU) -mtp=soft -fPIE
CFLAGS   := -g -Wall -Wextra -Wno-unused-parameter -O2 -ffunction-sections -fdata-sections \
            $(ARCH) $(CPPFLAGS) -I$(LIBNX)/include -I$(PORTLIBS_SWITCH2)/include -I$(COMMON) $(PKG_DEF)
LDFLAGS  := -specs=$(LIBNX)/switch.specs -g $(ARCH)
# libounce without mimalloc (see <kaihen/plugin.h>).
LIBS     := -lkaihen_plugin -lounce_core
LIBDIRS  := -L$(PORTLIBS_SWITCH2)/lib -L$(LIBNX)/lib

# No refcard.c here: the plugin shows the tint only, never the test card.
PKG_DEF  := -DPKG_NAME=\"$(PKG)\"
CFILES   := source/main.c \
            $(COMMON)/tint_common.c $(COMMON)/tint_config.c \
            $(COMMON)/tint_math.c $(COMMON)/vi2_overlay.c \
            $(COMMON)/sys_gate.c
OFILES   := $(addprefix $(BUILD)/,$(notdir $(CFILES:.c=.o)))
vpath %.c source $(COMMON)

.PHONY: all clean
all: $(TARGET).nso

$(BUILD):
	@mkdir -p $@

$(BUILD)/%.o: %.c | $(BUILD)
	@echo $(notdir $<)
	@$(CC) -MMD -MP $(CFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OFILES)
	@echo linking $(notdir $@)
	@$(CC) $(LDFLAGS) $(OFILES) $(LIBDIRS) $(LIBS) -o $@

$(TARGET).nso: $(BUILD)/$(TARGET).elf
	@elf2nso $< $@
	@echo built ... $(notdir $@)

clean:
	@rm -rf build $(TARGET).nso

-include $(OFILES:.o=.d)
