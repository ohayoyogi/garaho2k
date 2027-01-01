# Mesa Patch Series for Qualcomm Adreno 304

- **Upstream Repository**: https://gitlab.freedesktop.org/mesa/mesa.git
- **Base Tag / Commit**: `mesa-25.0.7` (`742a20f48c59e8649533c84c4d49dd95b403f5da`)

Apply all patches in order (patch `0008` supersedes the per-draw viewport re-emit introduced in `0002`).

## Patches

1. `0001-freedreno-add-Adreno-304-device-identification.patch` — Identify Qualcomm Adreno 304 (MSM8909) in freedreno (`a3xx`).
2. `0002-freedreno-a3xx-re-emit-viewport-for-every-draw-on-A3.patch` — Initial GMEM hardware-binning workaround (WFI + viewport per draw; superseded by `0008`, which emits the viewport only when dirty).
3. `0003-freedreno-a3xx-use-GMEM-for-depth-and-stencil-batche.patch` — Use GMEM for batches with depth/stencil on A304.
4. `0004-freedreno-a3xx-try-cache-mode-for-long-A304-shaders.patch` — Run long shaders in CACHE mode.
5. `0005-freedreno-ir3-use-compiler-NIR-options-in-GLSL-comma.patch` — Use compiler NIR options in the standalone `ir3` compiler.
6. `0006-freedreno-a3xx-match-A304-shader-placement.patch` — Match Qualcomm's VS/FS instruction memory placement on A304.
7. `0007-freedreno-a3xx-keep-a-full-size-A304-FS-out-of-BUFFE.patch` — Keep full-size fragment shaders out of BUFFER mode on A304.
8. `0008-freedreno-a3xx-wait-for-idle-before-indirect-constan.patch` — Wait for idle before indirect (UBO) constant loads on A304 to prevent SoC resets, replacing the per-draw WFI from `0002`.

## Usage

```sh
./patches/mesa/apply.sh /path/to/mesa          # clone if missing and apply the series with git am
./patches/mesa/apply.sh --check /path/to/mesa  # test-apply in a temporary worktree only
```
