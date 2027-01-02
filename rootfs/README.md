# Debian rootfs の構築（KYF31 / KYF39）

端末の `/data/local/trixie`（Debian 13 `trixie` `armhf`）を、Debian 公式リポジトリと本リポジトリのみから構築するスクリプト群です。照合用のベースライン記録は [`reference/`](reference/README.md) にあります。

## 使い方

Debian ホスト上で root 権限（`mmdebstrap` 1.3 以降および `armhf` 用 `qemu-user` binfmt が必要）で実行します。通常はリポジトリルートから `make rootfs` を実行します（`tools/scripts/mm_chroot.sh` のビルド用 chroot に必要ツールが揃っています）。

```sh
make rootfs                           # out/rootfs-trixie-armhf.tar を生成
mkdir t && sudo tar -C t -xf out/rootfs-trixie-armhf.tar
rootfs/compare-rootfs.sh t            # ベースライン記録（rootfs/reference/）と照合
```

### スクリプト・ファイル一覧

| ファイル | 役割 |
|---|---|
| `mk-rootfs.sh OUT.tar` | rootfs 全体の構築。パッチ済みパッケージと `kyf31-config` を用意してから `mmdebstrap` を実行 |
| `mk-feedbackd.sh [OUT]` | Debian `feedbackd 0.8.2-1` に `../patches/feedbackd/debian-patches` を適用し `armhf` `.deb` をビルド（qemu 下で約 20 分） |
| `mk-labwc.sh`、`mk-modemmanager.sh` | パッチ済み `labwc`・`ModemManager` の `armhf` `.deb` をビルド（`ModemManager` は qemu 下で 1 時間以上） |
| `[DEVICE=kyf39] mk-kyf31-config.sh [OUT]` | 設定パッケージ `kyf31-config_<版>_all.deb` を生成（バージョンは `../VERSION`）。`devices/common` をベースに `devices/kyocera-<機種>` で上書きし、feedbackd テーマを `kyocera,<機種>.json` として収録 |
| `customize.sh` | `mmdebstrap` の customize hook（ホスト名、タイムゾーン `Asia/Tokyo`、空の `machine-id`、`sources.list`） |
| `compare-rootfs.sh TREE` | パッケージ一覧と未所有ファイル一覧を生成し、`reference/` の記録と照合（バージョン番号は比較しない） |
| `packages.txt` | 導入パッケージ一覧（`feedbackd` 系を除き `udev`・`seatd`・`wlr-randr` を追加） |
| `packages-build.txt` | `packages.txt` のうちビルド専用パッケージの一覧 |

### パッケージバージョンの扱い

パッケージバージョンは固定せず、ビルド時点の `trixie` 最新版を取得します。特定の過去時点で再現して原因を切り分けたい場合のみ、`SNAPSHOT=20261124T000000Z` のように `snapshot.debian.org` のタイムスタンプを指定してください。

### 容量削減オプション

- 通常ビルドでは `dpkg` の `path-exclude` によりドキュメント、man、翻訳、ヘッダ、`/usr/lib/gcc`、`/usr/lib/llvm-19` を除外します（`copyright` ファイルは残します）。
- `BUILD_TREE=1` を指定した場合のみ、ビルド用ツリーとしてヘッダ類を残します。

## `kyf31-config` パッケージの内容

元パスに `../` がないものは `../devices/common/` からの相対パスです。`/etc` 配下は conffile のため、端末上での設定変更はパッケージ更新で上書きされません。

| 配置先 | ソース |
|---|---|
| `/etc/bananui/shell.ini` | `../devices/kyocera-DEVICE/config-pkg/etc/bananui/shell.ini` |
| `/etc/bananui/home.ini` | `config-pkg/etc/bananui/home.ini` |
| `/etc/bananui/input-method.ini` | `config-pkg/etc/bananui/input-method.ini` |
| `/etc/gai.conf` | `config-pkg/gai.conf`（IPv4 優先）を `/etc/gai.conf.kyf31` に配置しシンボリックリンク（Debian 既定は `.debian` へ divert） |
| `/etc/umtprd/umtprd.conf` | `../boot/initramfs/umtprd.conf`（`gai.conf` と同様に divert） |
| `/etc/libinput/local-overrides.quirks` | `../boot/initramfs/local-overrides.quirks` |
| `/etc/asound.conf` | `../patches/feedbackd/sound/asound.conf` |
| `/etc/udev/rules.d/90-feedbackd.rules` | `udev/90-feedbackd.rules` |
| `/etc/udev/rules.d/80-bananui-touchpad-off.rules` | `../devices/kyocera-kyf31/config-pkg/`（KYF31 のみ） |
| `/usr/share/feedbackd/themes/kyocera,DEVICE.json` | `feedbackd/theme.json` |
| `/usr/local/share/dbus-1/services/org.sigxcpu.Feedback.service` | `../patches/feedbackd/sound/` |

## ベース rootfs に含めないもの

- **garaho2k 本体のプログラム群**（`/usr/local`、`/opt`）: [ビルド・デプロイ・検証ガイド](../docs/development/build-and-deploy.md) の手順でビルドして追加インストールします（D-Bus ポリシー、アイコンを含む）。
- **起動時に initramfs が生成するファイル**: `/etc/xkb/`、`/usr/share/X11/xkb/symbols/kyf31`、`keycodes/evdev` 追記。
- **ファームウェア**: 起動時に端末の `modem` パーティション（p1）を `/usr/lib/firmware` へ読み取り専用マウントします。
- **端末固有データ**: dropbear ホスト鍵、`/root/.ssh/authorized_keys`、Wi-Fi 設定（`/data/local/kyf31/wifi/`）、モデム EFS コピー、ユーザーデータ（`/var/lib/bananui`）、モバイルデータの既定 APN（`/etc/default/bananui-modem`。0.1.1 以前は `/etc/default/wroomd`）、`machine-id`（初回インストール時に `scripts/first-install.py` が生成）。

## モデムサービス（ModemManager）

`mk-rootfs.sh` がパッチ済み ModemManager を組み込みます。既存の rootfs へ手動導入する場合は、rootfs 内で 2 パッケージを同時にインストールしてください。

```sh
apt install ./modemmanager_1.24.2-2+kyf31.3_armhf.deb ./libmm-glib0_1.24.2-2+kyf31.3_armhf.deb
```

ModemManager 本体・`bananui-login1-shim`・`bananui-mm-net` のいずれかが欠けている場合、モバイル通信機能なしで起動し、不足しているファイル名をカーネルログ（`dmesg`）に記録します。`/etc/bananui/shell.ini` に 0.1.1 以前の設定 `[modem] backend=wroomd` がある場合は無視され、その旨がカーネルログに記録されます。

## 既知の制限

- 稼働中端末の rootfs をデータを保持したまま丸ごと入れ替える自動スクリプトは用意していません（初回導入は `scripts/first-install.py` を使用。手動で入れ替える場合は上記の端末固有データを退避・復元してください）。
- `packages.txt` にはビルド用パッケージ（`packages-build.txt`）が含まれたままです。これらを除外した軽量ランタイム専用 rootfs を作る場合は、間接依存している共有ライブラリを明示追加する必要があります。
