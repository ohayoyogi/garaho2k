# ALSA time64 Patch for Flash Lite

- **Upstream**: [alsa-rs](https://github.com/diwic/alsa-rs), crates.io `alsa` 0.9.1
- **Archive SHA-256**: `ed7572b7ba83a31e20d1b48970ee402d2e3e0537dcfe0a3ff4d6eb7508617d43`
- **License**: Apache-2.0 OR MIT (both `LICENSE-APACHE` and `LICENSE-MIT` are included in the crate archive)

## Patches

1. `0001-armhf-time64.patch`
   - When `G2K_ALSA_TIME64=1` on `armv7-unknown-linux-gnueabihf`, aligns PCM status storage and reads all three PCM status timespecs using the 64-bit time layout expected by Debian `trixie` `libasound2t64`.
   - Public getters continue returning `libc::timespec`; raw `alsa-sys` APIs and kernel mmap/ioctl layouts are unchanged.
   - Allows upstream style lints (`mismatched_lifetime_syntaxes`, `unused_parens`, `dead_code`) in `src/lib.rs`, because Cargo does not cap lints for path dependencies.

## Usage

Run from the repository root:

```sh
./patches/alsa/prepare.sh [path/to/alsa-0.9.1.crate]
```

`prepare.sh` verifies and extracts the crate archive into `patches/alsa/src/alsa-0.9.1` (gitignored and referenced by `ui/flashlite/Cargo.toml`) and applies the patch. If no cached crate path is given, it uses the archive downloaded to `patches/alsa/dl/` by `./patches/alsa/fetch.sh` (which `make flashlite` runs on the host before entering the build chroot). Remove `patches/alsa/src/alsa-0.9.1` to regenerate after updating the patch.
