# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# oamd -- the OAM of an EPON ONU (main.c has what it is).
#
# Same arrangement as igmp: diag owns the freestanding runtime (_start, the
# syscall wrappers, the output layer), omci owns the netlink transport, and
# only what is new lives here. The protocol files (pdu.c, disc.c, link.c,
# the organisation extensions of oui/, and the parse half of cfg.c) touch
# no syscall and are tested on the host (test/epon_*_test.sh, part of
# `make test-host`); this builds the daemon for the stick.

# The freestanding toolchain image, pinned by digest in toolchain/images.env
# and pulled on first use; DIAG_IMAGE overrides it (toolchain/image.sh).
TOP := $(CURDIR)/../..
-include $(TOP)/toolchain/images.env
include $(TOP)/src/harden.mk
DIAG_IMAGE ?= $(DIAG_IMAGE_PINNED)
IMAGE := $(DIAG_IMAGE)
CROSS := mips-linux-gnu-
BUILD := build
BIN   := $(BUILD)/oamd
DIAG  := ../diag
# The kernel side of the driver calls: oamd reads the same header.
UAPI  := ../../kernel/extra/drivers/net/ethernet/odi/uapi

ifeq ($(IN_CONTAINER),1)

CC    := $(CROSS)gcc
STRIP := $(CROSS)strip

CFLAGS := -std=c11 -Os -Wall -Wextra \
          -march=mips1 -mabi=32 -EB -msoft-float -G0 \
          -fno-pic -mno-abicalls -ffreestanding -fno-builtin $(HARDEN_CFLAGS) \
          -ffunction-sections -fdata-sections \
          -I. -I$(DIAG)/src -I$(UAPI)
LDFLAGS := -nostdlib -nostartfiles -static -Wl,-e,_start -Wl,--build-id=none \
           -Wl,--gc-sections $(HARDEN_LDFLAGS)

OBJS := $(BUILD)/start.o $(BUILD)/io.o $(BUILD)/pdu.o $(BUILD)/disc.o $(BUILD)/link.o \
        $(BUILD)/ctc.o $(BUILD)/util.o $(BUILD)/tk.o $(BUILD)/kt.o $(BUILD)/pmc.o $(BUILD)/dasan.o \
        $(BUILD)/gcom.o $(BUILD)/cortina.o \
        $(BUILD)/cfg.o $(BUILD)/drv.o $(BUILD)/status.o $(BUILD)/main.o

$(BIN): $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^
	$(HARDEN_CHECK) $@
	$(STRIP) $@

$(BUILD)/start.o: $(DIAG)/src/start.S | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/io.o: $(DIAG)/src/io.c $(DIAG)/src/io.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/pdu.o: pdu.c oam.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/disc.o: disc.c disc.h oam.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/link.o: link.c link.h disc.h oam.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

UTIL := oui/util.h oui/util_in.h link.h disc.h oam.h

$(BUILD)/ctc.o: oui/ctc.c oui/ctc.h $(UTIL) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/util.o: oui/util.c $(UTIL) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/tk.o: oui/tk.c oui/tk.h $(UTIL) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/kt.o: oui/kt.c oui/kt.h $(UTIL) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/pmc.o: oui/pmc.c oui/pmc.h $(UTIL) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/dasan.o: oui/dasan.c oui/dasan.h $(UTIL) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/gcom.o: oui/gcom.c oui/gcom.h link.h disc.h oam.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/cortina.o: oui/cortina.c oui/cortina.h oui/ctc.h $(UTIL) | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/cfg.o: cfg.c cfg.h $(DIAG)/src/sys.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/drv.o: drv.c drv.h oam.h $(UAPI)/epon.h ../omci/nl.h ../omci/redirect_guard.h ../omci/procparse.h $(DIAG)/src/sys.h $(DIAG)/src/io.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

OUI_H := oui/ctc.h oui/util.h oui/tk.h oui/kt.h oui/pmc.h oui/dasan.h oui/gcom.h oui/cortina.h

$(BUILD)/status.o: status.c status.h $(OUI_H) link.h disc.h oam.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/main.o: main.c drv.h cfg.h status.h $(OUI_H) link.h disc.h oam.h $(UAPI)/epon.h $(DIAG)/src/sys.h $(DIAG)/src/io.h | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

else

RUN := docker run --rm --user $$(id -u):$$(id -g) -e HOME=/tmp -v $(CURDIR)/../..:/src -w /src/src/epon $(IMAGE)

.PHONY: all image oamd test size clean
all: oamd

image:
	@DIAG_IMAGE='$(IMAGE)' $(TOP)/toolchain/image.sh diag >/dev/null

oamd: image
	$(RUN) make IN_CONTAINER=1 $(BIN)
	@ls -l $(BIN)

# The daemon needs the kernel side to do anything; what runs under qemu is
# that it starts, says what it is for, and refuses a store with no address.
test: image
	$(RUN) make IN_CONTAINER=1 $(BIN)
	@$(RUN) sh test.sh

size: oamd
	@$(RUN) sh -c 'ls -l $(BIN); $(CROSS)size $(BIN)'

clean:
	rm -rf $(BUILD)

endif
