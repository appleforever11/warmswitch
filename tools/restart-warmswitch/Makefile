ifeq ($(strip $(DEVKITPRO)),)
$(error "DEVKITPRO is not set")
endif
include $(DEVKITPRO)/libounce/switch2_rules

ARCH      := $(SWITCH2_CPU) -mtp=soft -fPIE
CPPFLAGS  += -I$(LIBNX)/include -I$(PORTLIBS_SWITCH2)/include -D__SWITCH2__
CFLAGS    += -g -O2 -Wall $(ARCH)
LDFLAGS   := -specs=$(LIBNX)/switch.specs $(ARCH) -L$(PORTLIBS_SWITCH2)/lib -L$(LIBNX)/lib
LIBS      := -lounce -lnx

TARGET    := restart-warmswitch

.PHONY: all clean
all: $(TARGET).nro

$(TARGET).elf: source/main.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LDFLAGS) $(LIBS) -o $@

$(TARGET).nacp:
	nacptool --create "Restart WarmSwitch" "tools" "1.0.0" $@

$(TARGET).nro: $(TARGET).elf $(TARGET).nacp
	elf2nro $< $@ --nacp=$(TARGET).nacp

clean:
	rm -f $(TARGET).elf $(TARGET).nro $(TARGET).nacp
