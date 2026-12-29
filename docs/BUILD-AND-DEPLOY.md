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
make device-config   # out/debs/kyf31-config_1.0_all.deb を生成（KYF39 向けは DEVICE=kyf39）
```

### UI スタック & システムデーモン
```sh
# libbananui → shell → apps → clock → browser → callaudio → subdisplay → bananui-sysd → settings-daemons（upstream、versions.lock で固定）を依存順にビルド & インストール
make ui
# 単体テスト付き
make ui-test

# Debian パッケージ (.deb) 一式を out/debs/ に生成
make debs

# 背面 OLED サブ画面デーモン (静的 armhf バイナリ → out/kyf31-subdisplay)
./system/subdisplay/build.sh

# wroomd (Rust)
make wroomd
```

[`scripts/build-ui.sh`](../scripts/build-ui.sh) は `system/sysd` をビルドし、既定の prefix では `/usr/local/sbin/bananui-sysd` にインストールします。一般ユーザーのセッションでは、この root デーモンがウェイクロックや機内モードなどの特権操作を引き受けます。

### Flash Lite プレーヤー & 自作待ち受け SWF
```sh
# upstream Ruffle を ui/ruffle-player に展開し patches/ruffle/*.patch (16 枚) を適用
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

### カーネル・`lk2nd`・`initramfs`・Mesa・`micromidp`・libcamera
外部リポジトリの固定コミットは [`versions.lock`](../versions.lock) を参照してください。取得は [`scripts/fetch-pinned.sh`](../scripts/fetch-pinned.sh) が行います（そのコミットだけを浅く取得）。`DEVICE` は `kyf31`（省略時）か `kyf39` です。

```sh
make kernel [DEVICE=kyf39]        # boot/linux[-kyf39] に取得、boot/build[-kyf39] にビルド（zImage dtbs modules、usb_f_fs.ko）
make rootfs-init initramfs        # initramfs（下記）
make cache-payload [DEVICE=...]   # boot/out/extlinux-DEV/ と .tar.gz（zImage-dtb、DEV.dtb、initramfs、extlinux.conf、SHA256SUMS）
make lk2nd [DEVICE=...]           # boot/out/lk2nd-DEV/ に lk2nd をビルドし AVB1 署名・検証
make mesa                         # patches/mesa を適用した Mesa を /usr/local/mesa-a304 にビルド・インストール（trixie 内、約 2 時間）
make micromidp                    # phoneME + linuxdev (Wayland, KDDI-P, mss) をビルドし /opt/micromidp にインストール
make libcamera                    # boot/src/libcamera-armhf.tgz
```

- **カーネル**: [`devices/msm8909/kernel.config`](../devices/msm8909/kernel.config) を `.config` にして `olddefconfig` 後にビルド（[`boot/build-kernel.sh`](../boot/build-kernel.sh)）。
  - KYF31: `qcom-msm8909-kyocera-kyf31.dtb`
  - KYF39: `qcom-msm8909-kyocera-kyf39.dtb`（`&pm8916_l17` は `3037500` uV を使用）
- **`initramfs`**: カーネルのビルド後に次の 2 段階で作ります。`KBUILD` はカーネルのビルド（`O=`）ディレクトリで、省略時は `boot/build`。
  1. `make rootfs-init KBUILD=...`: [`boot/fetch-busybox.sh`](../boot/fetch-busybox.sh) が `versions.lock` で固定した Debian 12 の `busybox-static` を `boot/dl/` に取得・照合し、[`boot/mk-rootfs-init.sh`](../boot/mk-rootfs-init.sh) が `mm_chroot.sh` 内で `boot/rootfs-init/` を作る（busybox とアプレットのリンク、静的リンクの `kyf31-pixcam`・`kyf31-sntp`・`kyf31-usbtelnet`、`kinj`、`kyf31-camera`、`ld7032.ko`）。
  2. `make initramfs KBUILD=...`（[`boot/mk-initramfs.sh`](../boot/mk-initramfs.sh)）: `boot/initramfs/` のスクリプトと残りのモジュール（`qcom_bam_dmux`・`rpmsg_wwan_ctrl`・venus、あれば `usb_f_fs.ko`）を加えて `boot/initramfs-kyf31.cpio.gz` を作る。
  - `kyf31-services` は起動時に常にループバック（`lo`）を上げます。**USB telnet** はパスワードなしで root シェルを開くため、[`kyf31-usbtelnet`](../boot/device-tools/kyf31-usbtelnet.c) は `usb0` に待ち受けを限定し、ソケットフィルタで実際の受信デバイスを確認します。接続元のアドレスも USB ホストに割り当てたものに限ります。フィルタを設定できないときは待ち受けません。
  - **更新時**は手順 1 から作り直し、`/init`、`kyf31-usbtelnet`、`kyf31-services` を含む initramfs を一緒に更新してください。古い `/init` が `telnetd` を直接起動すると、端末内からも root シェルに接続できます。`kyf31-services` は旧形式を見つけるとカーネルログに警告を出し、起動を続けます。
- **`lk2nd`**: [`boot/build-lk2nd.sh`](../boot/build-lk2nd.sh)。署名鍵は lk2nd リポジトリの `certs/`（AOSP テスト鍵）。
- **rootfs への追加インストール**: [`scripts/install-rootfs.sh`](../scripts/install-rootfs.sh) が Flash Lite、wroomd、端末用スクリプト、ブラウザのラッパと設定、libcamera、Java アプリの起動用ファイル、録画に音を入れるための `snd-aloop` と ALSA の設定、ワンセグ用の `spidev`、`kyf31-isdbt`、セッションのデータ移行ツール `/usr/local/sbin/bananui-session-user` を rootfs に入れます。`snd-aloop` と `spidev` はカーネルのビルドから取ります（`KBUILD` で指定、省略時は `boot/build`）。`DEVICE=kyf39` では、KYF39 に無い部品のもの（`kyf31-isdbt`、`spidev`、`kyf31-touchwd`）を入れません。

### 一括ビルドと実機との比較
[`scripts/build-all.sh`](../scripts/build-all.sh) は、ビルド環境の作成から実機マニフェストとの比較までを順に実行します（qemu 下で数時間）。

```sh
tools/scripts/mk-build-env.sh     # (build-all の env 段) Debian 12 chroot、Rust、JDK 8 を versions.lock の版で作成
scripts/build-all.sh              # env rootfs ui wroomd flashlite mesa micromidp libcamera kernel install initramfs payload lk2nd compare
FROM=mesa scripts/build-all.sh    # 途中から再開
ONLY="ui install compare" scripts/build-all.sh   # 指定した段だけ
DEVICE=kyf39 scripts/build-all.sh # KYF39 向け（省略時は kyf31）
```

- 各段のログは `out/logs/NN-段.log`。
- `DEVICE` で変わるのは、設定パッケージ、カーネル、`/cache` の一式、`lk2nd` です。rootfs のツリーはワークスペースに 1 つなので、機種ごとに `G2K_WORKSPACE` を分けてください。`DEVICE=kyf39` では、実機との比較（compare）は行いません（マニフェストが KYF31 のもののため）。
- rootfs 段は `BUILD_TREE=1` で作ります。ヘッダとコンパイラを残し、[`rootfs/packages-buildtree.txt`](../rootfs/packages-buildtree.txt) の開発パッケージを加えたビルド用ツリーです（端末に入れる rootfs ではありません）。
- 最後の [`scripts/compare-deployed.sh`](../scripts/compare-deployed.sh) は [`docs/rootfs/deployed-manifest-20261207.txt`](rootfs/deployed-manifest-20261207.txt) と md5 を比べ、`SAME`/`DIFF`/`MISSING` を出します。ビルドパスや最適化レベルの違いでも `DIFF` になるため、実機との差は `nm -D` やカーネルの `.config` で確認します。
- 2026-12-10 の確認結果（新規ワークスペースでの通しビルド）: カーネル `.config` は実機と同一、`micromidp` はバイト一致。`extlinux.conf` と `initramfs` のスクリプトは一致。DTB の差は公開カーネルに含めない 2 点（DEBUG の sleep-trace ノード、OV8858 の link-frequencies）のみ。

### デスクトップエミュレータ
```sh
# Ubuntu 24.04（amd64）用の deb を out/debs/ に作る
make emulator-deb

# Debian 13（amd64）の chroot（rootfs-trixie-amd64）の中でビルドする
make emulator
```

`make emulator-deb` は、`garaho2k` の隣に Ubuntu 24.04 のビルド用ツリー `rootfs-noble-amd64`（約 1.2 GB）を初回だけ作ります。ホストには `sudo`、`curl`、`mmdebstrap` が必要です。版はコミットの日時から決まります。

中身は `/usr/lib/garaho2k-emulator` にまとめ、PC 側のアプリやアイコンの設定とは分けています。Ubuntu 24.04 の `labwc`（0.7.1）は古く、文字入力の仕組みがないため、実機と同じ版と修正の `labwc` を同梱します（[`patches/labwc/build-private.sh`](../patches/labwc/build-private.sh)、入手元は `versions.lock`）。

最後に、PC に余計なものを足さないことを確かめ、通ったものだけを `out/debs/` に置きます。ルールは [`PACKAGING.md`](PACKAGING.md) にあります。

---

## 3. 実機への配置手順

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
1. Debian `trixie` `armhf` rootfs と Garaho2k ユーザランドを `/data/local/trixie`、背面サブ画面デーモンを `/data/local/kyf31/kyf31-subdisplay` に配置します。
2. `/cache`（`mmcblk0p17`）に `extlinux/{extlinux.conf,zImage-dtb,<device>.dtb,initramfs.cpio.gz}` を配置します（[`boot/standalone/out/install-cache.sh`](../boot/standalone/out/install-cache.sh) 参照）。
3. **再起動前の必須確認**: `/cache` を必ずアンマウントし、`s_feature_incompat` の `RECOVER` ビット（`0x4`）が立っていないことを確認してから再起動します。

```sh
sync && umount /mnt/cache && sync
grep mmcblk0p17 /proc/mounts   # 何も出ないこと
```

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
