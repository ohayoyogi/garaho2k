# Ruffle Flash Lite Patch Series (Garaho2k)

- **Upstream Repository**: https://github.com/ruffle-rs/ruffle.git
- **Base Commit**: `ba256098319cc30ca524d0af6188022c3301b8b1`
- **Expected Patched Tree SHA**: `27d7128d48ff1292e49a9c69cde14d03bbaec2f0`
- **Replaces**: `ruffle-kyf31` (`phone-keycodes`)

`ui/flashlite/Cargo.toml` imports `ruffle_core` and `ruffle_render*` from `../ruffle-player`
(`ui/ruffle-player`, gitignored in `garaho2k`). Running `./patches/ruffle/prepare.sh`
prepares `ui/ruffle-player` with this patch series starting at the upstream base.

## Patches (0001–0020)

1. `0001-exporter-add-a-headless-frame-rate-benchmark-example.patch`
2. `0002-Expose-current-offscreen-texture-for-frontend-readba.patch`
3. `0003-Recognize-Flash-Lite-FSCommand2-action.patch`
4. `0004-Add-experimental-Flash-Lite-provider-and-profile.patch`
5. `0005-Scope-Flash-Lite-AVM1-globals-to-the-profile.patch`
6. `0006-Route-Flash-Lite-device-sounds-to-the-host.patch`
7. `0007-Add-Flash-Lite-phone-keys-and-directional-focus.patch`
8. `0008-Add-a-Flash-Lite-corpus-observation-example.patch`
9. `0009-swf-Optional-Shift_JIS-for-SWF-5-and-older-strings.patch`
10. `0010-render-Add-a-tiny-skia-CPU-backend.patch`
11. `0011-render-tinyskia-Redraw-only-what-changed.patch`
12. `0012-tinyskia-export-IRect-so-callers-can-read-the-damage.patch`
13. `0013-core-Let-the-embedder-set-what-getTimer-reports.patch`
14. `0014-core-Add-device-fonts-laid-out-like-phone-bitmap-fon.patch`
15. `0015-Support-handset-symbol-key-codes.patch`
16. `0016-Keep-Adobe-s-56-51-for-handset-star-and-pound-by-def.patch`
17. `0017-audio-Seek-PCM-using-the-encoded-sample-width.patch` — Fix 8-bit PCM seeks and test 8/16-bit mono/stereo offsets.
18. `0018-audio-Support-output-streams-that-open-on-demand.patch` — Keep the mixer across PCM reconfiguration and omit the clock for closed or suppressed timeline audio.
19. `0019-audio-Complete-sounds-on-the-null-backend.patch` — Complete discarded sounds even with audio disabled and skip silent timeline tracks.
20. `0020-audio-Remember-suppression-between-movie-frames.patch` — Track the host generation per movie clip so a mute between frames cannot restart a stream.

## Optional Patch (`optional/`)

- `optional/0001-wgpu-No-multisampling-on-freedreno-a3xx.patch`: Disables MSAA on Freedreno `a3xx` when experimenting with `wgpu` GL rendering (`ui/flashlite` uses `tiny-skia` CPU rendering on device).

## Usage

```sh
./patches/ruffle/prepare.sh
```
