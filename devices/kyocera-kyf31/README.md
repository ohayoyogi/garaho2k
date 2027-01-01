# 京セラ GRATINA 4G (KYF31)

KYF31 向けの機種固有設定を収録しています。KYF39 との共通設定は [`../common/`](../common/README.md) にあります。

## ハードウェア概要

- **SoC**: Qualcomm Snapdragon 210 (MSM8909、Cortex-A7 ×4、Adreno 304)
- **メモリ / ストレージ**: 1 GB RAM / 8 GB eMMC
- **メイン画面**: 3.4 インチ FWVGA (480×854、MIPI DSI)
- **サブ画面**: 0.9 インチ モノクロ有機 EL (`LD7032`、`system/subdisplay`)
- **入力**: 十字キー、決定キー、4 ソフトキー（F1〜F4）、通話/クリア/終話、テンキー、ワンタッチキー 3 つ（刻印 F1〜F3、`KEY_F5`〜`KEY_F7`）、サイドキー、キー面タッチパッド、折りたたみホールセンサ
- **カメラ / チューナ**: OV8858 8 MP（`boot/device-tools/kyf31-pixcam.c`、`patches/libcamera`） / FC8180 ワンセグ（`boot/device-tools/kyf31-isdbt`）

## ディレクトリ構成

| パス | 内容 |
|---|---|
| `config-pkg/etc/bananui/shell.ini` | ホーム画面・待ち受けのキー割り当て（刻印 F1〜F3 を含む）。設定パッケージ `kyf31-config` に収録 |
| `config-pkg/80-bananui-touchpad-off.rules` | キー面タッチパッドを無効化する udev 規則（KYF31 専用） |
| `camera.conf` | カメラのセンサ・モード・色調整プロファイル（initramfs の `/etc/kyf31-camera/kyf31.conf` に配置され、`boot/initramfs/kyf31-camera-profile` が読み込み） |

## 外部リポジトリ参照（`versions.lock`）

- **DTB**: `qcom-msm8909-kyocera-kyf31.dtb`（`LINUX_KYF31_BRANCH` = `kyf31`）
- **ブートローダー（lk2nd）**: `LK2ND_KYF31_BRANCH` = `kyf31-ext4`（手順は [ブートローダー（lk2nd）の準備と復元](../../docs/guides/bootloader-msm8909.md) を参照）
