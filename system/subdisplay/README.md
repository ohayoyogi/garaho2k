# kyf31-subdisplay

128×36 LD7032 OLED status daemon. Static ARM/glibc executable; no libdrm,
font, image codec or timezone database required. Run in the initramfs namespace.

- Discover DRM cards using `DRM_IOCTL_VERSION` name `ld7032`, create an
  XRGB8888 dumb buffer, select the fixed mode, notify changes with DIRTYFB.
  CRTC disable powers down the panel. Fallback discovers fbdev by
  `ld7032drmfb`, validates layout and uses FBIOBLANK.
- Discover SW_LID without grabbing input, query its initial/current state;
  unknown lid means blank. Requery after queued events, including SYN_DROPPED.
- UTC epoch plus 9 hours gives JST independently of local timezone settings.
  Battery capacity is from the first present power supply of type Battery
  (pm8916-bms-vm); `+` means a supply reports Charging (the charger: smb1357,
  on the KYF39 smb347-usb). `BANANUI_POWER_SUPPLY_DIR` replaces the class in tests.
- Poll until the next wall-clock minute or lid/power-supply uevent. No frame
  updates while open. Missing display/lid is retried once per second.
- Closing shows the clock for 10 s, the side key (`pm8941_resin`, KEY_CAMERA)
  for 5 s; then the panel goes off. `suspend-on-close` seconds after closing
  (bananui `shell.ini`, `[power]`, default 10, 0 for never), the phone enters s2idle through the
  `/sys/power/wakeup_count` handshake. It stays awake while the USB gadget is
  configured (a PC is attached), a `kyf31-pix*` camera process runs, a kernel
  wake lock is held, or `/run/kyf31-nosleep` exists.
- Turn the picture by 180 degrees when the phone's profile
  (`/usr/local/share/bananui/devices/<compatible>.ini`) says `subdisplay-rotation=180` in
  `[display]`. Read once at the start; `KYF31_DEVICE_INI` replaces the path in tests.
- Try the `shell.ini` path in `KYF31_SHELL_INI` before the usual user and
  system paths. Each candidate must be a regular file of at most 64 KiB.
- SIGTERM/SIGINT disable display and release buffers. flock prevents duplicate
  instances in the same `/run` namespace. Foreground process, caller supervises.

Build: `./build.sh` (calls the approved mm_chroot wrapper).
Host tests: `./test.sh` (ASan/UBSan, mocked device ioctls, PNG decoder checks).
Artifact: `out/kyf31-subdisplay` (at the top of the repository).

`kyf31-subdisplay --dump frame.png [unix-time [battery-percent [charging-0-or-1]]]`
works without any device access. `-1` battery means unavailable.

Headers in include/ are Linux UAPI headers from the workspace's Linux 7.3
source, preserving their license notices. `__user` annotations were removed
from drm.h as for userspace header installation; the daemon itself is MIT.

Hardware operation is not verified. WiFi and night dimming are not implemented.
Current driver has no contrast/brightness property; grayscale reduces to one bit.
See the Japanese report for deployment and launcher integration.
