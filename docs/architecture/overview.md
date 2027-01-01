# garaho2k アーキテクチャ概要

garaho2k は、京セラの折りたたみ携帯電話（KYF31 / KYF39）上でメインライン Linux カーネルと Debian 13（`trixie` `armhf`）を動作させ、2000 年代の日本の携帯電話（ガラケー）の物理キー操作とコンテンツ再生を再現するソフトウェアです。

日常使いのスマートフォンの代替ではなく、十字キー・ソフトキー・かなマルチタップ入力・折りたたみ開閉・背面サブディスプレイ・着信ランプ・Flash Lite・J2ME / KJX アプリといった体験を実機ハードウェア上で動作させることを目的としています。

---

## 1. 対象ハードウェアと設計前提

| 要素 | KYF31 (GRATINA 4G) | KYF39 (GRATINA) | 設計上の前提 |
|---|---|---|---|
| SoC / PMIC | MSM8909 (Cortex-A7 ×4) / PM8916 | 同左 | 1 GB RAM / 8 GB eMMC、32-bit ARM (`armhf`) |
| メイン画面 | 480×854 FWVGA MIPI DSI (`jdi`) | 480×854 FWVGA MIPI DSI (`jdi` / `djn1` / `djn2`) | メインラインに MDP3 DRM ドライバがないため、`msm-mdp3-lite` でブートローダー初期化済みの出力を引き継ぐ |
| 背面サブ画面 | 128×36 モノクロ OLED (`LD7032`) | 同左 | メイン画面 (`card0`) とは別の `card1` として `system/subdisplay` が描画 |
| 物理キー | 十字・決定・4 ソフトキー・テンキー・通話/クリア/終話・ワンタッチキー 3 つ（刻印 F1〜F3、`KEY_F5`〜`KEY_F7`）・サイドキー・開閉センサ | 同左（ワンタッチキー・キー面タッチ・ワンセグ・赤外線なし） | すべての操作を物理キーのみで完結。機種差は `ui/libbananui/data/devices/<compatible>.ini` で吸収 |
| 充電 IC / USB | SMB1357 / microUSB | SMB358 / USB Type-C | `boot` / `recovery` / `system` は OS 側から書き込み保護。初回のみブートローダーを導入し、以降は `/cache` と `/data` で更新 |

---

## 2. 起動チェーン

garaho2k 本体は、`/cache` パーティションの `extlinux.conf` から起動できるブートローダー上で動作します。ブートローダーに要求する仕様は [ブートローダー要件仕様](bootloader-spec.md) にまとめています。KYF31 / KYF39 では `lk2nd` を使用し、次の順に起動します。

```text
純正 SBL1 / aboot（AOSP テスト鍵による AVB1 検証）
  └─▶ boot (p10): lk2nd（ext4 読み取り対応）
        ├─ 電源キー 1 秒保持 → fastboot 待機（RAM 起動・ramoops 回収）
        └─ 通常起動 → /cache (p17) の extlinux/extlinux.conf
              └─▶ Linux 7.3（zImage-dtb + kyf31/kyf39.dtb + initramfs.cpio.gz）
                    └─▶ /data/local/trixie (p18): Debian 13 armhf + garaho2k UI
```

- ブートローダー導入後のカーネル・DTB・initramfs 更新は、`/cache/extlinux/` 直下に世代名付きファイルを配置し、`extlinux.conf` を 1 回の `rename` で置換して切り替えます。直前の世代は `extlinux.conf.prev` とその参照ファイルで保持します。
- **重要な制約:** `lk2nd` の ext4 リーダはジャーナル回復（`EXT3_FEATURE_INCOMPAT_RECOVER`）に対応していません。`/cache`（`mmcblk0p17`）は書き込み後に必ず正常にアンマウントしてから再起動します。

---

## 3. カーネル（外部リポジトリ `linux-msm8909`）

[`versions.lock`](../../versions.lock) でコミットを固定した `linux-msm8909`（Linux 7.3 ベース）を使用します。KYF31 / KYF39 共通のカーネル設定は [`devices/msm8909/kernel.config`](../../devices/msm8909/kernel.config) に収録しています。

- **`msm-mdp3-lite`**: ブートローダーが初期化した 480×854 MDP3/DSI ビデオ出力をそのまま引き継ぐ最小 DRM ドライバです。パネル固有の初期化列を持たないため、パネル違いの KYF39 でも共通で動作します。最初の Wayland クライアントが描画するまでスプラッシュ画面を維持します。
- **周辺ドライバ**: `lv5216`（バックライト・キー照明・RGB LED・ライト）、`ld7032`（背面 OLED）、`smb1357` / `smb347`（充電制御）、`pm8916_bms`（電池電圧・残量）、`pm8916_wdt`（スリープ中も動作するウォッチドッグ）、`qcom-camss` VFE32、Venus H.264 デコード、QDSP6 音声。
- **省電力と障害対策**: `s2idle` でクラスタ電源断（`vmin`）まで落とします。ハング時は PMIC ウォッチドッグが自動リセットし、`pstore`（`ramoops`）にログを残します。カーネルログを端末内へ保存するかどうかは `kyf31-logs` で切り替えられます（既定は保存しない）。

---

## 4. initramfs と Debian `trixie` chroot

- **PID 1（`boot/initramfs/`）**: BusyBox ベースの軽量 initramfs が USB ガジェット（NCM ネットワーク `172.16.42.1:23` + ACM シリアル）の起動、`pstore` の回収、`/data` のマウント、各常駐スクリプト（`kyf31-services`、`kyf31-net`、`kyf31-modem`、`kyf31-bananui`、`kyf31-mtp`）の起動を担います。
- **障害分離**: `/data/local/trixie` に問題が起きても initramfs 単体で USB シェルとログ回収が可能です。
- **ユーザーランド（`rootfs/`）**: Debian 13 `trixie` `armhf` を `/data/local/trixie` に配置します。[`rootfs/mk-rootfs.sh`](../../rootfs/mk-rootfs.sh) により、`mmdebstrap`・パッチ済みパッケージ（`feedbackd`、`labwc`、`ModemManager`）・デバイス設定パッケージから構築できます。

---

## 5. UI スタックとアプリケーション

- **コンポジタ**: パッチ済み `labwc`（[`patches/labwc/`](../../patches/labwc/)）を CPU 描画（`WLR_RENDERER=pixman`）で実行します。GPU（Adreno 304）を使わないことで消費電力を抑え、GPU ハングによるリセットを防いでいます。`labwc` の構成要素が揃っていない場合はフォールバックとして `phoc` を使用します。
- **UI ツールキット（`ui/libbananui`）**: テンキー・ソフトキー操作と日本語かなマルチタップ入力を備えたライブラリです。`/proc/device-tree/compatible` に応じて `data/devices/<compatible>.ini` を自動で読み込みます。
- **セッション権限**: UI セッションは一般ユーザー（`phone`）で動作し、ウェイクロック・機内モード・Wi-Fi 設定・画面録画保存などの特権操作は root 権限の [`system/sysd`](../../system/sysd/) が代行します。
- **シェル（`ui/shell`）**: 待ち受け画面（時計・カレンダー・Flash 待ち受け連携）、アプリランチャ、通知管理、クイック設定、かな漢字変換（Anthy）、画面録画、電源管理を提供します。
- **アプリ群（`ui/apps`、`ui/clock`、`ui/browser`）**: 設定（`settings.d` プラグイン対応）、データフォルダ、メモ帳、電卓、時計・アラーム、動画再生、カメラ、連絡先、メッセージ、J2ME / KJX 管理、ワンセグ、GPS、テンキー操作向け WebKitGTK 6.0 ブラウザを含みます。
- **背面サブ画面（`system/subdisplay`）**: 折りたたみ開閉やサイドキー操作に連動し、`/dev/dri/card1`（`ld7032`）へ時刻とバッテリー残量を描画します。

---

## 6. 音声・通知・通信

- **音声・通知**: ALSA 直接駆動（`dmix` + `softvol`、PipeWire/PulseAudio 不使用）です。振動・RGB LED・通知音は、[`patches/feedbackd/`](../../patches/feedbackd/) のパッチを適用した `feedbackd 0.8.2-1` と機種別テーマ（`kyocera,kyf31.json` / `kyocera,kyf39.json`）で制御します。
- **モデム・Wi-Fi**: `boot/kyf31-modem.sh` が端末の `modem` パーティションを読み取り専用でマウントしてファームウェアを参照し（Wi-Fi 較正データ等の一部は `system` パーティションから取得）、QDSP6 音声および WCNSS（`wlan0`）を起動します。EFS 実パーティションは直接書き換えず、`rmtfs` でファイルコピー上を扱います。
- **モデムバックエンド**: 既定ではパッチ済み ModemManager（[`patches/modemmanager/`](../../patches/modemmanager/)、補助として `system/login1-shim`）、VoLTE 通話音声経路に `system/callaudio` を使用します。予備バックエンドとして `system/wroomd` を選択できます。KYF39 は `kyf31.nocell` オプションによりモバイル通信・通話機能を無効にして起動します。

---

## 7. レトロアプリ実行環境とエミュレータ

| 分野 | 構成 | 役割 |
|---|---|---|
| Flash Lite（待ち受け・コンテンツ） | `ui/flashlite` + `patches/ruffle/` + `ui/flashlite-standby` | Ruffle に `FSCommand2`・電話機キー・端末フォント・Shift_JIS・`tiny-skia` 差分 CPU 描画を加えたプレーヤーと、自作待ち受け SWF ジェネレータ |
| J2ME / EZ アプリ (KJX) | `micromidp` + `micro-smaf-synth`（外部リポジトリ） | Wayland 対応 J2ME ランタイムと軽量 SMAF ソフトウェアシンセサイザ |
| デスクトップ検証 | `emulator/` | 実機なしで UI・キー配列・模擬モデムを試せる PC 向けエミュレータ |
