# Qualcomm MSM8909 Common Platform

## `kernel.config`

`kernel.config` は KYF31 実機稼働カーネル（Linux 7.3 ベース、`#99`）の `.config` です。
従来の再現手順（`docs/REPRODUCE-KYF31.md` §7-2）で未収録だったカーネル設定を本リポジトリに含めています。

### ビルド手順（`tools/scripts/mm_chroot.sh` 内）

```sh
cp /work/garaho2k/devices/msm8909/kernel.config /path/to/kernel-build/.config
make -C /path/to/linux O=/path/to/kernel-build ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- olddefconfig
make -C /path/to/linux O=/path/to/kernel-build ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- -j"$(nproc)" \
    zImage dtbs modules
```

> **注記**: 公開カーネルブランチ（`versions.lock` の `LINUX_KYF31_COMMIT`）には、京セラ純正バイナリ由来の OV8858 30fps レジスタテーブルおよびレンズシェーディング表は含まれません。
