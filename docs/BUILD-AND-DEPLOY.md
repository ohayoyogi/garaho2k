# ビルド・配置・検証ガイド

本書は、**Garaho2k** モノレポと [`versions.lock`](../versions.lock) に記載された外部リポジトリから、実機（KYF31 / KYF39）およびデスクトップエミュレータ向けの環境をビルド・配置する手順をまとめます。

---

## 1. ビルド環境（chroot ラッパ）

ホスト環境を汚さず再現性を保つため、[`tools/scripts/`](../tools/scripts/) の mount namespace 分離ラッパ（`unshare -m`）を使用します。各スクリプトはデフォルトで `garaho2k` の 1 つ上のディレクトリ（`G2K_WORKSPACE` で変更可）に chroot ツリーがある前提で動作します。

| スクリプト | 用途 |
|---|---|
| `tools/scripts/mm_chroot.sh` | Debian 12 (`amd64`) クロスビルド環境（カーネル、`lk2nd`、`subdisplay`、`micromidp`、`mmdebstrap`） |
| `tools/scripts/trixie_chroot.sh` | Debian 13 (`trixie` `armhf`) qemu-user 環境（`libbananui`, `shell`, `apps`, `clock`, `browser`, `callaudio`, `bananui-sysd`, `wroomd`） |
| `tools/scripts/rust_cross.sh` | Rust `armv7-unknown-linux-gnueabihf` クロスビルド環境（`ui/flashlite`） |
| `tools/scripts/amd64_chroot.sh` | Debian 13 (`trixie` `amd64`) 環境（デスクトップエミュレータ `emulator/`） |

---

## 2. コンポーネント別ビルド手順

### ホスト構文チェック・設定パッケージ
```sh
make check
make device-config   # out/debs/kyf31-config_<版>_all.deb を生成（KYF39 向けは DEVICE=kyf39）
```

### UI スタック & システムデーモン
```sh
# libbananui → shell → apps → clock → browser → callaudio → bananui-sysd → settings-daemons（upstream、versions.lock で固定）を依存順にビルド & インストール
make ui
# 単体テスト付き
make ui-test

# Debian パッケージ (.deb) 一式を out/debs/ に生成
make debs

# 背面 OLED サブ画面デーモン (静的 armhf バイナリ → out/kyf31-subdisplay。build-all.sh では ui 段で作る)
./system/subdisplay/build.sh

# wroomd (Rust)
make wroomd
```

[`scripts/build-ui.sh`](../scripts/build-ui.sh) は `system/sysd` をビルドし、既定の prefix では `/usr/local/sbin/bananui-sysd` にインストールします。一般ユーザーのセッションでは、この root デーモンがウェイクロックや機内モードなどの特権操作を引き受けます。

### Flash Lite プレーヤー & 自作待ち受け SWF
```sh
# upstream Ruffle を ui/ruffle-player に展開し patches/ruffle/*.patch を番号順に適用
make prepare-ruffle

# Flash Lite プレーヤーを armhf クロスビルド
make flashlite

# 自作待ち受け SWF (yozora, sora, hoshino, haguruma) の生成とテスト
make standby
```

### Debian `trixie` `armhf` rootfs の再生成
```sh
# mmdebstrap + rootfs/packages.txt + パッチ済み feedbackd・labwc・ModemManager + 設定パッケージ
# 初回は 3 つのパッケージも作る（ModemManager は qemu 下で 1 時間以上）。rootfs/out/ に残り、次からは再利用
make rootfs
# 既存の feedbackd .deb がある場合は FEEDBACKD_DEBS=/path/to/debs を指定して再ビルドを省略可能
```

### カーネル・`lk2nd`・`initramfs`・`micromidp`・libcamera・Mesa
外部リポジトリの固定コミットは [`versions.lock`](../versions.lock) を参照してください。取得は [`scripts/fetch-pinned.sh`](../scripts/fetch-pinned.sh) が行います（そのコミットだけを浅く取得）。`DEVICE` は `kyf31`（省略時）か `kyf39` です。

```sh
make kernel [DEVICE=kyf39]        # boot/linux[-kyf39] に取得、boot/build[-kyf39] にビルド（zImage dtbs modules、usb_f_fs.ko）
make rootfs-init initramfs        # initramfs（下記）
make cache-payload [DEVICE=...]   # boot/out/extlinux-DEV/ と .tar.gz（zImage-dtb、DEV.dtb、initramfs、extlinux.conf、SHA256SUMS）
make boot-image [DEVICE=...]      # boot/out/boot-mainline[-kyf39].img（3-2 の RAM 起動用）
make lk2nd [DEVICE=...]           # boot/out/lk2nd-DEV/ に lk2nd をビルドし AVB1 署名・検証
make micromidp                    # phoneME + linuxdev (Wayland, KDDI-P, mss) をビルドし /opt/micromidp にインストール
make libcamera                    # boot/src/libcamera-armhf.tgz
```

GPU（Adreno 304）を試すときだけ、パッチを当てた Mesa を作ります。画面も Flash も既定では CPU で描くので、普段は要らず、`build-all.sh` にも配布する一式にも入れません。

```sh
make mesa                         # patches/mesa を適用した Mesa を /usr/local/mesa-a304 にビルド・インストール（trixie 内、1〜2 時間）
FLASHLITE_GPU=1 flashlite-run ... # 端末で、GPU を使って Flash を動かす（Mesa が無ければ CPU で動く）
```

- **カーネル**: [`devices/msm8909/kernel.config`](../devices/msm8909/kernel.config) を `.config` にして `olddefconfig` 後にビルド（[`boot/build-kernel.sh`](../boot/build-kernel.sh)）。
  - KYF31: `qcom-msm8909-kyocera-kyf31.dtb`
  - KYF39: `qcom-msm8909-kyocera-kyf39.dtb`（`&pm8916_l17` は `3037500` uV を使用）
- **`initramfs`**: カーネルのビルド後に次の 2 段階で作ります。`KBUILD` はカーネルのビルド（`O=`）ディレクトリで、省略時は `boot/build`。
  1. `make rootfs-init KBUILD=...`: [`boot/fetch-busybox.sh`](../boot/fetch-busybox.sh) が `versions.lock` で固定した Debian 12 の `busybox-static` を `boot/dl/` に取得・照合し、[`boot/mk-rootfs-init.sh`](../boot/mk-rootfs-init.sh) が `mm_chroot.sh` 内で `boot/rootfs-init/` を作る（busybox とアプレットのリンク、静的リンクの `kyf31-pixcam`・`kyf31-sntp`・`kyf31-usbtelnet`、`kinj`、`kyf31-camera`、`ld7032.ko`）。
  2. `make initramfs KBUILD=...`（[`boot/mk-initramfs.sh`](../boot/mk-initramfs.sh)）: `boot/initramfs/` のスクリプトと残りのモジュール（`qcom_bam_dmux`・`rpmsg_wwan_ctrl`・venus、あれば `usb_f_fs.ko`）と、各機種のカメラの設定（`devices/kyocera-*/camera.conf` を `/etc/kyf31-camera/<機種>.conf` に）を加えて `boot/initramfs-kyf31.cpio.gz` を作る。両機種で同じ initramfs を使い、カメラの設定は起動時に DT の compatible で選ぶ。
  - `kyf31-services` は起動時に常にループバック（`lo`）を上げます。**USB telnet** はパスワードなしで root シェルを開くため、[`kyf31-usbtelnet`](../boot/device-tools/kyf31-usbtelnet.c) は `usb0` に待ち受けを限定し、ソケットフィルタで実際の受信デバイスを確認します。接続元のアドレスも USB ホストに割り当てたものに限ります。フィルタを設定できないときは待ち受けません。
  - **更新時**は手順 1 から作り直し、`/init`、`kyf31-usbtelnet`、`kyf31-services` を含む initramfs を一緒に更新してください。古い `/init` が `telnetd` を直接起動すると、端末内からも root シェルに接続できます。`kyf31-services` は旧形式を見つけるとカーネルログに警告を出し、起動を続けます。
- **`lk2nd`**: [`boot/build-lk2nd.sh`](../boot/build-lk2nd.sh)。署名鍵は lk2nd リポジトリの `certs/`（AOSP テスト鍵）。
- **rootfs への追加インストール**: [`scripts/install-rootfs.sh`](../scripts/install-rootfs.sh) が Flash Lite、wroomd、端末用スクリプト、ブラウザのラッパと設定、libcamera、Java アプリの起動用ファイル、録画に音を入れるための `snd-aloop` と ALSA の設定、ワンセグ用の `spidev`、`kyf31-isdbt`、セッションのデータ移行ツール `/usr/local/sbin/bananui-session-user` を rootfs に入れます。`snd-aloop` と `spidev` はカーネルのビルドから取ります（`KBUILD` で指定、省略時は `boot/build`）。`DEVICE=kyf39` では、KYF39 に無い部品のもの（`kyf31-isdbt`、`spidev`、`kyf31-touchwd`）を入れません。

### 一括ビルドと実機との比較
[`scripts/build-all.sh`](../scripts/build-all.sh) は、ビルド環境の作成から実機マニフェストとの比較までを順に実行します（qemu 下で数時間）。

```sh
tools/scripts/mk-build-env.sh     # (build-all の env 段) Debian 12 chroot、Rust、JDK 8 を versions.lock の版で作成
scripts/build-all.sh              # env rootfs ui wroomd flashlite micromidp libcamera kernel install pack initramfs payload lk2nd compare
FROM=kernel scripts/build-all.sh  # 途中から再開
GPU=1 scripts/build-all.sh        # GPU を試すための Mesa も作る
ONLY="ui install compare" scripts/build-all.sh   # 指定した段だけ
DEVICE=kyf39 scripts/build-all.sh # KYF39 向け（省略時は kyf31）
```

- 各段のログは `out/logs/NN-段.log`。
- `DEVICE` で変わるのは、設定パッケージ、カーネル、`/cache` の一式、`lk2nd` です。rootfs のツリーはワークスペースに 1 つなので、機種ごとに `G2K_WORKSPACE` を分けてください。`DEVICE=kyf39` では、実機との比較（compare）は行いません（マニフェストが KYF31 のもののため）。
- rootfs 段は `BUILD_TREE=1` で作ります。ヘッダとコンパイラを残し、[`rootfs/packages-buildtree.txt`](../rootfs/packages-buildtree.txt) の開発パッケージを加えたビルド用ツリーです（端末に入れる rootfs ではありません）。
- `make rootfs` が作る `out/rootfs-trixie-armhf.tar` は、**UI とアプリが入る前の中身**です。端末に入れるのは、pack 段（[`tools/scripts/pack-rootfs.sh`](../tools/scripts/pack-rootfs.sh)）が全部入れた後のツリーから作る `out/phone-rootfs-<機種>.tar` です。apt と cargo のキャッシュ、ホストから写した `resolv.conf` は除き、ホームディレクトリのパスが混ざっていれば止まります。今はまだコンパイラとヘッダも入っています。
- 最後の [`scripts/compare-deployed.sh`](../scripts/compare-deployed.sh) は [`docs/rootfs/deployed-manifest-20261207.txt`](rootfs/deployed-manifest-20261207.txt) と md5 を比べ、`SAME`/`DIFF`/`MISSING` を出します。ビルドパスや最適化レベルの違いでも `DIFF` になるため、実機との差は `nm -D` やカーネルの `.config` で確認します。
- 2026-12-10 の確認結果（新規ワークスペースでの通しビルド）: カーネル `.config` は実機と同一、`micromidp` はバイト一致。`extlinux.conf` と `initramfs` のスクリプトは一致。DTB の差は公開カーネルに含めない 2 点（DEBUG の sleep-trace ノード、OV8858 の link-frequencies）のみ。

### デスクトップエミュレータ
```sh
# Ubuntu 24.04（amd64）用の deb を out/debs/ に作る
make emulator-deb

# Debian 13（amd64）の chroot（rootfs-trixie-amd64）の中でビルドする
make emulator
```

`make emulator-deb` は、`garaho2k` の隣に Ubuntu 24.04 のビルド用ツリー `rootfs-noble-amd64`（約 1.2 GB）を初回だけ作ります。ホストには `git`、`make`、`sudo`、`curl`、`python3`、`mmdebstrap` が必要です。版はコミットの日時から決まります。

中身は `/usr/lib/garaho2k-emulator` にまとめ、PC 側のアプリやアイコンの設定とは分けています。Ubuntu 24.04 の `labwc`（0.7.1）は古く、文字入力の仕組みがないため、実機と同じ版と修正の `labwc` を同梱します（[`patches/labwc/build-private.sh`](../patches/labwc/build-private.sh)、入手元は `versions.lock`）。

J2ME の実行環境は、実機と同じ版の micromidp を PC 用（32 ビットの x86）にビルドしたものです（[`scripts/build-micromidp-pc.sh`](../scripts/build-micromidp-pc.sh)）。必要な 32 ビットのライブラリも同梱するので、PC に別アーキテクチャのパッケージは要りません。JDK 8 は、なければ `tools/scripts/mk-build-env.sh jdk8` で用意します。数分かかるので、できたものは `out/sources/` に残して使い回します。

最後に、PC に余計なものを足さないことを確かめ、通ったものだけを `out/debs/` に置きます。ルールは [`PACKAGING.md`](PACKAGING.md) にあります。

---

## 3. 実機への配置手順

0.1.0 では、端末用のできあがった一式は配りません。自分で作って入れます。`DEVICE=<機種> scripts/build-all.sh` が終わると、入れるものが次の場所にそろいます。

| 作られるもの（KYF31 / KYF39） | 使う場所 |
|---|---|
| `boot/out/lk2nd-<機種>/lk2nd-<機種>-signed.img` | 3-1。`boot` パーティション |
| `boot/out/boot-mainline.img` / `boot-mainline-kyf39.img` | 3-2。RAM から起動して確かめる |
| `out/phone-rootfs-<機種>.tar` | 3-3。`/data/local/trixie` |
| `out/kyf31-subdisplay` | 3-3。背面の画面 |
| `boot/out/extlinux-<機種>.tar.gz` | 3-3。`/cache` |

**買ったままの端末にこの順で最初から入れることは、まだ通して試していません。** 個々の手順は実機で行ったことがあります。保全のダンプの取り方と、元の Android への戻し方は `PHONE-INSTALL.md` と `PHONE-RESTORE.md` に書きます（準備中）。**ダンプを取る前に書き込まないでください。**

### 3-1. 初回のみ：`boot` パーティションへの `lk2nd` 書き込み（KEDL）
実機の eMMC 全体および `boot.img` の保全ダンプを取得した上で、KEDL モード（USB `0482:0a7f`）にて実行します。

```sh
sudo python3 tools/scripts/kyf31_flash_part.py boot <lk2nd-signed.img> \
    --expect <stock-boot.img> --write
```

- このスクリプトは GPT の LBA・セクタ数と現行 `boot` のチェックサム（`0xA7`）を照合し、一致しない場合は書き込まずに終了します。書き込み後も自動で読み戻し照合を行います。
- `modemst1/2`, `fsg`, `fsc`, `persist`, `cdt`, `aboot`, `sbl1` には絶対に書き込まないでください。

### 3-2. RAM ブート検証（`fastboot boot`）
`lk2nd` が fastboot（`18d1:d00d`）で待機している状態で、まず RAM ブートでカーネルと画面・USB ネットワーク（`172.16.42.1:23`）を確認します。

```sh
fastboot boot <boot-image.img>
python3 tools/scripts/kyf31_mlsh.py 'uname -a; tr "\0" " " < /proc/device-tree/model; echo'
```

- 起動失敗時は `lk2nd` に戻した状態で `fastboot oem ramoops console` → `fastboot get_staged ramoops.txt` で直前のカーネルログを回収できます（`fastboot oem log` は USB がハングするため使用しないでください）。

### 3-3. `/data/local/trixie` と `/cache/extlinux` の配置
最初に入れるときは、3-2 の RAM 起動で、USB の telnet がつながっている状態で行います。例は KYF39 です。

1. rootfs を流し込みます。tar は約 1.6 GB で、`/data` に置いてから広げる空きは無いので、直接広げます。`/data` には 2 GB ほどの空きが要ります。

   ```sh
   M='python3 tools/scripts/kyf31_mlsh.py'
   $M 'df -m /data; ls -d /data/local/trixie*'       # 空きと、まだ無いこと
   $M 'mkdir -p /data/local/trixie.new && rm -f /run/rootfs.rc
       (nc -l -p 9100 | tar -xpf - -C /data/local/trixie.new; echo $? > /run/rootfs.rc) > /run/rootfs.log 2>&1 &'
   nc -N 172.16.42.1 9100 < out/phone-rootfs-kyf39.tar
   $M -t 300 'until [ -e /run/rootfs.rc ]; do sleep 1; done; cat /run/rootfs.rc /run/rootfs.log; sync'   # 0 だけが出る
   ```

2. 端末ごとの ID を作り、名前を変えて使えるようにします。背面の画面のプログラムも置きます。

   ```sh
   $M 'N=/data/local/trixie.new; chroot $N /usr/bin/dbus-uuidgen > $N/etc/machine-id && mv $N /data/local/trixie && mkdir -p /data/local/kyf31'
   $M --push out/kyf31-subdisplay /data/local/kyf31/kyf31-subdisplay
   $M 'chmod 755 /data/local/kyf31/kyf31-subdisplay; sha256sum /data/local/kyf31/kyf31-subdisplay; sync'
   sha256sum out/kyf31-subdisplay                    # 上と同じ
   ```

3. 起動用の一式を `/cache` に置きます。**この手順は最初の 1 回だけです。** 次からは下の「通常の更新」を使います。

   ```sh
   $M --push boot/out/extlinux-kyf39.tar.gz /run/payload.tar.gz
   $M 'set -e
       for d in /sys/class/block/*; do grep -q "^PARTNAME=cache$" $d/uevent && dev=/dev/${d##*/}; done
       if grep -q "^$dev " /proc/mounts; then echo "already mounted"; exit 1; fi
       mkdir -p /run/kc; mount -t ext4 $dev /run/kc
       trap "cd /; sync; umount /run/kc; sync" EXIT
       if [ -e /run/kc/extlinux ]; then echo "already installed: use install-cache.sh"; exit 1; fi
       df -m /run/kc
       cd /run/kc; tar xzf /run/payload.tar.gz; sha256sum -c SHA256SUMS; rm SHA256SUMS; echo installed'
   $M 'grep mmcblk0p17 /proc/mounts || echo unmounted'   # installed のあと、unmounted と出ること
   ```

4. **再起動前に必ず** `/cache`（`mmcblk0p17`）を正常にアンマウントし、ext4 の `RECOVER` が残っていないことを確認します。lk2nd はジャーナルを回復できません。

#### 通常の更新

USB ネットワークの telnet とファイル転送を使います。payload の転送には Wi-Fi SSH も必要です。次は KYF31 の例です。機種を確認し、更新中は電源メニューを操作しないでください。

```sh
sh boot/mk-cache-payload.sh kyf31
installer=boot/standalone/out/install-cache.sh
"$installer" status
"$installer" boot/out/extlinux-kyf31.tar.gz
"$installer" status
```

PC 側は `/data/local/kyf31/deploy/` 配下に処理ごとのディレクトリを作り、端末側の `sh cache-update.sh` の終了値を返します。端末側は転送した tar の SHA-256 を確認し、`/run/kyf31-cache.lock` を取得してから未マウントの cache を `/run/kc` にマウントします。`status` のときだけ読み取り専用（`-o ro`）です。空き容量の事前判定は各ファイルの展開後のサイズを KiB 単位で切り上げ、合計に 256 KiB を加えた概算です。展開時には新世代全体が入る空きが必要です。

`/cache/.kyf31-update/` で必須の4ファイル、`SHA256SUMS` と設定を検証します。DTB の機種が端末の `/proc/device-tree/compatible` と違うとき、または機種が分からないときは、設定を変えずに 14 で止まります（`rollback` も同じ）。そのあと、同期した起動ファイルを `extlinux/` 直下の通常ファイルに移します。世代名は tar の SHA-256 の先頭16桁を使い、設定の `linux`、`initrd`、`fdt` だけを書き換えます。現設定を `extlinux.conf.prev` に保存してから、同一ファイルシステム上の1回の rename で `extlinux.conf` を置換します。初回更新では元の素の名前が前世代です。切り替え後は両設定が参照しない管理対象ファイルを削除します。旧方式の `/cache/extlinux.prev/` は容量不足時も自動削除しません。

**最初の更新の後は、カーネルなどのファイルを手で上書きしないでください。** 必ず `install-cache.sh` を使います。

- 起動に使うのは `zImage-dtb.<16桁>` のような世代名のファイルです。`zImage-dtb`、`initramfs.cpio.gz`、`<device>.dtb` を上書きしても、起動するものは変わりません。
- 最初の更新の直後は、この 3 つが前世代のファイルです。上書きすると戻り先が失われます。`status` と `rollback` はファイルの有無だけを見るので、中身の変化には気づきません。
- 2 回目の更新で、この 3 つは削除されます。

#### 終了値と失敗時の確認

| 終了値 | 意味と対処 |
|---|---|
| 0 | 処理完了。端末側の `unmounted` 表示を確認します。 |
| 2 / 10 | 引数不正 / tar の読み込み・転送チェック失敗。入力を確認します。 |
| 11 / 12 | ロック競合・終了処理中 / デバイス不明、既存マウント、マウント失敗。ほかの処理の終了を確認します。 |
| 13 / 14 | 容量・作業領域不足 / 展開、チェックサム、設定、参照ファイルの検証失敗、別の機種の一式。直前のログで対象を確認します。 |
| 15 / 16 | 書き込み・切り替え失敗 / 後始末・同期失敗。切り替え済みの場合もあるので `status` で確認します。 |
| 17 | アンマウント失敗または残存の疑い。**再起動禁止**。 |
| 18 | シグナルで中断。マウントと選択世代を確認します。 |
| 124 / 125 | 通信タイムアウト / 終了マーカー受信前の切断など。端末での完了は不明です。 |

`kyf31_mlsh: remote command failed with status N` は端末コマンドの終了値です。転送やスクリプト自体の検証で失敗した場合は更新処理に入っていないこともあります。**中断・通信断・アンマウント失敗時は再起動しないでください。** 端末シェルで `cat /proc/mounts` を読み、全マウント先と処理中のプロセスを確認します。使用中の処理が終わってから、例えば更新用のマウントが残っていれば `sync && umount /run/kc && sync` を実行します。失敗や別のマウント先に残存があれば停止します。強制終了でロックだけが残った場合は、所有処理の終了と未マウントを確認してから `rmdir /run/kyf31-cache.lock` します。

#### 前世代への復帰と RAM 起動

通常起動できなければ、lk2nd の待機状態から 3-2 の `fastboot boot <boot-image.img>` で同じ機種の既知の正常なイメージを RAM 起動し、USB 接続と `/data` を確認します。PC から次を実行します。通常起動中でも同じ操作ができます。

```sh
installer=boot/standalone/out/install-cache.sh
"$installer" status
# previous が目的の世代で、ファイル名が current と違う場合のみ実行
"$installer" rollback
"$installer" status
python3 tools/scripts/kyf31_mlsh.py 'cat /proc/mounts'
```

**`status` の `previous` と `current` のファイル名が同じなら、`previous` は戻り先になりません。** 指しているカーネルが同じなので、`rollback` しても前のカーネルには戻りません。設定の中身も同じなら何も変えずに 0 で、起動オプションなどが違えば何も変えずに 15 で終わります。手で作った `extlinux.conf.prev` がある端末では、最初の更新の前にこの状態になります。戻す必要があるときは、下の「復帰先がない」場合と同じように扱います。

`rollback` は両設定の参照先が空でない通常ファイルであることを確かめ、現設定と前設定を入れ替えます。前設定保存直後の中断では両設定が同じになることがあります。復帰先がなければ、現設定が有効な状態で既知の正常な payload を再適用します。最後に `current`、正常なアンマウント、全マウント先で cache が残っていないことを確認してから再起動します。

#### 動作の記録（ログ）を残す

新しく入れた端末では、カーネルのログを端末の中に残しません。急に落ちる、固まるなどの原因を調べるときだけ入れます。USB でつないだ PC から実行します。

```sh
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs on'      # 残す（その場で始まり、再起動しても続く）
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs status'  # 今の設定と使っている容量
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs off'     # やめる（残したものは消えない）
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs clear'   # 残したものを消す
```

| 場所 | 中身 |
|---|---|
| `/data/local/kyf31/kmsg/` | カーネルのログ全部。起動 8 回分、1 回につき最大 32 MB |
| `/data/local/kyf31/bootlog/` | 起動の約 20 秒後の状態（起動オプション、USB、電源、カーネルのログ）。4 回分 |
| `/cache/pstore/` | 前の起動の最後のログ（再起動の後）。`clear` では消えない |

カーネルのログには、Wi-Fi の MAC アドレスや、つないだアクセスポイントの MAC アドレスが入ります。人に渡す前に確かめてください。

**この設定ができる前から使っている端末は、「残す」のままです。** 設定が無く、`/data/local/kyf31/kmsg/` があれば、最初の起動で `on` と書き込みます。設定は `/data/local/kyf31/logs`（`on` か `off`）に入り、`/cache` や rootfs の更新では変わりません。

設定に関係なく残るもの: `/var/log/bananui/`（UI とデーモンのメッセージ。`user` のセッションの外からは読めない）、`/data/local/kyf31/subdisplay.log`（サブ画面のエラー。UI の起動ごとに書き直す）。`/data` をマウントできなかったときは、調べられるように `/cache/kyf31-mainline.log` に書きます。

ログを残しているときは、再起動の後に cache にも書きます。書くのは起動の約 20 秒後です。その間に電源が切れると lk2nd が cache を読めなくなるおそれがあるので、起動後 1 分ほどは電池を外したり、強制的に電源を切ったりしないでください。ロックを5秒待っても取れない場合やアンマウント失敗時はログにエラーを残し、自動再起動を中止します。

### 3-4. UI セッションのユーザー切り替え

既定の UI セッションは一般ユーザー（`phone`）です。`/etc/bananui/shell.ini` の `[session]` に `user=` が無ければ一般ユーザーで、`user=root` なら root で起動します。ただし `user=` が無くても、root の UI のデータ（`/root/.config/bananui` か `/root/.local/share/bananui-utils`）が残っている間は、データを移すまで root で起動し、その理由をカーネルログに記録します。一般ユーザーで起動するには、UI の rootfs に `kyf31-config` パッケージと上記の UI 一式・追加インストールの内容を配置し、`kyf31-session` を含む initramfs に更新します。`kyf31-config` の `postinst` が `phone` ユーザー（UID/GID 1100）を作ります。移行ツールには `python3` が必要です。一般ユーザーのセッションは既定で `seatd` を使います。

切り替え前に UI と関連デーモン（`smsd`、`calllogd`、`alarmd`、`umtprd` など）を停止し、UI の rootfs 内で root として実行します。

```sh
bananui-session-user status
bananui-session-user phone
```

`status` は移行対象と競合を表示します。`phone` はデータを同じファイルシステム内で移動し、最後に root 所有の `/etc/bananui/shell.ini` に `[session]` の `user=phone` を設定します。選択は起動時に一度だけ決まるので、再起動して反映します。コンポジターは labwc が既定で、同じ `[session]` セクションに `compositor=phoc` を書くと phoc を使います。これも起動時に決まり、一般ユーザーのセッションでも使えます。labwc や wlr-randr、セッションのファイルが無いときは phoc で起動します。

`seatd` が使えない場合は、同じ `[session]` セクションに `seat=noop` を追加して再起動できます。この場合は `video` と `input` の補助グループでデバイスにアクセスします。`kyf31-session` は一般ユーザーを選んでいても（`user=phone` か `user=` なし）、アカウントやホームの所有者、`setpriv`、`bananui-sysd`、選んだ seat の要件を確認できないと root に戻ります。理由はカーネルログ（`/dev/kmsg`）に記録され、`dmesg | grep kyf31-session` で確認できます。

root に切り戻すときも UI と関連デーモンを停止し、同じ rootfs 内で `bananui-session-user root` を実行して再起動します。ツールはジャーナルに沿ってデータを元の場所に戻し、`user=root` を設定します（`user=` が無いと一般ユーザーになるため）。緊急時は `/etc/bananui/shell.ini` の `[session]` を `user=root` にして再起動すれば root で起動します。この操作では移行済みのデータとその所有者はそのままです。

### 3-5. ランタイムディレクトリとログ

- `/run/bananui` はセッションユーザー所有の `XDG_RUNTIME_DIR`（モード `0700`）です。Wayland ソケットなどを置きます。
- `/run/bananui-sys` は root 所有の共有ランタイムディレクトリ（モード `0755`）です。`BANANUI_SYS_DIR` が指す場所で、`power-request`、`audio-request`、`camera-request`、`usb-request` の FIFO やカメラ・USB の状態を置きます。一般ユーザーのセッションでは `bananui-sysd` の `control` ソケットも置きます。
- `/var/log/bananui`（モード `0750`）には起動スクリプトが収集するデーモンなどのログを置きます。

---

## 4. リポジトリに含めないもの（端末固有・再配布不可データ）

以下のデータは本リポジトリには含めず、実機または手元の作業環境のみで管理します。

- モデム・WCNSS・Venus・GPU ファームウェア（実機の `modem` / `system` パーティションから読み込み専用で利用）
- 端末固有の EFS / 較正領域（`modemst1/2`, `fsg`, `fsc`, `persist`, `cdt`）および純正 eMMC ダンプ
- Wi-Fi 設定（`/data/local/kyf31/wifi/wpa_supplicant.conf`）および SSH 鍵
  - `kyf31-net` は root 所有の `wifi/`（0700）を chroot 内の `/var/lib/kyf31-wifi` に bind mount します。設定の保存時に、wpa_supplicant は同じディレクトリ内の一時ファイルを rename します。
  - 新しい設定が無い場合は、旧設定 `/data/local/kyf31/wpa_supplicant.conf` を一度コピーします。旧設定はそのまま残ります。どちらも無ければ、制御ソケットと `update_config=1` を指定した初期設定を作ります。
  - 一般ユーザーの設定アプリは [sysd の Wi-Fi リクエスト](../system/sysd/README.md)を使います。
- 第三者の SWF / JAR / KJX コンテンツ、外部音色データ、純正バイナリ由来のカメラ調整テーブル
