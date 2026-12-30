# SPDX-License-Identifier: MIT OR Apache-2.0
PREFIX ?= /usr/local
TARGET ?= armv7-unknown-linux-gnueabihf
CARGO_TARGET_DIR ?= target

# Outside rust_cross.sh, select time64 only for a matching Debian sysroot.
ifneq ($(wildcard $(PKG_CONFIG_SYSROOT_DIR)/var/lib/dpkg/info/libasound2t64:armhf.list),)
export G2K_ALSA_TIME64 ?= 1
endif

.PHONY: build install
build:
	../../patches/alsa/prepare.sh
	CARGO_TARGET_DIR=$(CARGO_TARGET_DIR) cargo build --locked --release --target $(TARGET)
install: build
	install -Dm755 $(CARGO_TARGET_DIR)/$(TARGET)/release/flashlite-player $(DESTDIR)$(PREFIX)/bin/flashlite-player
	install -Dm644 data/settings.d/flash.ini $(DESTDIR)$(PREFIX)/share/bananui/settings.d/flash.ini
	install -Dm755 flashlite-run $(DESTDIR)$(PREFIX)/bin/flashlite-run
	install -Dm644 org.bananui.FlashLitePlayer.desktop $(DESTDIR)$(PREFIX)/share/applications/org.bananui.FlashLitePlayer.desktop
	install -Dm755 mimeinfo-cache $(DESTDIR)$(PREFIX)/bin/mimeinfo-cache
	$(DESTDIR)$(PREFIX)/bin/mimeinfo-cache $(DESTDIR)$(PREFIX)/share/applications
