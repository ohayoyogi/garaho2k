# garaho2k アーキテクチャ

**garaho2k** は、折りたたみ式 Android フィーチャーフォン（京セラ GRATINA 4G KYF31 / GRATINA KYF39 などの MSM8909 世代「ガラホ」実機）上でメインライン Linux と Debian 13（`trixie` `armhf`）を動かし、**2000 年代日本のガラパゴスケータイ文化・物理キー操作感を実機ハードウェアで体験するレトロ再現環境**です。

日常使いのスマートフォンの代替ではなく、十字キー・4 ソフトキー・かなマルチタップ・折りたたみ開閉・背面有機 EL サブ画面・着信 LED・Flash Lite 待ち受け・J2ME / KJX アプリといった当時の体験を手元で再現・保存することを目的としています。

---

## 1. 対象ハードウェアと制約

| 要素 | KYF31 (GRATINA 4G) | KYF39 (GRATINA) | 設計上の前提 |
|---|---|---|---|
| SoC / PMIC | MSM8909 (Cortex-A7 ×4) / PM8916 | 同左 | 1 GB RAM / 8 GB eMMC。32-bit ARM (`armhf`) |
| メイン画面 | 480×854 FWVGA MIPI DSI (`jdi`) | 480×854 FWVGA MIPI DSI (`jdi` / `djn1` / `djn2`) | メインラインに MDP3 DRM ドライバが無いため、`msm-mdp3-lite` でブートローダー初期化済みパイプラインを引き継ぐ |
| 背面サブ画面 | 128×36 モノクロ OLED (`LD7032`) | 同左 | メイン画面 (`card0`) と分離した `card1` として `system/subdisplay` が描画 |
| 物理キー | 十字・決定・4 ソフトキー・テンキー・通話/クリア/終話・ワンタッチキー 3 つ（刻印 F1〜F3、Linux の `KEY_F5`〜`KEY_F7`）・サイドキー・開閉センサ | 同左（ワンタッチキー・キー面タッチ・ワンセグ・赤外線なし） | すべての操作を物理キーのみで完結させる。機種差は `ui/libbananui/data/devices/<compatible>.ini` で吸収 |
| 充電 IC / USB | SMB1357 / microUSB | SMB358 / USB Type-C | 端末の `boot`/`recovery`/`system` は OS 側書き込み保護。初回のみブートローダーを準備し（この 2 機種は `boot` に `lk2nd` を書く）、以降は `/cache` と `/data` で更新 |

---

## 2. 起動チェーン

garaho2k の本体は、`/cache` の `extlinux.conf` から起動できるブートローダーの上で動きます。どのブートローダーを使うかは機種で決まり、求める条件は [`BOOTLOADER.md`](BOOTLOADER.md) にまとめています。KYF31 と KYF39 では `lk2nd` を使い、次の順に起動します。

```text
純正 SBL1 / aboot (AOSP テスト鍵 AVB1 検証)
  └─▶ boot (p10): lk2nd (ext4 読み取り対応)
        ├─ 電源キー 1 秒保持 → fastboot 待機 (RAM ブート・ramoops 回収)
        └─ 通常起動 → /cache (p17) の extlinux/extlinux.conf
              └─▶ Linux 7.3 (zImage-dtb + kyf31/kyf39.dtb + initramfs.cpio.gz)
                    └─▶ /data/local/trixie (p18): Debian 13 armhf + garaho2k UI
```

- ブートローダーを一度準備すれば、カーネル・DTB・initramfs の更新はすべて、`/cache/extlinux/` 直下に世代名付きの通常ファイルを配置し、`extlinux.conf` を 1 回の rename で置換することで切り替えます。前世代は同じディレクトリの `extlinux.conf.prev` とそれが参照するファイルで保持します。
- **重要制約**: `lk2nd` の ext4 リーダはジャーナル回復（`EXT3_FEATURE_INCOMPAT_RECOVER`）を行わないため、`/cache`（`mmcblk0p17`）は書き込み後に必ずアンマウントしてから再起動します。

---

## 3. カーネル（外部リポジトリ `linux`）

`versions.lock` で指定した `linux` リポジトリ（Linux 7.3 ベース）を使用します。KYF31 / KYF39 共通のカーネル設定を [`devices/msm8909/kernel.config`](../devices/msm8909/kernel.config) に収録しています。

- **`msm-mdp3-lite`**: ブートローダーが構成した 480×854 MDP3/DSI ビデオ出力をそのまま引き継ぐ最小 DRM ドライバ。パネル固有の初期化列を持たないため、パネル違いの KYF39（`djn2` 等）でも共通動作します。最初の Wayland クライアントが描画するまでスプラッシュ画面を維持します。
- **周辺ドライバ**: `lv5216`（バックライト・キー照明・RGB LED・ライト）、`ld7032`（背面 OLED）、`smb1357`（KYF31 充電）、`pm8916_bms`（電池電圧・残量）、`pm8916_wdt`（スリープ中も動作するウォッチドッグ）、`qcom-camss` VFE32、Venus H.264 デコード、QDSP6 音声。
- **省電力・障害対策・ログ**: `s2idle` でクラスタ電源断（`vmin`）まで落とします。万一のハング時は PMIC ウォッチドッグが自動リセットし、`pstore`（`ramoops`）にログを残します。端末の中にログを残し続けるかは `kyf31-logs` で選びます（既定は残さない）。

---

## 4. initramfs と Debian `trixie` chroot

- **PID 1 (`boot/initramfs/`)**: BusyBox ベースの軽量 `initramfs` が USB ガジェット（NCM ネットワーク `172.16.42.1:23` + ACM シリアル）の起動、`pstore` の回収、`/data` のマウント、各常駐スクリプト（`kyf31-services`, `kyf31-net`, `kyf31-modem`, `kyf31-bananui`, `kyf31-mtp`）の起動を行います。
- **利点**: `/data/local/trixie` に障害が起きても `initramfs` だけで USB シェルとログ回収が可能で、起動も高速です。
- **ユーザーランド (`rootfs/`)**: Debian 13 `trixie` `armhf` を `/data/local/trixie` に配置します。[`rootfs/mk-rootfs.sh`](../rootfs/mk-rootfs.sh) により、`mmdebstrap` + パッチ済みの `feedbackd`・`labwc`・ModemManager + デバイス設定パッケージから再現可能です。

---

## 5. UI スタックとアプリケーション

- **コンポジタ**: `labwc`（wlroots、[`patches/labwc/`](../patches/labwc/) のパッチ入り）を CPU 描画（`WLR_RENDERER=pixman`）で実行します。GPU（Adreno 304）を起こさないことで、消費電力を抑え、GPU ハングによるリセットを避けています。`labwc` の部品がそろっていないときは、予備の `phoc` で起動します。
- **ツールキット (`ui/libbananui`)**: テンキー・ソフトキー操作と日本語かなマルチタップ入力を備えた UI ライブラリ。`/proc/device-tree/compatible` に応じて `data/devices/<compatible>.ini`（`kyocera,kyf31.ini`, `kyocera,kyf39.ini` 等）を自動で読み込みます。
- **セッションのユーザー**: UI は一般ユーザー（`phone`）で動かし、特権の操作は root の `system/sysd` に頼みます。
- **シェル (`ui/shell`)**: 待ち受け画面（時計・カレンダー・Flash 待ち受け連携）、アプリランチャ、通知、クイック設定、かな漢字変換（Anthy）、画面録画、電源管理。
- **統合アプリ群 (`ui/apps`, `ui/clock`, `ui/browser`)**: 設定（`settings.d` プラグイン対応）、ファイル、メモ帳、電卓、時計・アラーム、動画再生、カメラ、連絡先、メッセージ、J2ME / KJX ランチャ、ワンセグ、GPS、テンキー操作向け WebKitGTK 6.0 ブラウザ。
- **背面サブ画面 (`system/subdisplay`)**: 折りたたみ開閉やサイドキーに連動し、`/dev/dri/card1`（`ld7032`）へ時刻・バッテリー残量を描画します。

---

## 6. 音・振動・LED・通信

- **音声・通知**: ALSA 直接駆動（`dmix` + `softvol`、PipeWire/PulseAudio 不使用）。振動・RGB LED・通知音は、[`patches/feedbackd/`](../patches/feedbackd/) のパッチを適用した Debian `feedbackd 0.8.2-1` と端末別テーマ（`kyocera,kyf31.json` / `kyocera,kyf39.json`）で制御します。
- **モデム・Wi-Fi**: `boot/kyf31-modem.sh` が端末固有の `modem` パーティションを読み取り専用で mount してファームウェアに使い（`system` パーティションからは Wi-Fi の較正データなど一部のファイルだけを写します）、QDSP6 音声および WCNSS（Wi-Fi `wlan0`）を起動します。EFS は実パーティションを直接書き換えず、`rmtfs` によりファイルコピー上で扱います。モデム・SMS・データ通信管理は ModemManager（[`patches/modemmanager/`](../patches/modemmanager/)、補助に `system/login1-shim`）、VoLTE 通話音声経路は `system/callaudio` が担います。ModemManager の部品がそろっていないとき、または `shell.ini` で選んだときは、予備の `system/wroomd` で動きます。KYF39 は電話の機能を使わない設定（`kyf31.nocell`）です。通話と SMS をどこまで確かめたかは、[`CHANGELOG.md`](../CHANGELOG.md) にあります。

---

## 7. レトロアプリ実行環境

| 分野 | 構成 | 役割 |
|---|---|---|
| Flash Lite（待ち受け・ゲーム） | `ui/flashlite` + `patches/ruffle/` + `ui/flashlite-standby` | Ruffle に `FSCommand2`・電話機キー・端末フォント・Shift_JIS・`tiny-skia` 差分 CPU 描画を加えたプレーヤーと、自作待ち受け SWF 群 |
| J2ME / EZ アプリ (KJX) | `micromidp` + `micro-smaf-synth`（外部リポジトリ） | Wayland 上で動作する J2ME ランタイムと、マイコン動作を想定した軽量 SMAF ソフトウェアシンセサイザ |
| デスクトップ検証 | `emulator/` | 実機なしで UI・キー配列・モデム模擬を試せる PC 向けエミュレータ |
