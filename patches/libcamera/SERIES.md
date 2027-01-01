# libcamera Patch Series

- **Upstream Repository**: https://git.libcamera.org/libcamera/libcamera.git
- **Base Tag / Commit**: `v0.8.0` (`df8e348d64b4932a0676256ed24f0da3ee9438bc`)

## Patches

1. `0001-ipa-softisp-Allow-exposures-up-to-the-longest-frame.patch`
   - Allows software ISP auto-exposure up to the maximum frame duration for low-light indoor capture.
2. `0002-pipeline-simple-Add-a-hardware-ISP-mode-with-simple-.patch`
   - Adds a simple 3A mode on top of the MSM8909 CAMSS VFE PIX hardware ISP path.

## Usage

```sh
./patches/libcamera/apply.sh /path/to/libcamera
```

`boot/build-libcamera.sh` applies this series automatically.
