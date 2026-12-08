# Kyocera GRATINA 4G (KYF31)

Garaho2k のリファレンス実機ターゲットです。

## ハードウェア概要

- **SoC**: Qualcomm Snapdragon 210 (MSM8909, Cortex-A7 ×4, Adreno 304)
- **メモリ / ストレージ**: 1 GB RAM / 8 GB eMMC
- **メイン画面**: 3.4 インチ FWVGA (480×854, MIPI DSI)
- **サブ画面**: 0.9 インチ モノクロ有機 EL (`system/subdisplay`)
- **入力**: 十字キー + 決定 + 4 ソフトキー（F1〜F4）+ 通話/クリア/終話 + テンキー + サイドキー + 折りたたみホールセンサ
- **カメラ / チューナ**: OV8858 8MP (`boot/device-tools/kyf31-pixcam.c`, `patches/libcamera`) / FC8180 ワンセグ (`boot/device-tools/kyf31-isdbt`)

## ディレクトリ構成

- `config-pkg/`: Debian 設定パッケージ `kyf31-config` のソース（`rootfs/mk-kyf31-config.sh` が参照）
  - `etc/bananui/{shell,home,input-method}.ini`: ホーム画面・ソフトキー・かなマルチタップ設定
  - `80-bananui-touchpad-off.rules`: タッチクルーザー無効化ルール
- `feedbackd/kyocera,kyf31.json`: RGB 通知 LED・バイブレータ・効果音の feedbackd テーマ
- `udev/90-feedbackd.rules`: LED / 振動デバイスの権限設定

## ブートローダ・DTB 参照先（`versions.lock`）

- **DTB**: `qcom-msm8909-kyocera-kyf31.dtb`（`LINUX_KYF31_BRANCH` = `kyf31`）
- **lk2nd**: `LK2ND_KYF31_BRANCH` = `kyf31-ext4`（`/cache` ext4 からの `extlinux` 起動 + AVB1 署名スクリプト）
