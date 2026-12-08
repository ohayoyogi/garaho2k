# Mesa Patch Series for Qualcomm Adreno 304 (Garaho2k)

- **Upstream Repository**: https://gitlab.freedesktop.org/mesa/mesa.git
- **Base Tag / Commit**: `mesa-25.0.7` (`742a20f48c59e8649533c84c4d49dd95b403f5da`)
- **Replaces**: `mesa-kyf31` (`kyf31-a304`, `a304-ruffle-hang`, `a304-constwfi`)

## Core Deployed Patches (applied by default)

1. `0001-freedreno-add-Adreno-304-device-identification.patch` (`kyf31-a304`)
   - Identify Qualcomm Adreno 304 (MSM8909) in Freedreno (`a3xx`).
2. `0002-freedreno-a3xx-re-emit-viewport-for-every-draw-on-A3.patch` (`a304-ruffle-hang`)
   - Re-emit viewport state per draw on A304 to prevent GPU command-stream hangs.

## Experimental Shader / GMEM Investigation Patches (`experimental/`)

Optional patches from the `a304-constwfi` investigation branch (`--experimental`):

3. `experimental/0003-freedreno-a3xx-use-GMEM-for-depth-and-stencil-batche.patch`
4. `experimental/0004-freedreno-a3xx-try-cache-mode-for-long-A304-shaders.patch`
5. `experimental/0005-freedreno-ir3-use-compiler-NIR-options-in-GLSL-comma.patch`
6. `experimental/0006-freedreno-a3xx-match-A304-shader-placement.patch`
7. `experimental/0007-freedreno-a3xx-keep-a-full-size-A304-FS-out-of-BUFFE.patch`
8. `experimental/0008-freedreno-a3xx-wait-for-idle-before-indirect-constan.patch`

## Usage

```sh
./patches/mesa/apply.sh /path/to/mesa
./patches/mesa/apply.sh --experimental /path/to/mesa
```
