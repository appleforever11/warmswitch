ifeq ($(strip $(DEVKITPRO)),)
$(error "DEVKITPRO is not set")
endif
include $(DEVKITPRO)/libounce/switch2_rules

ARCH      := $(SWITCH2_CPU) -mtp=soft -fPIE
CPPFLAGS  += -I$(LIBNX)/include -I$(PORTLIBS_SWITCH2)/include -D__SWITCH2__
CFLAGS    += -g -O2 -Wall -ffunction-sections $(ARCH)
LDFLAGS   := -specs=$(LIBNX)/switch.specs $(ARCH) -L$(PORTLIBS_SWITCH2)/lib -L$(LIBNX)/lib

# libounce provides vi2MakeBasicPresentOptions; -lnx brings the rest of libnx.
LIBS      := -lounce -lnx

all: blend-test.nro blend-test-b0.nro blend-test-b1.nro blend-test-b2.nro blend-test-b3.nro

build:
	@mkdir -p build

build/main.o: source/main.c | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/main_b0.o: source/main.c | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -DBLEND_VALUE=0 -c $< -o $@

build/main_b1.o: source/main.c | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -DBLEND_VALUE=1 -c $< -o $@

build/main_b2.o: source/main.c | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -DBLEND_VALUE=2 -c $< -o $@

build/main_b3.o: source/main.c | build
	$(CC) -MMD -MP $(CPPFLAGS) $(CFLAGS) -DBLEND_VALUE=3 -c $< -o $@

build/blend-test.elf: build/main.o
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/blend-test-b0.elf: build/main_b0.o
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/blend-test-b1.elf: build/main_b1.o
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/blend-test-b2.elf: build/main_b2.o
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/blend-test-b3.elf: build/main_b3.o
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/blend-test.nacp:
	nacptool --create "Blend Test" "redtint-research" "0.1.0" build/blend-test.nacp

blend-test.nro: build/blend-test.elf build/blend-test.nacp
	elf2nro $< $@ --nacp=build/blend-test.nacp

blend-test-b0.nro: build/blend-test-b0.elf build/blend-test.nacp
	elf2nro $< $@ --nacp=build/blend-test.nacp

blend-test-b1.nro: build/blend-test-b1.elf build/blend-test.nacp
	elf2nro $< $@ --nacp=build/blend-test.nacp

blend-test-b2.nro: build/blend-test-b2.elf build/blend-test.nacp
	elf2nro $< $@ --nacp=build/blend-test.nacp

blend-test-b3.nro: build/blend-test-b3.elf build/blend-test.nacp
	elf2nro $< $@ --nacp=build/blend-test.nacp

clean:
	rm -rf build blend-test.nro blend-test-b0.nro blend-test-b1.nro blend-test-b2.nro blend-test-b3.nro

-include $(DEPS)
