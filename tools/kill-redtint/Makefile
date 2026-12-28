ifeq ($(strip $(DEVKITPRO)),)
$(error "DEVKITPRO is not set")
endif
include $(DEVKITPRO)/libounce/switch2_rules

ARCH      := $(SWITCH2_CPU) -mtp=soft -fPIE
CPPFLAGS  += -I$(LIBNX)/include -I$(PORTLIBS_SWITCH2)/include -D__SWITCH2__
CFLAGS    += -g -O2 -Wall $(ARCH)
LDFLAGS   := -specs=$(LIBNX)/switch.specs $(ARCH) -L$(PORTLIBS_SWITCH2)/lib -L$(LIBNX)/lib
LIBS      := -lounce -lnx

.PHONY: all clean
all: kill-redtint.nro

kill-redtint.elf: source/main.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LDFLAGS) $(LIBS) -o $@

kill-redtint.nacp:
	nacptool --create "Kill RedTint" "rescue" "1.0.0" kill-redtint.nacp

kill-redtint.nro: kill-redtint.elf kill-redtint.nacp
	elf2nro $< $@ --nacp=kill-redtint.nacp

clean:
	rm -f kill-redtint.elf kill-redtint.nro kill-redtint.nacp
