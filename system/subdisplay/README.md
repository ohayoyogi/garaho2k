# kyf31-subdisplay

128×36 LD7032 monochrome OLED status daemon for KYF31 and KYF39. It is built as a static ARM/glibc executable with no runtime dependency on libdrm, font libraries, image codecs, or timezone databases, and runs in the initramfs namespace.

## Behavior

- **Display output**: discovers the DRM card whose `DRM_IOCTL_VERSION` name is `ld7032`, allocates an XRGB8888 dumb buffer, selects the fixed mode, and pushes updates with `DIRTYFB`. Disabling the CRTC powers down the panel. Falls back to fbdev (`ld7032drmfb`) with `FBIOBLANK`.
- **Rotation**: rotates the rendered frame by 180 degrees when `subdisplay-rotation=180` is set under `[display]` in `/usr/local/share/bananui/devices/<compatible>.ini` (overridable via `KYF31_DEVICE_INI` for tests).
- **Lid & side key**: reads `SW_LID` without grabbing input and re-queries after queued events (including `SYN_DROPPED`). Closing the lid shows the clock for 10 s; pressing the side key (`pm8941_resin`, `KEY_CAMERA`) shows it for 5 s, after which the panel turns off.
- **Clock & battery**: computes JST (`UTC+9`) independently of system timezone settings and reads battery capacity from the first present `Battery` power supply (`pm8916-bms-vm`). A `+` indicator is shown while a charger supply (`smb1357` on KYF31, `smb347-usb` on KYF39) reports `Charging`. `BANANUI_POWER_SUPPLY_DIR` overrides sysfs in tests.
- **Suspend on close**: `suspend-on-close` seconds after closing (configured under `[power]` in `shell.ini`; default 10, `0` disables), enters `s2idle` using `/sys/power/wakeup_count`. Suspend is inhibited while the USB gadget is configured, a `kyf31-pix*` camera process is running, a kernel wake lock is held, or `/run/kyf31-nosleep` exists. `KYF31_SHELL_INI` overrides the `shell.ini` path (regular files up to 64 KiB).
- **Lifecycle**: polls until the next wall-clock minute or lid/power-supply uevent, retrying missing devices once per second. Uses `flock` to prevent duplicate instances and turns off the panel on `SIGTERM`/`SIGINT`.

## Building and testing

```sh
./build.sh    # cross-builds out/kyf31-subdisplay via tools/scripts/mm_chroot.sh
./test.sh     # host tests with ASan/UBSan, mocked device ioctls, and PNG verification
```

To render a test frame to PNG without hardware access (`-1` battery means unavailable):

```sh
kyf31-subdisplay --dump frame.png [unix-time [battery-percent [charging-0-or-1]]]
```

## Limitations

- Wi-Fi status indicator and night dimming are not implemented.
- The kernel driver exposes no contrast or brightness property; grayscale is reduced to 1-bit monochrome.

## License

MIT. Linux UAPI headers in `include/` are taken from the Linux 7.3 source tree with their original license notices preserved (`__user` annotations stripped for userspace).
