# garaho2k

**garaho2k** は、折りたたみ式 Android フィーチャーフォン（「ガラホ」: 京セラ KYF31 / KYF39 などの実機）の上でメインライン Linux と Debian 13 (`trixie` `armhf`) を動かし、**2000 年代日本のガラパゴスケータイ文化・操作感を物理キーと実機ハードウェアで体験するレトロ再現環境**です。

日常使いのスマートフォンの代替ではなく、当時の物理インターフェースとソフトウェア文化を手元で味わうことに主眼を置いています。

**いまの版は 0.1.0 です。試してもらう段階の版で、確かめていないところが残っています。** できること、既知の不具合は [`CHANGELOG.md`](CHANGELOG.md) にあります。

> **緊急通報（110、118、119）につながるかは確かめていません。** 命や安全に関わる連絡には、必ず別の電話を使ってください。

- **物理キー操作 & かなマルチタップ入力**: 十字キー + 決定 + 4 つのソフトキー（F1〜F4）+ クリア/終話キー、トグル/逆送り（`#`）対応のかな入力
- **Flash Lite 待ち受け & コンテンツ**: Ruffle ベースの `ui/flashlite`（`FSCommand2`・端末フォント・電話機キー・Shift_JIS・`tiny-skia` 差分描画）と自作待ち受け SWF 群（`ui/flashlite-standby`）
- **J2ME / EZアプリ (KJX) & SMAF 音源**: `micromidp` + `micro-smaf-synth`（マイコン動作を想定した軽量 SMAF ソフトウェアシンセサイザ）と `ui/apps` のデータフォルダ統合
- **ガラケー固有ハードウェアの連動**: 折りたたみ開閉連動スリープ、背面 0.9 インチ有機 EL サブディスプレイ（`system/subdisplay`）、RGB 着信 LED・バイブレータ（`patches/feedbackd`）、ワンセグ・カメラ・VoLTE 通話音声（機種による違いと確認の状況は `CHANGELOG.md`）

---

## ディレクトリ構成

これまで約 21 個に分散していたユーザーランド・起動スクリプト・パッチ・設定パッケージを、履歴とコンポーネント単位のライセンスを保持したまま単一リポジトリに集約しています。

```text
garaho2k/
├── Makefile                   # トップレベルの一括ビルド・検証エントリポイント
├── versions.lock              # 外部独立リポジトリ (linux, lk2nd, micromidp 等) と upstream 基底コミット固定表
├── boot/                      # initramfs, ブートイメージ作成, モデム/音声/カメラ/ワンセグ等の端末補助ツール
├── rootfs/                    # mmdebstrap による Debian trixie armhf rootfs 再現レシピ・設定パッケージ生成
├── devices/                   # SoC・端末別の宣言的設定とカーネル設定
│   ├── common/                # 両機種で使う設定（ブラウザ・セッション・udev・feedbackd テーマ・config-pkg の共通分）
│   ├── msm8909/               # 両機種共通のカーネル設定 (kernel.config) とブートローダーの文書 (LK2ND.md)
│   ├── kyocera-kyf31/         # KYF31 向けの差分（shell.ini のキー割り当て）
│   └── kyocera-kyf39/         # KYF39 向けハードウェア差分・DTS/lk2nd 参照定義
├── system/                    # ハードウェア・通信デーモン群
│   ├── wroomd/                # ModemManager が使えないときの、予備のモデムデーモン (Rust)
│   ├── callaudio/             # VoLTE 通話音声ルーティングデーモン (C)
│   ├── subdisplay/            # 背面有機 EL サブディスプレイ・開閉スリープ管理デーモン (C)
│   ├── sysd/                  # 一般ユーザーの UI の代わりに特権の操作をするデーモン (C)
│   └── login1-shim/           # ModemManager にスリープを知らせる代役と、モバイルデータの設定 (C)
├── ui/                        # Bananui ベース UI スタック & アプリケーション群
│   ├── libbananui/            # UI ツールキット・デバイスプロファイル・日本語マルチタップ入力
│   ├── shell/                 # Wayland シェル (labwc の上で動く)・ホーム画面・クイック設定・画面録画
│   ├── apps/                  # 統合アプリスイート (設定, カメラ, 動画, J2ME/KJX, メモ帳, ファイル, 連絡先, SMS, TV, GPS)
│   ├── clock/                 # 時計・目覚ましアラーム (feedbackd 連携)
│   ├── browser/               # テンキー・ソフトキー操作向け WebKitGTK 6.0 ブラウザ
│   ├── flashlite/             # Flash Lite プレーヤー (Rust / Ruffle 組み込み)
│   └── flashlite-standby/     # 自作待ち受け Flash SWF ジェネレータ (yozora, sora, hoshino, haguruma)
├── patches/                   # 大規模 upstream フォークを置き換えるクリーンな git format-patch 列
│   ├── alsa/                  # Flash Lite プレーヤーの ALSA を trixie armhf の 64 ビット時刻に合わせるパッチ
│   ├── feedbackd/             # Debian feedbackd 0.8.2-1 向け LED 優先度・充電共存・振動パッチ
│   ├── labwc/                 # Debian labwc 0.8.3 向けパッチ (2 枚) とエミュレータ用の labwc のビルド
│   ├── libcamera/             # libcamera v0.8.0 向け長時間露光・CAMSS VFE PIX 3A パッチ (2 枚)
│   ├── modemmanager/          # ModemManager 1.24 の trixie へのバックポートとパッチ (2 枚)
│   ├── mesa/                  # Mesa 25.0.7 向け Adreno 304 パッチ 8 枚（識別・シェーダ配置・SoC リセット修正）
│   └── ruffle/                # Ruffle 向け Flash Lite プロファイル・tiny-skia 描画パッチ (20 枚)
├── tools/                     # ホスト側 chroot ラッパ・AVB1 署名・KEDL 書き込み・画面キャプチャ道具
├── emulator/                  # PC デスクトップ上でガラケー UI と物理キー配列を試せるエミュレータ
└── docs/                      # アーキテクチャ・ビルド/配置ガイド・リポジトリ構成・rootfs 参照記録
```

詳細な設計・手順・構成は以下を参照してください：
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — garaho2k の全体設計と技術選定
- [`docs/BUILD-AND-DEPLOY.md`](docs/BUILD-AND-DEPLOY.md) — ビルド・実機配置・検証手順（端末用のできあがったファイルは配っていません。ここの手順で作ります）
- [`docs/PHONE-INSTALL.md`](docs/PHONE-INSTALL.md) — 携帯に初めて入れる手順（ここから順に進めます）
- [`devices/msm8909/LK2ND.md`](devices/msm8909/LK2ND.md) — KYF31 と KYF39 のブートローダー: 中身の保存、lk2nd の書き込み、元の Android への戻し方
- [`docs/PHONE-RESTORE.md`](docs/PHONE-RESTORE.md) — 前の版に戻す手順、garaho2k を消す手順
- [`docs/BOOTLOADER.md`](docs/BOOTLOADER.md) — garaho2k 本体がブートローダーに求めること（別の機種で動かしたい人向け）
- [`docs/PACKAGING.md`](docs/PACKAGING.md) — PC に入れるパッケージのルール
- [`docs/RELEASING.md`](docs/RELEASING.md) — リリースの作り方
- [`docs/REPOSITORY-LAYOUT.md`](docs/REPOSITORY-LAYOUT.md) — ディレクトリ構成・外部リポジトリ・パッチ列
- [`LICENSES.md`](LICENSES.md) — 部分ごとのライセンス

---

## クイックスタート

ビルド環境は `tools/scripts/` の mount namespace 分離 chroot（`mm_chroot.sh`, `trixie_chroot.sh`, `rust_cross.sh`, `amd64_chroot.sh`）を使用します。

```sh
# 利用可能なターゲット一覧
make help

# ホスト側でのスクリプト構文チェックと kyf31-config.deb 生成テスト
make check

# UI・システムデーモン一式のビルドと単体テスト (trixie armhf chroot)
make ui-test

# Debian パッケージ (.deb) 一式のビルド (out/debs/)
make debs

# Ruffle ソースツリー展開・パッチ適用 -> Flash Lite プレーヤーのクロスビルド
make prepare-ruffle
make flashlite

# PC デスクトップ向けエミュレータの deb (Ubuntu 24.04 用。使い方は次の節)
make emulator-deb

# Debian trixie armhf rootfs アーカイブの再生成
make rootfs
```

---

## PC でエミュレータを試す

実機がなくても、Linux のデスクトップで待ち受けやアプリを動かせます。画面と電話のキーが 1 つのウィンドウに出ます。モデムと電池は模擬なので、電話や SMS の実際の通信はしません（J2ME アプリの通信は、PC のネットワークを使います）。

Ubuntu 24.04（amd64）を使い、`garaho2k` の中で次を実行します。

```sh
make emulator-deb       # deb を作る（受け取った deb を入れるなら不要）
sudo apt install ./out/debs/garaho2k-emulator_*_amd64.deb
bananui-emu
```

終わるときは、エミュレータのウィンドウを閉じます。起動したターミナルで Ctrl+C を押すか、ターミナルのウィンドウを閉じても終わります。設定やメッセージは `~/.local/share/bananui-emu` に残ります。エミュレータから、PC のホームのほかのファイルの中身を読んだり、書き換えたり、移したり、消したりはできません（権限や日時、画面や音のサーバーとの通信は、この制限の対象外です）。使うファイルは `~/.local/share/bananui-emu/data/bananui-utils/files/` にコピーします。画面の録画（F5）を使うときは、`sudo apt install ffmpeg wf-recorder` も実行します。

deb が PC に足すのは、エミュレータと、それが使うライブラリだけです。ログイン画面やほかのアプリの設定は変えません（[パッケージのルール](docs/PACKAGING.md)）。消すときは `sudo apt autoremove --purge garaho2k-emulator` を実行します（`~/.local/share/bananui-emu` は残るので、要らなければ手で消します）。

deb を作るには `git`、`make`、`sudo`、`curl`、`python3`、`mmdebstrap` が必要です（`sudo apt install git make sudo curl python3 mmdebstrap`）。初回だけ、ビルド用とチェック用の Ubuntu の環境（合わせて約 2 GB）を `garaho2k` の隣に作ります。

| 電話のキー | PC のキー |
|---|---|
| 十字キー / 決定 | 矢印キー / Enter |
| 左右のソフトキー | F1 / F2 |
| メール / ブラウザ | F3 / F4 |
| クリア | BackSpace |
| 通話 / 終話（待ち受けに戻る） | F9 / F10 |
| 0〜9 | 数字キー |
| `*` / `#` | F11 / F12（テンキーの `*` / `/` でも可） |

2 ウィンドウでの表示、着信や SMS の模擬など、ほかの使い方は [`emulator/README.md`](emulator/README.md) を参照してください。

### 制限

- 動作を確かめたのは、画面を出さない Wayland 環境での表示と、PC のキー操作です。GNOME や KDE などの実際のデスクトップ、ウィンドウに出るキーのマウス操作、X11 は未確認です。音は、PC の音の出口に届くことまで確かめ、耳では聞いていません。
- テレビ、ブラウザ、Flash の待ち受けは含まれません。
- キーの割り当てと待ち受けは、初期状態では KYF31 の設定になります。前の版を使ったことがある場合は、`~/.local/share/bananui-emu/config/bananui` を消すと新しい設定になります。

---

## 外部独立リポジトリ（`versions.lock`）

カーネルやブートローダー、単独プロジェクトとして独立性の高いランタイムはこのリポジトリには混ぜず、`versions.lock` で正確なリポジトリ URL とコミット SHA を固定しています。

- **`linux`**: メインライン Linux カーネル (`kyf31` / `kyf39`)
- **`lk2nd`**: KYF31 と KYF39 で使うブートローダー（`/cache` ext4 `extlinux` 起動対応）。garaho2k 本体とは分けて扱います
- **`micromidp`** & **`micro-smaf-synth`**: J2ME / MIDP / KJX ランタイムおよびマイコン向け軽量 SMAF ソフトウェアシンセサイザ

---

## ライセンス

自作の部分は、特に記載がない限り [MIT](LICENSE) です。UI の多くと通信のデーモンは GPL-3.0-or-later、`ui/libbananui` は LGPL-3.0-or-later、Flash Lite プレーヤーは MIT OR Apache-2.0、自作の待ち受け Flash は CC BY 4.0 です。部分ごとの一覧と、まとめて配るときの条件は [`LICENSES.md`](LICENSES.md) にあります。
