# Garaho2k top-level build & packaging entrypoint

SHELL := /bin/sh
OUT_DIR ?= $(CURDIR)/out

.PHONY: help ui ui-test debs device-config prepare-ruffle flashlite standby wroomd emulator rootfs-init initramfs rootfs check

help:
	@echo "Garaho2k build targets:"
	@echo "  make ui              - Build & install Meson UI/system components inside trixie armhf chroot"
	@echo "  make ui-test         - Build, run Meson unit tests, and install inside trixie armhf chroot"
	@echo "  make debs            - Build Debian packages (kyf31-config, libbananui, shell, apps) in trixie chroot"
	@echo "  make device-config   - Build kyf31-config_1.0_all.deb on host (requires only dpkg-deb)"
	@echo "  make prepare-ruffle  - Clone/reset Ruffle base in ui/ruffle-player and apply patches/ruffle/*.patch"
	@echo "  make flashlite       - Cross-build ui/flashlite (Flash Lite player) via tools/scripts/rust_cross.sh"
	@echo "  make standby         - Generate original Flash Lite standby SWFs in ui/flashlite-standby"
	@echo "  make wroomd          - Build system/wroomd (Rust QMI/QMUX daemon) inside trixie armhf chroot"
	@echo "  make emulator        - Build UI stack + desktop emulator inside amd64 trixie chroot"
	@echo "  make rootfs-init     - Build boot/rootfs-init (busybox, device tools, LD7032 module; KBUILD=kernel build dir)"
	@echo "  make initramfs       - Assemble boot/initramfs-kyf31.cpio.gz from boot/rootfs-init"
	@echo "  make rootfs          - Build reproducible Debian trixie armhf rootfs tarball via mm_chroot.sh"
	@echo "  make check           - Validate shell script syntax and device-config packaging on host"

ui:
	./scripts/build-ui.sh --trixie

ui-test:
	./scripts/build-ui.sh --trixie --test

debs:
	./scripts/build-debs.sh --trixie "$(OUT_DIR)/debs"

device-config:
	mkdir -p "$(OUT_DIR)/debs"
	sh ./rootfs/mk-kyf31-config.sh "$(OUT_DIR)/debs"

prepare-ruffle:
	sh ./patches/ruffle/prepare.sh

flashlite:
	@test -e ui/ruffle-player/.git || sh ./patches/ruffle/prepare.sh
	./tools/scripts/rust_cross.sh 'cd /work/garaho2k/ui/flashlite && cargo build --release --target armv7-unknown-linux-gnueabihf'

standby:
	$(MAKE) -C ui/flashlite-standby

wroomd:
	./tools/scripts/trixie_chroot.sh 'cd /work/garaho2k/system/wroomd && cargo build --release'

emulator:
	./scripts/build-ui.sh --amd64
	./tools/scripts/amd64_chroot.sh 'cd /work/garaho2k/emulator && meson setup --reconfigure _build-amd64 . --prefix=/usr/local 2>/dev/null || meson setup _build-amd64 . --prefix=/usr/local && ninja -C _build-amd64 && ninja -C _build-amd64 install'

rootfs-init:
	sh ./boot/fetch-busybox.sh
	./tools/scripts/mm_chroot.sh '$(if $(KBUILD),KBUILD=$(KBUILD) )/work/garaho2k/boot/mk-rootfs-init.sh'

initramfs:
	$(if $(KBUILD),KBUILD=$(KBUILD) )./boot/mk-initramfs.sh

rootfs:
	mkdir -p "$(OUT_DIR)"
	./tools/scripts/mm_chroot.sh --root '/work/garaho2k/rootfs/mk-rootfs.sh /work/garaho2k/out/rootfs-trixie-armhf.tar'

check:
	@echo "Checking shell scripts..."
	@find boot patches rootfs scripts tools/scripts -type f -name '*.sh' | sort | while read -r s; do \
		first=$$(head -n 1 "$$s"); \
		case "$$first" in \
			*bash*) bash -n "$$s" ;; \
			*) sh -n "$$s" ;; \
		esac; \
	done
	@for s in boot/initramfs/init boot/initramfs/kyf31-*; do \
		[ -f "$$s" ] || continue; \
		first=$$(head -n 1 "$$s"); \
		case "$$first" in \
			*python3*) python3 -m py_compile "$$s" ;; \
			*bash*) bash -n "$$s" ;; \
			*sh*) sh -n "$$s" ;; \
		esac; \
	done
	@echo "Testing kyf31-config .deb build..."
	@tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; sh ./rootfs/mk-kyf31-config.sh "$$tmp" >/dev/null && test -f "$$tmp"/kyf31-config_*_all.deb
	@echo "All host checks passed."
