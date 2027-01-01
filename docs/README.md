# garaho2k ドキュメント

garaho2k のドキュメント一覧です。目的に合わせて参照してください。

## 導入・運用ガイド

- [初回インストール手順](guides/install.md) — KYF31 / KYF39 へ garaho2k を初めて導入する手順
- [ブートローダー（lk2nd）の準備と復元（KYF31 / KYF39）](guides/bootloader-msm8909.md) — eMMC のバックアップ、lk2nd の書き込み、fastboot 待機、純正 Android への復元
- [復元とアンインストール手順](guides/restore.md) — カーネルのロールバック、garaho2k の削除、純正 Android への復元
- [PC エミュレータの使い方](../emulator/README.md) — 携帯電話なしで動作確認できるデスクトップエミュレータの詳細（英語）

## 設計・仕様

- [アーキテクチャ概要](architecture/overview.md) — ハードウェア制約、起動チェーン、カーネル・UI・通信・レトロアプリ実行環境の全体設計
- [ブートローダー要件仕様](architecture/bootloader-spec.md) — 他機種対応や別ブートローダー採用時に garaho2k が要求する条件
- [リポジトリ構成](architecture/repository-layout.md) — ディレクトリ一覧、upstream パッチ列、外部リポジトリの固定方針

## ビルド・開発・リリース

- [ビルド・デプロイ・検証ガイド](development/build-and-deploy.md) — コンポーネント別ビルド、一括ビルド、端末の通常更新、ログ設定、セッション切り替え
- [デスクトップ向けパッケージング方針](development/packaging.md) — PC 向け deb パッケージの設計原則と自動チェック
- [リリース手順](development/releasing.md) — バージョン更新、検証、GitHub Release の公開手順

## 機種・主要コンポーネント別ドキュメント

- 機種設定: [共通設定](../devices/common/README.md) / [MSM8909](../devices/msm8909/README.md) / [KYF31](../devices/kyocera-kyf31/README.md) / [KYF39](../devices/kyocera-kyf39/README.md)
- ルートファイルシステム・起動: [rootfs 構築](../rootfs/README.md) / [USB MTP](../boot/initramfs/MTP.md) / [ワンセグチューナー](../boot/device-tools/kyf31-isdbt/README.md)
- システムデーモン: [callaudio](../system/callaudio/README.md) / [subdisplay](../system/subdisplay/README.md) / [sysd](../system/sysd/README.md) / [wroomd](../system/wroomd/README.md)
- UI・アプリ: [libbananui](../ui/libbananui/README.md)（[デバイスプロファイル](../ui/libbananui/docs/device-profile.md)） / [shell](../ui/shell/README.md)（[待ち受け・通知](../ui/shell/docs/standby.md)） / [apps](../ui/apps/README.md)（[J2ME](../ui/apps/docs/J2ME.md)） / [browser](../ui/browser/README.ja.md) / [flashlite](../ui/flashlite/README.md) / [flashlite-standby](../ui/flashlite-standby/README.md)
- パッチ: [feedbackd 設計](../patches/feedbackd/DESIGN.md) / [labwc](../patches/labwc/README.md) / [ruffle](../patches/ruffle/SERIES.md) / [mesa](../patches/mesa/SERIES.md) / [libcamera](../patches/libcamera/SERIES.md) / [alsa](../patches/alsa/SERIES.md)

## リリース・ライセンス

- [変更履歴](../CHANGELOG.md)
- [0.1.1 リリースノート](releases/0.1.1.md)
- [0.1.0 リリースノート](releases/0.1.0.md)
- [コンポーネント別ライセンス一覧](../LICENSES.md)
