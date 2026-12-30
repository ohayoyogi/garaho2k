# SPDX-License-Identifier: MIT OR Apache-2.0
.DEFAULT_GOAL := all

ifndef MSS_DIR
$(error Set MSS_DIR to the micro-smaf-synth source directory)
endif

include $(MSS_DIR)/mss.mk

CFLAGS ?= -O2
OUTPUT ?= devsound2wav
MSS_HEADERS := $(wildcard $(MSS_DIR)/src/*.h $(MSS_DIR)/src/*.inc $(MSS_INCLUDE_DIR)/mss/*.h)

.PHONY: all
all: $(OUTPUT)

$(OUTPUT): $(MSS_DIR)/tools/mss2wav.c $(MSS_DIR)/mss.mk $(MSS_SOURCES) $(MSS_HEADERS) Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(MSS_CFLAGS) -I"$(MSS_INCLUDE_DIR)" $(LDFLAGS) -o "$@" $< $(MSS_SOURCES) $(LDLIBS)
