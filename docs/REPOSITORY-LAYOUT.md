# リポジトリ構成と管理方針

本書は **garaho2k** モノレポのディレクトリ構成、パッチ列管理、外部リポジトリの固定方針をまとめます。ライセンスの詳しい一覧は [`LICENSES.md`](../LICENSES.md) にあります。

---

## 1. モノレポ内コンポーネント一覧

| パス | 役割 | ライセンス |
|---|---|---|
| `boot/` | `initramfs` スクリプト、ブートイメージ作成、モデム・音声・カメラ・ワンセグなどの端末側補助ツール | MIT（`LICENSES.md` の例外を除く） |
| `rootfs/` | `mmdebstrap` による Debian 13 `trixie` `armhf` rootfs 再現レシピと設定パッケージ生成スクリプト | MIT |
| `devices/` | 両機種で使う設定 (`common/`)、SoC 共通のカーネル設定とブートローダーの文書 (`msm8909/`)、端末別の差分 (`kyocera-kyf31/`, `kyocera-kyf39/`) | MIT（同上） |
| `tools/` | ホスト側 chroot ラッパー、AVB1 署名、KEDL 書き込み、画面キャプチャ・テスト支援スクリプト | MIT |
| `system/wroomd/` | QMI/QMUX モデム・SMS・モバイルデータ管理デーモン (Rust)。既定は ModemManager で、これは予備 | `GPL-3.0-or-later` (`COPYING.md`) |
| `system/sysd/` | 一般ユーザーの UI に代わり、特権操作（スリープ、機内モード、Wi-Fi の設定、録画の保存など）を行うデーモン (C) | `GPL-3.0-or-later` |
| `system/login1-shim/` | ModemManager にスリープを知らせる代役と、モバイルデータのアドレス設定 (C) | MIT |
| `system/callaudio/` | VoLTE 通話音声ルーティングデーモン (C) | `GPL-3.0-or-later` |
| `system/subdisplay/` | 背面 128×36 有機 EL サブ画面・開閉スリープ管理デーモン (C) | MIT（DRM のヘッダーは各ファイルの表示による） |
| `ui/libbananui/` | UI ツールキット・デバイスプロファイル・日本語マルチタップ入力（`subprojects/igel-interpreter` 同梱） | `LGPL-3.0-or-later` (`COPYING.md`) |
| `ui/shell/` | Wayland シェル・ホーム画面・待ち受け・通知・クイック設定・画面録画 | `GPL-3.0-or-later` (`COPYING.md`) |
| `ui/apps/` | 統合アプリスイート（設定・カメラ・動画・J2ME/KJX・メモ帳・電卓・ファイル・連絡先・SMS・TV・GPS） | MIT（Wi-Fi の設定は `GPL-3.0-or-later`） (`COPYING.md`, `LICENSES/`) |
| `ui/clock/` | 時計・目覚ましアラーム（`feedbackd` 連携） | `GPL-3.0-or-later` (`COPYING.md`) |
| `ui/browser/` | テンキー・ソフトキー操作向け WebKitGTK 6.0 ブラウザ | `GPL-3.0-or-later` (`LICENSE`) |
| `ui/flashlite/` | Flash Lite プレーヤー (Rust / Ruffle 組み込み) | MIT OR Apache-2.0 |
| `ui/flashlite-standby/` | 自作待ち受け SWF ジェネレータ（`yozora`, `sora`, `hoshino`, `haguruma`） | スクリプトは MIT、SWF は CC BY 4.0 |
| `emulator/` | PC デスクトップ向けエミュレータ（画面 + 物理キー配列 + モデム模擬） | MIT (`LICENSE`) |
| `patches/` | 大規模 upstream プロジェクトに対する線形 `git format-patch` 列と適用スクリプト | 各 upstream ライセンスに準拠 |
| `scripts/` | モノレポ一括ビルド用スクリプト（`build-ui.sh`, `build-debs.sh`） | MIT |

---

## 2. パッチ列管理（`patches/`）

大規模な upstream プロジェクトはリポジトリ丸ごとのフォークを持たず、[`versions.lock`](../versions.lock) のベースコミットに対するクリーンなパッチ列として管理します。

| パス | 対象 upstream | ベース版 / コミット | 適用スクリプト |
|---|---|---|---|
| `patches/ruffle/` | `ruffle-rs/ruffle` | `ba256098319cc30ca524d0af6188022c3301b8b1` | `patches/ruffle/prepare.sh`（20 枚 + 任意 1 枚、`ui/ruffle-player` へ展開） |
| `patches/mesa/` | `mesa/mesa` | `mesa-25.0.7` (`742a20f48c59e8649533c84c4d49dd95b403f5da`) | `patches/mesa/apply.sh`（8 枚を順に適用） |
| `patches/libcamera/` | `libcamera/libcamera` | `v0.8.0` (`df8e348d64b4932a0676256ed24f0da3ee9438bc`) | `patches/libcamera/apply.sh`（2 枚、`boot/build-libcamera.sh` から自動適用） |
| `patches/feedbackd/` | Debian `trixie` `feedbackd` | `0.8.2-1` | `patches/feedbackd/build.sh` / `rootfs/mk-feedbackd.sh` |
| `patches/labwc/` | Debian `trixie` `labwc` | `0.8.3-1` | `patches/labwc/build.sh` / `rootfs/mk-labwc.sh`（エミュレータ用は `build-private.sh`） |
| `patches/modemmanager/` | Debian `modemmanager` | `1.24.2-2` | `patches/modemmanager/build.sh` / `rootfs/mk-modemmanager.sh` |
| `patches/alsa/` | crates.io `alsa` | `patches/alsa/SERIES.md` | `patches/alsa/prepare.sh` |

---

## 3. 外部独立リポジトリ（`versions.lock`）

カーネル・ブートローダー、および独立プロジェクトとして運用されているコンポーネントは、外部リポジトリのまま [`versions.lock`](../versions.lock) でコミットを固定しています。

| リポジトリ | 役割 | `versions.lock` キー |
|---|---|---|
| `linux` | メインライン Linux カーネル (`kyf31` / `kyf39`) | `LINUX_REPO`, `LINUX_KYF31_COMMIT`, `LINUX_KYF39_COMMIT` |
| `lk2nd` | KYF31 と KYF39 で使うブートローダー（[`devices/msm8909/LK2ND.md`](../devices/msm8909/LK2ND.md)）。本体の一部ではない | `LK2ND_REPO`, `LK2ND_KYF31_COMMIT`, `LK2ND_KYF39_COMMIT` |
| `micromidp` | J2ME / MIDP / KJX ランタイム | `MICROMIDP_REPO`, `MICROMIDP_COMMIT` |
| `micro-smaf-synth` | マイコン動作を想定した独立の軽量 SMAF ソフトウェアシンセサイザライブラリ | `MICRO_SMAF_SYNTH_REPO`, `MICRO_SMAF_SYNTH_COMMIT` |
| `sonic011gamer/kedl` | 無改変の KEDL 書き込みツール | `KEDL_REPO` |

---

## 付録：旧分散リポジトリからの統合対応表

`garaho2k` は `kyf31-mainline` をルート履歴とし、旧来の分散リポジトリ群を `git subtree` で履歴ごと統合して構築されています。

| `garaho2k/` パス | 旧リポジトリ | 取り込み元ブランチ |
|---|---|---|
| `boot/`, `rootfs/`, `docs/`, `patches/feedbackd/`, `devices/common/`, `devices/kyocera-kyf31/` | `kyf31-mainline` | `docs-reproduce` |
| `tools/` | `kyf31-tools` | `main`（+ `rust_cross.sh`, `amd64_chroot.sh`） |
| `system/wroomd/` | `wroomd` | `powersave-restart` |
| `system/sysd/` | 一般ユーザーの UI の代わりに特権の操作（スリープ、機内モード、Wi-Fi の設定、録画の保存など）をするデーモン (C) | `GPL-3.0-or-later` |
| `system/login1-shim/` | ModemManager にスリープを知らせる代役と、モバイルデータのアドレスの設定 (C) | MIT |
| `system/callaudio/` | `callaudio` | `main` |
| `system/subdisplay/` | `kyf31-subdisplay` | `unplug-timer` |
| `ui/libbananui/` | `libbananui` | `debian-packaging`（`device-profile` を含む） |
| `ui/shell/` | `bananui-shell` | `record-mark` + `debian-packaging` |
| `ui/apps/` | `bananui-utilities` | `main` + `video-slice-threads` + `j2me-kjx` + `notes-keitai` + `debian-packaging` |
| `ui/clock/` | `bananui-clock` | `feedback` |
| `ui/browser/` | `keypad-browser` | `site-ua` |
| `ui/flashlite/` | `flashlite-player` | `main` |
| `ui/flashlite-standby/` | `flashlite-poc` | `main` |
| `emulator/` | `bananui-emulator` | `main` |
| `patches/ruffle/` | `ruffle-kyf31` | `phone-keycodes`（16 パッチ線形化） |
| `patches/mesa/` | `mesa-kyf31` | `a304-constwfi`（`kyf31-a304`〜`a304-place` を含む線形 8 コミット） |
| `patches/libcamera/` | `libcamera-kyf31` | `kyf31-long-exposure` |
