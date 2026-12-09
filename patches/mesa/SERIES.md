# Mesa Patch Series for Qualcomm Adreno 304 (Garaho2k)

- **Upstream Repository**: https://gitlab.freedesktop.org/mesa/mesa.git
- **Base Tag / Commit**: `mesa-25.0.7` (`742a20f48c59e8649533c84c4d49dd95b403f5da`)
- **Source**: `mesa-kyf31` branch `a304-constwfi` (linear on top of the base; the other
  `a304-*` branches are its ancestors). This is the series the phone runs as
  `/usr/local/mesa-a304`.

Apply all patches in order. They depend on each other: 0008 rewrites the per-draw viewport
re-emit that 0002 added.

1. `0001-freedreno-add-Adreno-304-device-identification.patch` (`kyf31-a304`)
   - Identify Qualcomm Adreno 304 (MSM8909) in freedreno (a3xx).
2. `0002-freedreno-a3xx-re-emit-viewport-for-every-draw-on-A3.patch` (`a304-ruffle-hang`)
   - First workaround for the SoC reset in GMEM batches with hw binning (WFI + viewport per
     draw). Superseded by 0008, which keeps the viewport emit only when it is dirty.
3. `0003-freedreno-a3xx-use-GMEM-for-depth-and-stencil-batche.patch`
   - Use GMEM for batches with depth/stencil on A304.
4. `0004-freedreno-a3xx-try-cache-mode-for-long-A304-shaders.patch`
   - Run long shaders in CACHE mode.
5. `0005-freedreno-ir3-use-compiler-NIR-options-in-GLSL-comma.patch`
   - ir3 standalone compiler: use the compiler's NIR options.
6. `0006-freedreno-a3xx-match-A304-shader-placement.patch` (`a304-place`)
   - Place VS/FS in the A304 instruction memory the way the Qualcomm driver does.
7. `0007-freedreno-a3xx-keep-a-full-size-A304-FS-out-of-BUFFE.patch`
   - Keep a full-size FS out of BUFFER mode.
8. `0008-freedreno-a3xx-wait-for-idle-before-indirect-constan.patch` (`a304-constwfi`)
   - Wait for idle before indirect (UBO) constant loads on A304. This is the fix for the SoC
     reset; it replaces the per-draw WFI of 0002.

Device results with the full series (dEQP, phone): GLES2 17133 cases, 23 fail, 1 hang;
GLES3 44472 cases, 1362 fail, 0 hangs; no SoC reset.

## Usage

```sh
./patches/mesa/apply.sh /path/to/mesa          # clone if missing, then git am the series
./patches/mesa/apply.sh --check /path/to/mesa  # apply in a scratch worktree only
```
