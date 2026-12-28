# ALSA time64 patch for Flash Lite

- Upstream: [alsa-rs](https://github.com/diwic/alsa-rs), crates.io `alsa` 0.9.1
- Archive SHA-256: `ed7572b7ba83a31e20d1b48970ee402d2e3e0537dcfe0a3ff4d6eb7508617d43`
- License: Apache-2.0 OR MIT. The archive includes both `LICENSE-APACHE` and `LICENSE-MIT`.

1. `0001-armhf-time64.patch` — With `G2K_ALSA_TIME64=1` on
   `armv7-unknown-linux-gnueabihf`, align PCM status storage and receive all
   three PCM status timespecs in the layout used by trixie libasound2t64.
   The public getters still return libc::timespec, with its time32 range.
   This patch does not change the raw alsa-sys API or kernel mmap/ioctl layouts.
   It also allows upstream's own style lints (`mismatched_lifetime_syntaxes`,
   `unused_parens`, `dead_code`) in `src/lib.rs`, since Cargo does not cap
   lints for path dependencies.

Run `./patches/alsa/prepare.sh` from the repository root. It verifies and
extracts the cached archive, applies the patch and checks any existing tree
for changes. To use a different registry cache, pass the path to the original
`alsa-0.9.1.crate` as its only argument. The resulting `src/alsa-0.9.1` is
ignored by git and selected by `ui/flashlite/Cargo.toml`. Move it aside to
regenerate it after changing the patch. Without a cached archive, as in a new
workspace, it uses the one `fetch.sh` downloads to `dl/`. `make flashlite` runs
`fetch.sh` on the host first, as the build chroot has no curl.
