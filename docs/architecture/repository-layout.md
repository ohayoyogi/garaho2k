# リポジトリ構成と管理方針

garaho2k リポジトリのディレクトリ構成、upstream 向けパッチ列の管理方法、および外部リポジトリの固定方針をまとめます。コンポーネントごとの詳細なライセンスは [`LICENSES.md`](../../LICENSES.md) を参照してください。

---

## 1. トップレベル構成

| パス | 役割 | 主なライセンス |
|---|---|---|
| `Makefile` | ビルド・テスト・パッケージ生成の統一エントリポイント | MIT |
| `VERSION` | リリースバージョン番号の単一管理ファイル | MIT |
| `versions.lock` | 外部リポジトリと upstream ソースの URL・コミット SHA・チェックサム固定 | MIT |
| `LICENSES/`、`LICENSES.md`、`LICENSE` | ライセンス本文およびコンポーネント別一覧 | 各ライセンス本文 |
| `docs/` | ドキュメント一式（`guides/` 導入・復元、`architecture/` 設計・仕様、`development/` ビルド・リリース、`releases/` リリースノート） | MIT |
| `boot/` | initramfs スクリプト、ブートイメージ・`/cache` ペイロード生成、端末側補助ツール（カメラ・ワンセグ・USB telnet 等） | MIT（[`LICENSES.md`](../../LICENSES.md) の例外を除く） |
| `rootfs/` | `mmdebstrap` による Debian 13 `trixie` `armhf` rootfs 構築スクリプト、設定パッケージ生成、照合用ベースライン（`reference/`） | MIT |
| `devices/` | 両機種共通設定（`common/`）、MSM8909 共通カーネル設定（`msm8909/kernel.config`）、機種別設定差分（`kyocera-kyf31/`、`kyocera-kyf39/`、各 `config-pkg/etc/bananui/shell.ini` 等） | MIT（同上） |
| `system/` | ハードウェア・通信・特権管理デーモン群（詳細は下表） | コンポーネント別 |
| `ui/` | UI ツールキット、シェル、アプリ群、ブラウザ、Flash Lite プレーヤー・待ち受け SWF（詳細は下表） | コンポーネント別 |
| `patches/` | 大規模 upstream プロジェクトに対するパッチ列と適用・ビルドスクリプト | 各 upstream に準拠 |
| `scripts/` | 一括ビルド（`build-all.sh`）、UI / deb ビルド（`build-ui.sh`、`build-debs.sh`）、初回インストール・削除（`first-install.py`）、エミュレータパッケージ生成・検査（`build-emulator-deb.sh`、`check-deb-footprint.py`） | MIT |
| `tools/` | ホスト側 chroot ラッパー、AVB1 署名、KEDL 書き込み補助、ヘッドレス撮影・テスト支援スクリプト | MIT |
| `emulator/` | PC デスクトップ向けエミュレータ（画面 + 物理キー配列 + 模擬モデム） | MIT |

### `system/` と `ui/` の内訳

| パス | 役割 | ライセンス |
|---|---|---|
| `system/sysd/` | 一般ユーザーの UI に代わり特権操作（スリープ、機内モード、Wi-Fi 設定、録画保存等）を行うデーモン (C) | `GPL-3.0-or-later` |
| `system/subdisplay/` | 背面 128×36 OLED サブ画面および開閉スリープ管理デーモン (C) | MIT（DRM ヘッダは各ファイルの表示による） |
| `system/callaudio/` | VoLTE 通話音声ルーティングデーモン (C) | `GPL-3.0-or-later` |
| `system/login1-shim/` | ModemManager 向けスリープ通知シムおよびモバイルデータインターフェース設定 (C) | MIT |
| `system/wroomd/` | QMI / QMUX モデム管理デーモン (Rust)。既定の ModemManager に対する予備バックエンド | `GPL-3.0-or-later` |
| `ui/libbananui/` | テンキー・ソフトキー向け UI ツールキット、デバイスプロファイル、かなマルチタップ入力（`subprojects/igel-interpreter` 同梱） | `LGPL-3.0-or-later` |
| `ui/shell/` | Wayland シェル、待ち受け画面、通知、クイック設定、かな漢字変換、画面録画 | `GPL-3.0-or-later` |
| `ui/apps/` | 統合アプリ群（設定、カメラ、動画、J2ME/KJX 管理、メモ帳、電卓、データフォルダ、電話帳、メッセージ、ワンセグ、GPS） | MIT（設定アプリの Wi-Fi 部は `GPL-3.0-or-later`、`patches/libbananui-input.patch` は `LGPL-3.0-or-later`） |
| `ui/clock/` | 時計・アラーム（`feedbackd` 連携） | `GPL-3.0-or-later` |
| `ui/browser/` | テンキー操作向け WebKitGTK 6.0 ブラウザ | `GPL-3.0-or-later` |
| `ui/flashlite/` | Ruffle ベースの Flash Lite プレーヤー (Rust) | `MIT OR Apache-2.0` |
| `ui/flashlite-standby/` | 自作待ち受け SWF ジェネレータ（`yozora`、`sora`、`hoshino`、`haguruma`） | スクリプトは MIT、SWF は CC BY 4.0 |

---

## 2. パッチ列管理（`patches/`）

大規模な upstream プロジェクトはフォーク丸ごとを取り込まず、[`versions.lock`](../../versions.lock) で固定したベース版に対するパッチ列として管理しています。

| パス | 対象 upstream | ベース版 / コミット | 枚数・主な変更内容 | 適用・ビルドスクリプト |
|---|---|---|---|---|
| `patches/ruffle/` | `ruffle-rs/ruffle` | `ba256098319cc30ca524d0af6188022c3301b8b1` | 20 枚（+ 任意 1 枚）。Flash Lite プロファイル、`FSCommand2`、電話機キー、端末フォント、Shift_JIS、`tiny-skia` 差分 CPU 描画 | `patches/ruffle/prepare.sh`（`ui/ruffle-player` へ展開） |
| `patches/mesa/` | `mesa/mesa` | `mesa-25.0.7` (`742a20f48c59e8649533c84c4d49dd95b403f5da`) | 8 枚。Adreno 304 識別、シェーダ配置、GMEM/UBO での SoC リセット回避 | `patches/mesa/apply.sh` |
| `patches/libcamera/` | `libcamera/libcamera` | `v0.8.0` (`df8e348d64b4932a0676256ed24f0da3ee9438bc`) | 2 枚。長時間露光の許可、CAMSS VFE PIX 簡易 3A モード追加 | `patches/libcamera/apply.sh` |
| `patches/feedbackd/` | Debian `trixie` `feedbackd` | `0.8.2-1` | 1 枚。LED 点滅・充電ランプ状態の保存復元、振動時の wake lock 取得 | `patches/feedbackd/build.sh` / `rootfs/mk-feedbackd.sh` |
| `patches/labwc/` | Debian `trixie` `labwc` | `0.8.3-1` | 2 枚。root 起動許可、起動時カーソル非表示（`LABWC_HIDE_CURSOR_AT_START=1`） | `patches/labwc/build.sh` / `rootfs/mk-labwc.sh`（エミュレータ用は `build-private.sh`） |
| `patches/modemmanager/` | Debian `trixie` `modemmanager` | `1.24.2-2` | 2 枚。サスペンド復帰後の認証 cancellable 更新、QMI WDS dormancy 要求抑止 | `patches/modemmanager/build.sh` / `rootfs/mk-modemmanager.sh` |
| `patches/alsa/` | crates.io `alsa` | `0.9.1` | 1 枚。`armhf` の 64 ビット時刻 ABI（`libasound2t64`）対応 | `patches/alsa/prepare.sh` |

---

## 3. 外部リポジトリ（`versions.lock`）

カーネル、ブートローダー、独立して開発しているランタイム類は本リポジトリに含めず、[`versions.lock`](../../versions.lock) で URL とコミット SHA を固定しています。

| リポジトリ | 役割 | `versions.lock` キー |
|---|---|---|
| `linux-msm8909` | KYF31 / KYF39 向けメインライン Linux カーネル | `LINUX_REPO`、`LINUX_KYF31_COMMIT`、`LINUX_KYF39_COMMIT` |
| `lk2nd` | KYF31 / KYF39 向けブートローダー（[導入・復元ガイド](../guides/bootloader-msm8909.md)） | `LK2ND_REPO`、`LK2ND_KYF31_COMMIT`、`LK2ND_KYF39_COMMIT` |
| `micromidp` | J2ME / MIDP / KJX ランタイム | `MICROMIDP_REPO`、`MICROMIDP_COMMIT` |
| `micro-smaf-synth` | 軽量 SMAF ソフトウェアシンセサイザライブラリ | `MICRO_SMAF_SYNTH_REPO`、`MICRO_SMAF_SYNTH_COMMIT` |
| `sonic011gamer/kedl` | KEDL 通信ツール（無改変） | `KEDL_REPO` |
