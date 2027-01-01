# Qualcomm MSM8909 共通プラットフォーム

KYF31 / KYF39 で共通して使用する MSM8909 プラットフォーム設定を収録しています。

- ブートローダー（lk2nd）の導入・バックアップ・復元手順: [ブートローダー（lk2nd）の準備と復元（KYF31 / KYF39）](../../docs/guides/bootloader-msm8909.md)

## カーネル設定（`kernel.config`）

`kernel.config` は KYF31 / KYF39 共通のメインライン Linux 7.3 用 `.config` です。

### 手動ビルド例（`tools/scripts/mm_chroot.sh` 内）

```sh
cp /work/garaho2k/devices/msm8909/kernel.config /path/to/kernel-build/.config
make -C /path/to/linux O=/path/to/kernel-build ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- olddefconfig
make -C /path/to/linux O=/path/to/kernel-build ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- -j"$(nproc)" \
    zImage dtbs modules
```

> **注記:** 公開カーネルブランチ（`versions.lock` の `LINUX_KYF31_COMMIT`）には、純正バイナリ由来の OV8858 30fps レジスタテーブルおよびレンズシェーディングテーブルは含まれていません。
