# KYF31 の Debian rootfs を作る

`/data/local/trixie`（Debian 13 trixie armhf）を、Debian とこのリポジトリだけから作るスクリプト。
実機の中身の記録と照合の材料は `../docs/rootfs/`。

## 使い方

Debian のホストで、root で動かす。mmdebstrap 1.3 以上と、armhf の qemu-user binfmt が要る。
ふだんはリポジトリの一番上で `make rootfs` を使う。`tools/scripts/mm_chroot.sh` のビルド用 chroot（Debian 12、`tools/scripts/mk-build-env.sh` が作る）には両方ある。

```sh
make rootfs                           # out/rootfs-trixie-armhf.tar
mkdir t && sudo tar -C t -xf out/rootfs-trixie-armhf.tar
rootfs/compare-rootfs.sh t            # 実機の記録（docs/rootfs）と比べる
```

| スクリプト・ファイル | すること |
|---|---|
| `mk-rootfs.sh OUT.tar` | 全体。feedbackd が無ければ先に作り、kyf31-config を作ってから mmdebstrap |
| `mk-feedbackd.sh [OUT]` | Debian の feedbackd 0.8.2-1 のソースに `../patches/feedbackd/debian-patches` を当てて armhf の .deb を作る（使い捨ての chroot、qemu で 20 分ほど） |
| `[DEVICE=kyf39] mk-kyf31-config.sh [OUT]` | `kyf31-config_<版>_all.deb`（版は `../VERSION`）。中身は下の表。`devices/common` のファイルを入れ、`devices/kyocera-DEVICE` に同じパスのファイルがあればそちらを使う。feedbackd のテーマは `kyocera,DEVICE.json` の名前で入れる |
| `mk-labwc.sh`、`mk-modemmanager.sh` | `mk-feedbackd.sh` と同じように、パッチを当てた labwc と ModemManager の armhf の .deb を作る（ModemManager は qemu で 1 時間以上） |
| `customize.sh` | mmdebstrap の customize hook。ホスト名（`DEVICE`）、時間帯 Asia/Tokyo、空の machine-id、sources.list |
| `compare-rootfs.sh TREE` | TREE のパッケージ一覧と、パッケージに属さないファイルを作り、実機の記録と比べる（版は比べない） |
| `packages.txt` | 入れるパッケージ。実機の `apt-mark showmanual` から feedbackd の 3 つを抜き、udev を足したもの |
| `packages-build.txt` | `packages.txt` のうち、ビルドにしか使わないもの（記録だけ。まだ抜いていない） |

### 版
版は固定しない。いまの trixie の最新が入る。実機で動作確認したときの版は `../docs/rootfs/packages-20261207.tsv` にあるが、要件ではない。
同じ版で作り直したいとき（新しい版で動かなくなり、切り分けたいときなど）だけ
`SNAPSHOT=20261124T000000Z` のように snapshot.debian.org の時点を指定する。

### 実機の rootfs と同じにしたこと
- ドキュメント、man、翻訳、ヘッダー、`/usr/lib/gcc`、`/usr/lib/llvm-19` は、dpkg の path-exclude で入れない（実機の rootfs の写しで除いたものに合わせるため）。copyright のファイルは残す。
- 実機の rootfs にはビルド用のパッケージ（コンパイラ、`-dev`）も入っているので、パッケージとしては入れる。中のヘッダーなどは上のとおり入れない（`BUILD_TREE=1` のときだけ残す）。

## kyf31-config パッケージ

元に `../` がないものは、`../devices/common/` からの相対パス。

| 置き場所 | 元 |
|---|---|
| `/etc/bananui/shell.ini` | `../devices/kyocera-DEVICE/config-pkg/etc/bananui/shell.ini`（機種ごと。KYF31 のものは実機のもので、機内モードだけ off） |
| `/etc/bananui/home.ini` | `config-pkg/etc/bananui/home.ini`（実機のもの） |
| `/etc/bananui/input-method.ini` | `config-pkg/etc/bananui/input-method.ini`（右ソフトキーで後変換） |
| `/etc/gai.conf` | `config-pkg/gai.conf`（IPv4 を優先）を `/etc/gai.conf.kyf31` に置き、`/etc/gai.conf` はそれへの symlink。Debian のものは `/etc/gai.conf.debian` に divert |
| `/etc/umtprd/umtprd.conf` | `../boot/initramfs/umtprd.conf`。gai.conf と同じく `.kyf31` と symlink |
| `/etc/libinput/local-overrides.quirks` | `../boot/initramfs/local-overrides.quirks` |
| `/etc/asound.conf` | `../patches/feedbackd/sound/asound.conf` |
| `/etc/udev/rules.d/90-feedbackd.rules` | `udev/90-feedbackd.rules` |
| `/etc/udev/rules.d/80-bananui-touchpad-off.rules` | `../devices/kyocera-kyf31/config-pkg/`（bananui-shell の `data/` の写し。KYF31 だけ） |
| `/usr/share/feedbackd/themes/kyocera,DEVICE.json` | `feedbackd/theme.json` |
| `/usr/local/share/dbus-1/services/org.sigxcpu.Feedback.service` | `../patches/feedbackd/sound/`（feedbackd を KYF31_SOUND=ring で起動） |

`/etc` のファイルは conffile なので、実機で書き換えた設定はパッケージの更新で消えない。

## rootfs に入れないもの

- **自作のプログラム**（/usr/local、/opt）：各リポジトリでビルドして rootfs の上に入れる
  （`../docs/BUILD-AND-DEPLOY.md`、`../boot/standalone/out/apps/`）。D-Bus のポリシー、アイコン、
  `/etc/default/wroomd` もそちらで入る。
- **起動のたびに initramfs が書くもの**：`/etc/bananui/phoc-kyf31.ini`、`/etc/xkb/`、
  `/usr/share/X11/xkb/symbols/kyf31`、`keycodes/evdev` への 1 行。
- **ファームウェア**：rootfs には無い。起動時に、端末のモデムパーティション（p1）を
  `/usr/lib/firmware` に読み取り専用で mount している。
- **端末ごとのデータ**：ssh のホスト鍵（dropbear が初回に作る）、`/root/.ssh/authorized_keys`、
  Wi-Fi の設定（`/data/local/kyf31/wifi/`、rootfs の外）、モデムの EFS の写し、
  SMS・通話履歴・連絡先・アラーム（`/var/lib/bananui`、`/var/lib/wroomd`）、machine-id。
  入れ替えるとき、SMS 経路のバックアップと復元マーカーがある場合は次回起動での照合に必要なので、
  `/var/lib/bananui-modem` を所有者・権限ごと移す（root、ディレクトリ 0700、ファイル 0600）。
  実機に入れるときに machine-id を作る（`scripts/first-install.py` は `/proc/sys/kernel/random/uuid` から作る）。

## まだ無いもの

- 使っている実機の rootfs を新しいものと入れ替えるスクリプト（初めて入れるときのものは
  `../scripts/first-install.py`、手順は `../docs/PHONE-INSTALL.md`）。広げると約 1.8 GB で、
  /data は 4 GB なので、古いものと並べて置くと余裕が少ない。入れ替えるときは、上の「端末ごとのデータ」を移す。
- ビルド用のパッケージを除いた、実機用だけの rootfs（`packages-build.txt`）。除くと、
  それらが依存で入れていた共有ライブラリが足りなくなるので、先にパッケージ名を明示しておく必要がある。

## ModemManager

既定のモデムバックエンドは ModemManager（以下 MM）。`mk-rootfs.sh` が
`rootfs/mk-modemmanager.sh` で armhf のパッケージを作り、rootfs に入れる
（labwc も `rootfs/mk-labwc.sh` で同じ）。すでにある rootfs に入れるときは、
対象の trixie rootfs 内で次の 2 つを同時にインストールする。

```sh
apt install ./modemmanager_1.24.2-2+kyf31.3_armhf.deb ./libmm-glib0_1.24.2-2+kyf31.3_armhf.deb
```

`scripts/build-ui.sh` と `scripts/install-rootfs.sh` で shim とネットワーク
ヘルパーを入れる。後者は D-Bus のサービス定義も配置し、起動順序をブート
スクリプトに任せる。ビルド成果物がそろっていれば 3 ファイルまとめて
配置する。既定は MM だが、MM 本体・shim・ネットワークヘルパーの
うち実行できないものがあれば、wroomd で起動する。

wroomd を使うには、システムの `/etc/bananui/shell.ini`（root 所有）に以下を
追加して再起動する。`backend=mm` に変えるか追加した行を消して再起動すると、MM に戻る。

```ini
[modem]
backend=wroomd
```

元の SMS 経路の
バックアップと復元マーカーは root 専用（0700）の `/var/lib/bananui-modem`
に置く。wroomd の起動前に現在の経路を照合し、一致すればマーカーを削除する。
不一致なら復元・照合し、マーカーを残して次回起動時にも確認する。モデムが
変更を書き込めるように、復元後は再起動や電源オフまで約 3 分待つ。
