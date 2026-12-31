# Garaho2k top-level build & packaging entrypoint

SHELL := /bin/sh
OUT_DIR ?= $(CURDIR)/out

.PHONY: help ui ui-test debs device-config prepare-ruffle flashlite standby wroomd emulator emulator-deb kernel rootfs-init initramfs cache-payload boot-image install-image kedl lk2nd mesa micromidp libcamera rootfs check

help:
	@echo "Garaho2k build targets:"
	@echo "  make ui              - Build & install Meson UI/system components inside trixie armhf chroot"
	@echo "  make ui-test         - Build, run Meson unit tests, and install inside trixie armhf chroot"
	@echo "  make debs            - Build Debian packages (kyf31-config, libbananui, shell, apps) in trixie chroot"
	@echo "  make device-config   - Build kyf31-config_VERSION_all.deb on host (requires only dpkg-deb; DEVICE=kyf31|kyf39)"
	@echo "  make prepare-ruffle  - Clone/reset Ruffle base in ui/ruffle-player and apply patches/ruffle/*.patch"
	@echo "  make flashlite       - Cross-build ui/flashlite (Flash Lite player) via tools/scripts/rust_cross.sh"
	@echo "  make standby         - Generate original Flash Lite standby SWFs in ui/flashlite-standby"
	@echo "  make wroomd          - Build system/wroomd (Rust QMI/QMUX daemon) inside trixie armhf chroot"
	@echo "  make emulator        - Build UI stack + desktop emulator inside amd64 trixie chroot"
	@echo "  make emulator-deb    - Package the desktop emulator for Ubuntu 24.04 (out/debs/garaho2k-emulator_*.deb)"
	@echo "  make kernel          - Fetch the pinned kernel and build zImage, DTBs, modules (DEVICE=kyf31|kyf39)"
	@echo "  make rootfs-init     - Build boot/rootfs-init (busybox, device tools, LD7032 module; KBUILD=kernel build dir)"
	@echo "  make initramfs       - Assemble boot/initramfs-kyf31.cpio.gz from boot/rootfs-init"
	@echo "  make cache-payload   - boot/out/extlinux-DEVICE.tar.gz for /cache (after kernel and initramfs)"
	@echo "  make boot-image      - Kernel and initramfs for starting from RAM (fastboot boot), DEVICE=kyf31|kyf39"
	@echo "  make install-image   - boot/out/boot-install[-kyf39].img, the RAM image for scripts/first-install.py"
	@echo "  make kedl            - Fetch the pinned KEDL tool into tools/kedl"
	@echo "  make lk2nd           - Fetch the pinned lk2nd, build and AVB1-sign it (DEVICE=kyf31|kyf39)"
	@echo "  make mesa            - Optional: build the A304 Mesa for trying the GPU, install /usr/local/mesa-a304"
	@echo "  make micromidp       - Build micromidp (KDDIP, mss synth), install /opt/micromidp in the rootfs"
	@echo "  make libcamera       - Cross-build libcamera with patches/libcamera (boot/src/libcamera-armhf.tgz)"
	@echo "  make rootfs          - Build reproducible Debian trixie armhf rootfs tarball via mm_chroot.sh (DEVICE=kyf31|kyf39)"
	@echo "  make check           - Validate shell script syntax and device-config packaging on host"

ui:
	./scripts/build-ui.sh --trixie

ui-test:
	./scripts/build-ui.sh --trixie --test

debs:
	./scripts/build-debs.sh --trixie "$(OUT_DIR)/debs"

device-config:
	mkdir -p "$(OUT_DIR)/debs"
	DEVICE=$(DEVICE) sh ./rootfs/mk-kyf31-config.sh "$(OUT_DIR)/debs"

prepare-ruffle:
	sh ./patches/ruffle/prepare.sh

flashlite:
	@test -e ui/ruffle-player/.git || sh ./patches/ruffle/prepare.sh
	@sh ./patches/alsa/fetch.sh || echo 'alsa crate not downloaded: the cargo cache must have it' >&2
	./tools/scripts/rust_cross.sh 'make -C /work/garaho2k/ui/flashlite'

standby:
	$(MAKE) -C ui/flashlite-standby

wroomd:
	./tools/scripts/trixie_chroot.sh 'cd /work/garaho2k/system/wroomd && cargo build --release'

emulator:
	./scripts/build-ui.sh --amd64
	./tools/scripts/amd64_chroot.sh 'cd /work/garaho2k/emulator && meson setup --reconfigure _build-amd64 . --prefix=/usr/local 2>/dev/null || meson setup _build-amd64 . --prefix=/usr/local && ninja -C _build-amd64 && ninja -C _build-amd64 install'

emulator-deb:
	./scripts/build-emulator-deb.sh

DEVICE ?= kyf31

kernel:
	./boot/build-kernel.sh $(DEVICE)

cache-payload:
	$(if $(KBUILD),KBUILD=$(KBUILD) )./boot/mk-cache-payload.sh $(DEVICE)

boot-image:
	./tools/scripts/mm_chroot.sh '/work/garaho2k/boot/mk-boot.sh $(DEVICE)'

install-image:
	./tools/scripts/mm_chroot.sh 'INSTALL=1 /work/garaho2k/boot/mk-boot.sh $(DEVICE)'

kedl:
	./scripts/fetch-pinned.sh kedl tools/kedl

lk2nd:
	./boot/build-lk2nd.sh $(DEVICE)

mesa:
	./patches/mesa/build.sh

micromidp:
	./scripts/build-micromidp.sh

libcamera:
	./tools/scripts/mm_chroot.sh '/work/garaho2k/boot/build-libcamera.sh'

rootfs-init:
	sh ./boot/fetch-busybox.sh
	./tools/scripts/mm_chroot.sh '$(if $(KBUILD),KBUILD=$(KBUILD) )/work/garaho2k/boot/mk-rootfs-init.sh'

initramfs:
	$(if $(KBUILD),KBUILD=$(KBUILD) )./boot/mk-initramfs.sh

rootfs:
	mkdir -p "$(OUT_DIR)"
	./tools/scripts/mm_chroot.sh --root 'DEVICE=$(DEVICE) $(if $(BUILD_TREE),BUILD_TREE=1 )/work/garaho2k/rootfs/mk-rootfs.sh /work/garaho2k/out/rootfs-trixie-armhf.tar'

check:
	@echo "Checking shell scripts..."
	@bad=0; \
	for s in $$(git ls-files '*.sh' boot/initramfs boot/device-tools 2>/dev/null); do \
		first=$$(head -n 1 "$$s"); \
		case "$$first" in \
			'#!'*python3*) python3 -c 'import ast, sys; ast.parse(open(sys.argv[1]).read())' "$$s" ;; \
			'#!'*bash*) bash -n "$$s" ;; \
			'#!'*sh*) sh -n "$$s" ;; \
			*) case "$$s" in *.sh) sh -n "$$s" ;; esac ;; \
		esac || { echo "syntax error: $$s" >&2; bad=1; }; \
	done; \
	exit $$bad
	@echo "Testing kyf31-config .deb build..."
	@tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; sh ./rootfs/mk-kyf31-config.sh "$$tmp" >/dev/null && test -f "$$tmp"/kyf31-config_*_all.deb
	@echo "Testing the rules for packages for PCs..."
	@python3 scripts/test-deb-footprint.py 2>&1 | tail -n 1 | grep -qx OK
	@echo "Testing the first installation's checks..."
	@python3 boot/tests/test-first-install.py 2>&1 | tail -n 1 | grep -qx OK
	@echo "All host checks passed."
