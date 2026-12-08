PREFIX ?= /usr/local
TARGET ?= armv7-unknown-linux-gnueabihf
CARGO_TARGET_DIR ?= target

.PHONY: build install
build:
	CARGO_TARGET_DIR=$(CARGO_TARGET_DIR) cargo build --release --target $(TARGET)
install: build
	install -Dm755 $(CARGO_TARGET_DIR)/$(TARGET)/release/flashlite-player $(DESTDIR)$(PREFIX)/bin/flashlite-player
	install -Dm644 data/settings.d/flash.ini $(DESTDIR)$(PREFIX)/share/bananui/settings.d/flash.ini
	install -Dm755 flashlite-run $(DESTDIR)$(PREFIX)/bin/flashlite-run
	install -Dm644 org.bananui.FlashLitePlayer.desktop $(DESTDIR)$(PREFIX)/share/applications/org.bananui.FlashLitePlayer.desktop
	install -Dm755 mimeinfo-cache $(DESTDIR)$(PREFIX)/bin/mimeinfo-cache
	$(DESTDIR)$(PREFIX)/bin/mimeinfo-cache $(DESTDIR)$(PREFIX)/share/applications
