# libcamera Patch Series (garaho2k)

- **Upstream Repository**: https://git.libcamera.org/libcamera/libcamera.git
- **Base Tag / Commit**: `v0.8.0` (`df8e348d64b4932a0676256ed24f0da3ee9438bc`)
- **Replaces**: `libcamera-kyf31` (`kyf31-long-exposure`)

## Patches

1. `0001-ipa-softisp-Allow-exposures-up-to-the-longest-frame.patch`
   - Allow software ISP auto-exposure up to the maximum frame duration for low-light indoor capture on OV8858.
2. `0002-pipeline-simple-Add-a-hardware-ISP-mode-with-simple-.patch`
   - Add a simple 3A mode on top of the MSM8909 CAMSS VFE PIX hardware ISP path.

## Usage

```sh
./patches/libcamera/apply.sh /path/to/libcamera
```
