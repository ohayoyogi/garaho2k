# Kyocera GRATINA 4G (KYF31)

garaho2k のリファレンス実機ターゲットです。

## ハードウェア概要

- **SoC**: Qualcomm Snapdragon 210 (MSM8909, Cortex-A7 ×4, Adreno 304)
- **メモリ / ストレージ**: 1 GB RAM / 8 GB eMMC
- **メイン画面**: 3.4 インチ FWVGA (480×854, MIPI DSI)
- **サブ画面**: 0.9 インチ モノクロ有機 EL (`system/subdisplay`)
- **入力**: 十字キー + 決定キー + 4 つのソフトキー（F1〜F4）+ 通話/クリア/終話 + テンキー + サイドキー + 折りたたみホールセンサ
- **カメラ / チューナ**: OV8858 8 MP（`boot/device-tools/kyf31-pixcam.c`, `patches/libcamera`） / FC8180 ワンセグ（`boot/device-tools/kyf31-isdbt`）

## ディレクトリ構成

- `config-pkg/etc/bananui/shell.ini`: ホーム画面・待ち受けのキー割り当て（刻印 F1〜F3 を使う）。設定パッケージ `kyf31-config` に入る
- `config-pkg/80-bananui-touchpad-off.rules`: キー面タッチを無効にする udev 規則。KYF39 にはキー面タッチが無いので、KYF31 だけに入る
- `camera.conf`: カメラのセンサ、モード、色の調整（`boot/initramfs/kyf31-camera-profile` が読む。initramfs の `/etc/kyf31-camera/kyf31.conf` に入る）

KYF39 と共通の設定は [`../common/`](../common/README.md) にあります。

## ブートローダ・DTB 参照先（`versions.lock`）

- **DTB**: `qcom-msm8909-kyocera-kyf31.dtb`（`LINUX_KYF31_BRANCH` = `kyf31`）
- **lk2nd**: `LK2ND_KYF31_BRANCH` = `kyf31-ext4`。使い方は [`../msm8909/LK2ND.md`](../msm8909/LK2ND.md)
