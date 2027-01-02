# garaho2k

garaho2k は、2000 年代の日本の携帯電話（ガラケー）の操作感とコンテンツ再生を再現するソフトウェアです。京セラの折りたたみ携帯電話 KYF31 と KYF39 を対象とし、メインライン Linux カーネルと Debian 13（`trixie` `armhf`）上で動作します。

現在のバージョンは 0.2.0（2027-01-02）です。開発の初期段階のため、一部の機能や手順に制限があります（詳細は [`CHANGELOG.md`](CHANGELOG.md) をご覧ください）。日常使いのスマートフォンの代替を目的としたものではありません。

> **緊急通報（110、118、119）には使用しないでください。** 生命や安全に関わる連絡には、必ず別の電話を使用してください。

## 主な機能

機種ごとの動作確認状況と制限事項は [`CHANGELOG.md`](CHANGELOG.md) にまとめています。

- 十字キー、ソフトキー、テンキーなどの物理キーによる操作
- かなのマルチタップ入力（トグル入力、`#` キーで逆送り）とかな漢字変換
- Flash Lite の待ち受け画面およびコンテンツの表示
- J2ME と EZ アプリ（KJX）の実行（動作はアプリによって異なります）および着メロ（SMAF）の再生
- 折りたたみの開閉に連動したスリープ、背面サブディスプレイ、着信ランプ、バイブレータへの対応
- カメラ、ブラウザ、画面録画
- ワンセグ（KYF31 のみ）

## 配布ファイル

[0.2.0 のリリースページ](https://github.com/ohayoyogi/garaho2k/releases/tag/v0.2.0) で、次のファイルを配布しています。

- `garaho2k-emulator_0.2.0_ubuntu24.04_amd64.deb`: Ubuntu 24.04（amd64）向けのデスクトップエミュレータです。PC 上で garaho2k の画面を表示し、アプリを動かせます。
  - モデムとバッテリーはシミュレーションで、実際の通話や SMS の送受信は行いません（J2ME アプリの通信は PC のネットワークを使用します）。
  - ワンセグ（テレビ）とブラウザは含まれていません。
- `SHA256SUMS`: 上記ファイルの SHA-256 チェックサムです。

携帯電話向けのビルド済みイメージは配布していません。ソースコードからビルドしてインストールしてください。

## エミュレータのインストールとアンインストール

携帯電話がなくても、Ubuntu 24.04（amd64）の PC で garaho2k を試せます。`.deb` パッケージが追加するのはエミュレータ本体と依存ライブラリのみで、ログイン画面や他アプリの設定は変更しません（方針の詳細は [`docs/development/packaging.md`](docs/development/packaging.md) をご覧ください）。

### 配布パッケージからのインストール

[0.2.0 のリリースページ](https://github.com/ohayoyogi/garaho2k/releases/tag/v0.2.0) から `garaho2k-emulator_0.2.0_ubuntu24.04_amd64.deb` と `SHA256SUMS` をダウンロードし、保存先ディレクトリで実行します。

```sh
sha256sum -c SHA256SUMS
```

`OK`（または `完了`）と表示されたら、インストールして起動します。それ以外の場合は、ファイルをダウンロードし直してください。

```sh
sudo apt install ./garaho2k-emulator_0.2.0_ubuntu24.04_amd64.deb
bananui-emu
```

### ソースコードからのビルドとインストール

ビルドには `git`、`make`、`sudo`、`curl`、`python3`、`mmdebstrap` が必要です。

```sh
sudo apt install git make sudo curl python3 mmdebstrap
```

次のコマンドを順に実行すると、ソースコードを取得して `out/debs/` に `.deb` パッケージを生成し、インストールして起動します（初回のみ、ビルド用と検証用の Ubuntu 環境約 2 GB を `garaho2k` と同階層に作成します）。

```sh
git clone https://github.com/ohayoyogi/garaho2k.git
cd garaho2k
make emulator-deb
sudo apt install ./out/debs/garaho2k-emulator_*_amd64.deb
bananui-emu
```

### アンインストール

```sh
sudo apt autoremove --purge garaho2k-emulator
```

設定やメッセージは `~/.local/share/bananui-emu` に残ります。不要な場合は手動で削除してください。

## エミュレータの使い方と制限事項

### 操作方法とデータ保存先

画面と携帯電話のキーが 1 つのウィンドウに表示されます。終了するには、ウィンドウや起動元ターミナルを閉じるか、ターミナルで `Ctrl+C` を押します。

- 設定やメッセージは `~/.local/share/bananui-emu` に保存されます。
- エミュレータ内で使うファイルは `~/.local/share/bananui-emu/data/bananui-utils/files/` にコピーします。
- `.swf` ファイルは「データフォルダ」から開いて再生します。操作メニュー（`F1`）の「待受に設定」で、待ち受け画面にも使えます。同梱の待ち受け用 Flash は「待受の見本」にあります。
- 画面録画（`F5`）を使う場合は `sudo apt install ffmpeg wf-recorder` を実行してください。

2 ウィンドウ表示や着信・SMS のシミュレーションなど、詳しい使い方は [`emulator/README.md`](emulator/README.md) をご覧ください。

### キー対応表

| 携帯電話のキー | PC のキー |
|---|---|
| 十字キー / 決定 | 矢印キー / Enter |
| 左右のソフトキー | F1 / F2 |
| メール / ブラウザ | F3 / F4 |
| クリア | BackSpace |
| 通話 / 終話（待ち受けに戻る） | F9 / F10 |
| `0`〜`9` | 数字キー |
| `*` / `#` | F11 / F12（テンキーの `*` / `/` も使用可能） |

### 制限事項

- データ保存先（`~/.local/share/bananui-emu`）以外のホームディレクトリ内ファイルは、エミュレータから内容の読み取り・書き換え・移動・削除ができません（権限・日時の操作および画面・音声サーバーとの通信は対象外）。
- すべての Flash Lite 作品、J2ME アプリ、EZ アプリの動作を保証するものではありません。
- キー割り当てと待ち受け画面の初期設定は KYF31 向けです。

## 携帯電話（KYF31 / KYF39）へのインストールと復元

実機への導入・復元手順は次のガイドにまとめています。

- [初回インストール手順](docs/guides/install.md)（最初にご覧ください）
- [ブートローダー（lk2nd）の準備と復元（KYF31 / KYF39）](docs/guides/bootloader-msm8909.md)
- [復元とアンインストール手順](docs/guides/restore.md)
- [ビルド・デプロイ・検証ガイド](docs/development/build-and-deploy.md)

0.1.0 または 0.1.1 をインストール済みの携帯電話を更新する手順は、「[プログラムも更新する場合](docs/development/build-and-deploy.md#プログラムも更新する場合)」をご覧ください。

> インストール手順では、端末の `boot` パーティションをブートローダー lk2nd に置き換えるため、復元するまで純正 Android は起動しなくなります。Android のデータを消去する処理は含まれませんが、失敗すると端末が起動不能になったりデータを失ったりするおそれがあります。購入時のままの端末でインストールから純正 Android への復元までを一貫して行う手順はまだ検証されていないため、起動不能やデータ消失が起きても問題のない端末でお試しください。

## ビルド

ビルドには `tools/scripts/` のラッパーを使い、mount namespace を分離した chroot 環境で実行します。詳細は [`docs/development/build-and-deploy.md`](docs/development/build-and-deploy.md) をご覧ください。

```sh
# 利用可能なターゲット一覧
make help

# ホスト側でのスクリプト構文チェックと設定パッケージ生成テスト
make check

# UI・システムデーモン一式のビルドと単体テスト（trixie armhf chroot）
make ui-test

# deb パッケージ一式の生成（out/debs/）
make debs

# Ruffle（Flash ランタイム）のソース展開とパッチ適用
make prepare-ruffle
# Flash Lite プレーヤーのクロスビルド
make flashlite

# Ubuntu 24.04（amd64）向けエミュレータの deb パッケージ生成（out/debs/）
make emulator-deb

# Debian trixie armhf rootfs アーカイブの再生成
make rootfs
```

## リポジトリ構成

主なファイルとディレクトリは次のとおりです。詳細は [`docs/architecture/repository-layout.md`](docs/architecture/repository-layout.md) をご覧ください。

```text
garaho2k/
├── Makefile        # ビルドと検証のエントリポイント
├── VERSION         # バージョン番号
├── versions.lock   # 外部リポジトリと upstream コミット SHA の固定
├── LICENSES/       # ライセンス本文
├── boot/           # initramfs、ブートイメージ、端末向け補助ツール
├── rootfs/         # Debian trixie armhf rootfs 構築レシピと照合ベースライン
├── devices/        # 機種ごとの設定とカーネル設定
├── system/         # ハードウェアと通信のデーモン
├── ui/             # UI ツールキット、シェル、アプリ、ブラウザ、Flash Lite
├── patches/        # upstream ソフトウェアに対するパッチ列
├── scripts/        # 一括ビルド、deb 生成、初回インストールのスクリプト
├── tools/          # ホスト側 chroot、署名、書き込み、撮影・テスト支援ツール
├── emulator/       # PC 向けエミュレータ
└── docs/           # ドキュメント（guides / architecture / development / releases）
```

## 関連リポジトリ

カーネル、ブートローダー、別リポジトリで管理しているランタイムは本リポジトリに含めず、`versions.lock` で URL とコミット SHA を固定しています。配布物のソースコードは、`v0.2.0` タグおよび `versions.lock` が参照するリポジトリ・ファイルから入手できます。

- [`linux-msm8909`](https://github.com/ohayoyogi/linux-msm8909): KYF31 / KYF39 向けメインライン Linux カーネル
- [`lk2nd`](https://github.com/ohayoyogi/lk2nd): KYF31 / KYF39 向けブートローダー
- [`micromidp`](https://github.com/ohayoyogi/micromidp): J2ME / MIDP / KJX ランタイム
- [`micro-smaf-synth`](https://github.com/ohayoyogi/micro-smaf-synth): 軽量 SMAF ソフトウェアシンセサイザ

## ドキュメント

全体の案内は [`docs/README.md`](docs/README.md) にまとめています。

- [`CHANGELOG.md`](CHANGELOG.md) — 機能ごとの動作確認状況、制限事項、注意事項
- [`docs/guides/install.md`](docs/guides/install.md) — 携帯電話への初回インストール手順
- [`docs/guides/bootloader-msm8909.md`](docs/guides/bootloader-msm8909.md) — KYF31 / KYF39 のブートローダー（lk2nd）の準備と復元
- [`docs/guides/restore.md`](docs/guides/restore.md) — ロールバック、garaho2k の削除、Android への復元手順
- [`docs/architecture/overview.md`](docs/architecture/overview.md) — 全体設計とアーキテクチャ概要
- [`docs/architecture/bootloader-spec.md`](docs/architecture/bootloader-spec.md) — ブートローダー要件仕様（他機種対応向け）
- [`docs/architecture/repository-layout.md`](docs/architecture/repository-layout.md) — リポジトリ構成、パッチ列、外部リポジトリ一覧
- [`docs/development/build-and-deploy.md`](docs/development/build-and-deploy.md) — ビルド、実機デプロイ、運用・検証ガイド
- [`docs/development/packaging.md`](docs/development/packaging.md) — デスクトップ向けパッケージング方針
- [`docs/development/releasing.md`](docs/development/releasing.md) — リリース手順
- [`emulator/README.md`](emulator/README.md) — PC エミュレータの詳細（英語）
- [`LICENSES.md`](LICENSES.md) — コンポーネント別ライセンス一覧

## ライセンス

独自に作成した部分は特記がない限り [MIT](LICENSE) です。UI の多くと通信デーモンは GPL-3.0-or-later、`ui/libbananui` は LGPL-3.0-or-later、Flash Lite プレーヤーは MIT OR Apache-2.0、自作の待ち受け用 Flash は CC BY 4.0 です。

各コンポーネントのライセンスと再配布条件は [`LICENSES.md`](LICENSES.md)、ライセンス本文は `LICENSES/` をご覧ください。
