# ビルド・デプロイ・検証ガイド

garaho2k リポジトリおよび [`versions.lock`](../../versions.lock) で固定した外部リポジトリから、実機（KYF31 / KYF39）とデスクトップエミュレータ向けの成果物をビルド・配置・検証する手順です。

- 実機への初回インストール: [初回インストール手順](../guides/install.md)
- ロールバック・削除・Android への復元: [復元とアンインストール手順](../guides/restore.md)

---

## 1. ビルド環境（chroot ラッパー）

ホスト環境を汚さず再現性を保つため、[`tools/scripts/`](../../tools/scripts/) の mount namespace 分離ラッパー（`unshare -m`）を使用します。各スクリプトは既定で `garaho2k` の 1 つ上のディレクトリ（環境変数 `G2K_WORKSPACE` で変更可能）に chroot ツリーがある前提で動作します。

| スクリプト | 用途 |
|---|---|
| `tools/scripts/mm_chroot.sh` | Debian 12 (`amd64`) クロスビルド環境（カーネル、`lk2nd`、`subdisplay`、`micromidp`、`mmdebstrap`） |
| `tools/scripts/trixie_chroot.sh` | Debian 13 (`trixie` `armhf`) qemu-user 環境（`libbananui`、`shell`、`apps`、`clock`、`browser`、`callaudio`、`bananui-sysd`、`login1-shim`、`settings-daemons`） |
| `tools/scripts/rust_cross.sh` | Rust `armv7-unknown-linux-gnueabihf` クロスビルド環境（`ui/flashlite`） |
| `tools/scripts/amd64_chroot.sh` | Debian 13 (`trixie` `amd64`) 環境（デスクトップエミュレータ `emulator/`） |

ビルド環境の初回構築は `tools/scripts/mk-build-env.sh`（または `scripts/build-all.sh` の `env` 段）で行います。

---

## 2. コンポーネント別ビルド

### ホスト構文チェック・設定パッケージ

```sh
make check
make device-config   # out/debs/kyf31-config_<版>_all.deb を生成（KYF39 向けは DEVICE=kyf39）
```

### UI スタックとシステムデーモン

```sh
# libbananui → shell → apps → clock → browser → callaudio → bananui-sysd → login1-shim → settings-daemons を依存順にビルド・インストール
make ui

# 単体テスト付き
make ui-test

# Debian パッケージ (.deb) 一式を out/debs/ に生成
make debs

# 背面 OLED サブ画面デーモン（静的 armhf バイナリ → out/kyf31-subdisplay）
./system/subdisplay/build.sh
```

[`scripts/build-ui.sh`](../../scripts/build-ui.sh) は `system/sysd` をビルドし、既定の prefix では `/usr/local/sbin/bananui-sysd` に配置します。一般ユーザーセッションでは、この root デーモンがウェイクロックや機内モードなどの特権操作を代行します。

### Flash Lite プレーヤーと自作待ち受け SWF

```sh
# upstream Ruffle を ui/ruffle-player に展開し patches/ruffle/*.patch を適用
make prepare-ruffle

# Flash Lite プレーヤーを armhf クロスビルド
make flashlite

# 自作待ち受け SWF（yozora、sora、hoshino、haguruma）の生成とテスト
make standby
```

### Debian `trixie` `armhf` rootfs

```sh
# mmdebstrap + rootfs/packages.txt + パッチ済み feedbackd / labwc / ModemManager + 設定パッケージ
# 初回はパッチ済みパッケージもビルド（ModemManager は qemu 下で 1 時間以上）。rootfs/out/ にキャッシュされる
make rootfs

# 既存の feedbackd .deb を再利用する場合
FEEDBACKD_DEBS=/path/to/debs make rootfs
```

### カーネル・initramfs・micromidp・libcamera・Mesa

外部リポジトリの取得は [`scripts/fetch-pinned.sh`](../../scripts/fetch-pinned.sh) が `versions.lock` の固定コミットを浅く取得して行います。`DEVICE` は `kyf31`（省略時）または `kyf39` です。

```sh
make kernel [DEVICE=kyf39]        # boot/linux[-kyf39] に取得、boot/build[-kyf39] にビルド（zImage、dtbs、modules、usb_f_fs.ko）
make rootfs-init initramfs        # initramfs の構築（詳細は下記）
make cache-payload [DEVICE=...]   # boot/out/extlinux-<機種>/ と .tar.gz（zImage-dtb、DTB、initramfs、extlinux.conf、SHA256SUMS）
make boot-image [DEVICE=...]      # boot/out/boot-mainline[-kyf39].img（RAM 起動検証用）
make lk2nd [DEVICE=...]           # KYF31 / KYF39 向け lk2nd（AVB1 署名済み）
make micromidp                    # phoneME + linuxdev（Wayland、KDDI-P、mss）を /opt/micromidp にビルド・配置
make libcamera                    # boot/src/libcamera-armhf.tgz
```

#### GPU（Adreno 304）検証用 Mesa（任意）

通常は画面も Flash も CPU 描画のため Mesa のビルドは不要であり、既定では `build-all.sh` にも含めません。GPU 描画を試す場合のみビルドします（`build-all.sh` に含める場合は `GPU=1` を指定）。

```sh
make mesa                         # patches/mesa 適用済み Mesa を /usr/local/mesa-a304 へビルド（trixie 内、1〜2 時間）
FLASHLITE_GPU=1 flashlite-run ... # 端末で GPU を使用して Flash を再生（Mesa がない場合は CPU 描画にフォールバック）
```

#### 各コンポーネントの補足

- **カーネル**: [`devices/msm8909/kernel.config`](../../devices/msm8909/kernel.config) を `.config` にコピーして `olddefconfig` 後にビルドします（[`boot/build-kernel.sh`](../../boot/build-kernel.sh)）。DTB は KYF31 が `qcom-msm8909-kyocera-kyf31.dtb`、KYF39 が `qcom-msm8909-kyocera-kyf39.dtb` です。
- **initramfs**: カーネルビルド後に 2 段階で構築します（`KBUILD` 省略時は `boot/build`）。
  1. `make rootfs-init KBUILD=...`: [`boot/fetch-busybox.sh`](../../boot/fetch-busybox.sh) で固定版の `busybox-static` を取得・照合し、[`boot/mk-rootfs-init.sh`](../../boot/mk-rootfs-init.sh) が `boot/rootfs-init/` を構築します（busybox、静的バイナリ `kyf31-pixcam`・`kyf31-sntp`・`kyf31-usbtelnet`、`kinj`、`kyf31-camera`、`ld7032.ko`）。
  2. `make initramfs KBUILD=...`: [`boot/mk-initramfs.sh`](../../boot/mk-initramfs.sh) が `boot/initramfs/` のスクリプト、カーネルモジュール（`qcom_bam_dmux`、`rpmsg_wwan_ctrl`、venus、`usb_f_fs.ko`）、各機種カメラ設定（`devices/kyocera-*/camera.conf`）をまとめて `boot/initramfs-kyf31.cpio.gz` を生成します。両機種で共通の initramfs を使用し、カメラ設定は起動時に DT の `compatible` で自動選択します。
  - `kyf31-usbtelnet`（[`boot/device-tools/kyf31-usbtelnet.c`](../../boot/device-tools/kyf31-usbtelnet.c)）は待ち受けを `usb0` と USB ホストアドレスに限定します。initramfs 更新時は手順 1 から作り直し、`/init`・`kyf31-usbtelnet`・`kyf31-services` を一体で更新してください。
- **rootfs への追加インストール**: [`scripts/install-rootfs.sh`](../../scripts/install-rootfs.sh) が Flash Lite、ModemManager の補助プログラム、端末スクリプト、ブラウザラッパー・設定、libcamera、Java 起動ファイル、`snd-aloop`・ALSA 設定、`spidev`・`kyf31-isdbt`、セッション移行ツール `/usr/local/sbin/bananui-session-user` を rootfs へ配置します。`DEVICE=kyf39` では KYF39 に存在しない機能（`kyf31-isdbt`、`spidev`、`kyf31-touchwd`）を除外します。

---

## 一括ビルドと検証

[`scripts/build-all.sh`](../../scripts/build-all.sh) はビルド環境の構築から成果物のパッケージング・照合までを順に実行します（qemu 環境で数時間かかります）。

```sh
tools/scripts/mk-build-env.sh     # build-all の env 段を単独実行（Debian 12 chroot、Rust、JDK 8）
scripts/build-all.sh              # env → rootfs → ui → flashlite → micromidp → libcamera → kernel → install → pack → initramfs → payload → lk2nd → compare
FROM=kernel scripts/build-all.sh  # 指定した段から再開
GPU=1 scripts/build-all.sh        # 検証用 Mesa も合わせてビルド
ONLY="ui install compare" scripts/build-all.sh   # 指定した段のみ実行
DEVICE=kyf39 scripts/build-all.sh # KYF39 向け（省略時は kyf31）
```

- 各段のログは `out/logs/NN-<段>.log` に出力されます。
- rootfs ツリーはワークスペースごとに 1 つのため、KYF31 と KYF39 を並行してビルドする場合は `G2K_WORKSPACE` で別ワークスペースを指定してください。
- `rootfs` 段は `BUILD_TREE=1`（ヘッダとコンパイラを残したビルド用ツリー）で作成します。実機へ導入するアーカイブは `pack` 段（[`tools/scripts/pack-rootfs.sh`](../../tools/scripts/pack-rootfs.sh)）が生成する `out/phone-rootfs-<機種>.tar` です（apt/cargo キャッシュやホストの `resolv.conf` を除外し、ホストのホームディレクトリパス混入を検査します）。
- 最終段の [`scripts/compare-deployed.sh`](../../scripts/compare-deployed.sh) は [`rootfs/reference/deployed-manifest-20261207.txt`](../../rootfs/reference/deployed-manifest-20261207.txt) と照合します（KYF31 のみ実行）。ビルドパスや最適化差でも `DIFF` となるため、必要に応じて `nm -D` や `.config` で差分を確認します。

### 初回インストールスクリプトのリハーサル検証（PC 上）

実機なしで `scripts/first-install.py` と `boot/first-install/phone.sh` の動作を検証するテストスイートを用意しています（root 不要）。

```sh
python3 boot/tests/test-first-install.py
boot/tests/rehearse-first-install.sh boot/rootfs-init/bin/busybox $DEVICE   # qemu-user-static、uidmap が必要
```

リハーサルではパーティションの代わりにディレクトリと模擬 KEDL デバイスを使用します。

---

## 3. デスクトップエミュレータのビルド

```sh
# Ubuntu 24.04（amd64）向け deb パッケージを out/debs/ に生成
make emulator-deb

# Debian 13（amd64）chroot（rootfs-trixie-amd64）内でビルド
make emulator
```

- `make emulator-deb` にはホスト側に `git`、`make`、`sudo`、`curl`、`python3`、`mmdebstrap` が必要です。初回実行時にリポジトリと同階層へ Ubuntu 24.04 のビルド用ツリー `rootfs-noble-amd64`（約 1.2 GB）を作成します。
- バージョン番号は `VERSION` から決定されます。タグ付きコミットかつ未コミットの変更がない場合のみ正式な番号となり、それ以外は `<版>~git<日時>.<コミット>` が付与されます（[リリース手順](releasing.md)）。
- すべてのファイルを `/usr/lib/garaho2k-emulator` 配下へ格納し、PC 側の既存アプリやセッションへ影響しないようにしています。Ubuntu 24.04 標準の `labwc`（0.7.1）は入力メソッドプロトコル非対応のため、パッチ済み `labwc` を同梱します（[`patches/labwc/build-private.sh`](../../patches/labwc/build-private.sh)）。
- J2ME ランタイムとして PC 向け 32-bit x86 版 `micromidp` と必要な 32-bit ライブラリを同梱します（[`scripts/build-micromidp-pc.sh`](../../scripts/build-micromidp-pc.sh)）。JDK 8 が未導入の場合は `tools/scripts/mk-build-env.sh jdk8` で自動取得します。
- 生成後に `scripts/check-deb-footprint.py` で自動検査を行い、基準を満たしたパッケージのみ `out/debs/` に配置します（[デスクトップ向けパッケージング方針](packaging.md)）。

---

## 4. 実機へのデプロイと運用

携帯電話向けのビルド済みイメージは配布していないため、`DEVICE=<機種> scripts/build-all.sh` で生成した以下の成果物を使用します。

| 成果物（KYF31 / KYF39） | 用途 |
|---|---|
| `boot/out/boot-mainline.img` / `boot-mainline-kyf39.img` | RAM 起動検証用（下記 4-1） |
| `out/phone-rootfs-<機種>.tar` | `/data/local/trixie`（rootfs 本体） |
| `out/kyf31-subdisplay` | 背面サブディスプレイデーモン |
| `boot/out/extlinux-<機種>.tar.gz` | `/cache/extlinux` 更新ペイロード（下記 4-2） |
| `boot/out/lk2nd-<機種>/lk2nd-<機種>-signed.img` | 初回ブートローダー導入用（[ブートローダー手順](../guides/bootloader-msm8909.md)） |

初回導入時は [初回インストール手順](../guides/install.md) に従ってください。以下は、導入済み端末の検証・更新・運用手順です。

### 4-1. RAM 起動検証（`fastboot boot`）

端末を [fastboot 待機状態](../guides/bootloader-msm8909.md#fastboot-待機状態にする) にし、eMMC を書き換えずにカーネル・画面・USB ネットワーク（`172.16.42.1:23`）を確認します。

```sh
fastboot boot <boot-image.img>
python3 tools/scripts/kyf31_mlsh.py 'uname -a; tr "\0" " " < /proc/device-tree/model; echo'
```

起動失敗時のログ回収（ramoops）は [ブートローダー手順の ramoops 回収](../guides/bootloader-msm8909.md#カーネルクラッシュ時の-ramoops-回収) を参照してください。

### 4-2. 通常の更新

導入済み端末の `/cache/extlinux`（カーネル・DTB・initramfs）の更新には `boot/standalone/out/install-cache.sh` を使用します。ペイロードは `fi2k setup-ssh` で登録した USB アドレス（`boot/standalone/out/phone-addr`）へ SSH 転送されます（`PHONE_WIFI_ADDR` を指定するとそのアドレスへ転送）。更新中は端末の電源メニューを操作しないでください。

```sh
sh boot/mk-cache-payload.sh kyf31        # KYF39 の場合は kyf39
installer=boot/standalone/out/install-cache.sh
"$installer" status
"$installer" boot/out/extlinux-kyf31.tar.gz
"$installer" status
```

#### プログラムも更新する場合

`/usr/local` のプログラムに変更がある版では、rootfs 内のプログラムと `/cache/extlinux` を同じ版にそろえます。片方だけを更新しないでください。写真、設定、Debian のパッケージは変わりません。`/usr/local` の既存のファイルを自分で変更している場合は上書きされるため、先に控えを取ってください。

以下は KYF39 を 0.2.0 に更新する例です。KYF31 では、`DEVICE=kyf39`、`programs-kyf39.tar`、`extlinux-kyf39.tar.gz` の `kyf39` を `kyf31` に読み替えてください。`kyf31_mlsh.py`（USB 経由で端末のコマンドを実行するツール）と `/data/local/kyf31/` は、KYF39 でもそのまま使用します。

以前の版をビルドしたディレクトリで、更新する版のタグに切り替えてビルドし、プログラムを 1 つのファイルにまとめます。ディレクトリを残していない場合は、[一括ビルド](#一括ビルドと検証) で最初からビルドしてください。

```sh
git fetch --tags origin
git checkout v0.2.0
DEVICE=kyf39 ONLY="ui flashlite kernel install initramfs payload" scripts/build-all.sh
sudo tar -C ../rootfs-trixie-armhf --numeric-owner -cf out/programs-kyf39.tar usr/local
```

起動した端末を USB で接続し、現在のプログラムを端末内に控えてから転送します。最後の 2 つのコマンドが出力するハッシュ値が同じことを確認します。異なる場合は、先に進まず転送し直してください。

```sh
mlsh="python3 tools/scripts/kyf31_mlsh.py"
$mlsh 'df -h /data'    # 空き容量が 200 MB 以上あることを確認
$mlsh -t 300 'tar -C /data/local/trixie -cf /data/local/kyf31/programs-old.tar usr/local && sync && echo OK'
$mlsh --push out/programs-kyf39.tar /data/local/kyf31/programs-new.tar
sha256sum out/programs-kyf39.tar
$mlsh 'sha256sum /data/local/kyf31/programs-new.tar'
```

プログラムを置き換えて `OK` と表示されたら、続けて `/cache/extlinux` を更新します。更新中は端末の電源メニューを操作しないでください。両方が正常に終わり、`status` の `current` が新しいファイル名になったことを確認してから、端末のメニューで再起動します。

```sh
$mlsh -t 300 'tar -C /data/local/trixie -xpf /data/local/kyf31/programs-new.tar && sync && rm /data/local/kyf31/programs-new.tar && echo OK'
boot/standalone/out/install-cache.sh boot/out/extlinux-kyf39.tar.gz
boot/standalone/out/install-cache.sh status
```

元の版に戻す場合は、控えたプログラムを戻し、`/cache/extlinux` もロールバックしてから再起動します。

```sh
$mlsh -t 300 'tar -C /data/local/trixie -xpf /data/local/kyf31/programs-old.tar && sync && echo OK'
boot/standalone/out/install-cache.sh rollback
```

更新後の動作を確認し、元の版に戻す必要がなくなったら、端末内の控えを削除して空き容量を増やせます。

```sh
$mlsh 'rm /data/local/kyf31/programs-old.tar'
```

#### 更新スクリプトの内部動作と注意事項

- PC 側は端末の `/data/local/kyf31/deploy/` 配下に作業ディレクトリを作成してペイロードを転送し、端末側の `cache-update.sh` を実行します。
- 端末側は SHA-256 を検証して `/run/kyf31-cache.lock` を取得後、`/cache` を `/run/kc` へマウントします（`status` のみ `-o ro`）。空き容量は展開後の合計サイズ（KiB 単位切り上げ）+ 256 KiB で事前判定します。
- `/cache/.kyf31-update/` で必須 4 ファイル、`SHA256SUMS`、設定内容、および DTB と端末 `/proc/device-tree/compatible` の一致を検証します（機種不一致時は終了値 14 で中断）。
- 検証後、tar の SHA-256 先頭 16 桁を世代名としたファイルを `extlinux/` 直下へ配置し、現設定を `extlinux.conf.prev` に退避してから同一ファイルシステム上の 1 回の `rename` で `extlinux.conf` を切り替えます。切り替え後、どちらの設定からも参照されない旧世代ファイルを削除します。
- **初回更新後は、`zImage-dtb`・`initramfs.cpio.gz`・`<device>.dtb` を手動で上書きしないでください。** 世代名付きファイルが使われるため手動上書きは反映されず、初回更新直後は元の無印ファイルがロールバック先になっています（2 回目の更新で自動削除されます）。`status` と `rollback` はファイルの有無だけを見るため、中身の変更には気づきません。
- **処理が中断した場合や `/cache` を手動で操作した場合は、再起動前に必ず** `/cache`（`mmcblk0p17`）がアンマウントされ、ext4 の `RECOVER` フラグ（`tune2fs -l` では `needs_recovery`）が残っていないことを確認してください。lk2nd はジャーナルを回復できないため、フラグが残っていると起動しなくなります。確認の手順は下の「終了値と障害時の確認」を参照してください。

#### 終了値と障害時の確認

| 終了値 | 意味と対処 |
|---|---|
| `0` | 正常終了。端末出力に `unmounted` が表示されていることを確認 |
| `2` / `10` | 引数不正 / tar 読み込み・転送チェック失敗。入力ファイルと接続を確認 |
| `11` / `12` | ロック競合・終了処理中 / デバイス不明・既存マウント・マウント失敗。他プロセスの終了を確認 |
| `13` / `14` | 空き容量不足 / 展開・チェックサム・設定・機種検証の失敗。直前ログで原因を確認 |
| `15` / `16` | 書き込み・切り替え失敗 / 後処理・同期失敗。切り替え済みの場合もあるため `status` で確認 |
| `17` | アンマウント失敗または残存の疑い。**再起動禁止** |
| `18` | シグナルによる中断。マウント状態と現在の選択世代を確認 |
| `124` / `125` | 通信タイムアウト / 終了マーカー受信前の切断。端末側の完了状態は不明 |

`kyf31_mlsh: remote command failed with status N` の `N` が端末側の終了値です。**中断・通信断・終了値 17 の場合は絶対に再起動しないでください。**

1. `cat /proc/mounts` で全マウント状態を確認し、更新プロセスが終了していることも確認します。
2. 更新用マウント（`/run/kc`）が残っている場合は `sync && umount /run/kc && sync` を実行し、アンマウントを確認します。
3. 強制終了でロックディレクトリのみ残った場合は、プロセス終了と未マウントを確認したうえで `rmdir /run/kyf31-cache.lock` を実行します。

### 4-3. 前世代へのロールバックと RAM 起動

通常起動できなくなった場合は、fastboot から既知の正常なイメージを RAM 起動（4-1）し、USB 接続と `/data` を確認したうえで以下を実行します（通常起動中でも同じ手順でロールバックできます）。

```sh
installer=boot/standalone/out/install-cache.sh
"$installer" status
# previous と current のファイル名が異なることを確認してから実行
"$installer" rollback
"$installer" status
python3 tools/scripts/kyf31_mlsh.py 'cat /proc/mounts'
```

- `status` で `previous` と `current` が同じファイル名を指している場合、前世代のカーネルは存在しません（設定も同一なら終了値 0、オプションのみ異なる場合は終了値 15 で変更せず終了します）。
- ロールバック先がない場合は、既知の正常なペイロード（`extlinux-<機種>.tar.gz`）を `install-cache.sh` で再適用してください。
- 最後に `current` の内容と `/cache` がどこにもマウントされていないことを確認してから再起動します。

### 4-4. カーネルログの保存設定

既定ではカーネルログを端末内へ保存しません。ハングやクラッシュの調査時のみ USB 接続した PC から有効化してください。

```sh
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs on'      # 保存を有効化（即時開始し再起動後も継続）
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs status'  # 現在の設定と使用容量を表示
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs off'     # 保存を停止（既存ログは保持）
python3 tools/scripts/kyf31_mlsh.py 'kyf31-logs clear'   # 保存済みログを削除
```

| 保存先 | 内容 |
|---|---|
| `/data/local/kyf31/kmsg/` | カーネルログ全体（直近 8 回分、1 回あたり最大 32 MB） |
| `/data/local/kyf31/bootlog/` | 起動約 20 秒後の状態ダンプ（起動引数、USB、電源、カーネルログ。4 回分） |
| `/cache/pstore/` | 前回起動終了時の ramoops ログ（`clear` の対象外） |

- 設定は `/data/local/kyf31/logs`（`on` / `off`）に保存され、`/cache` や rootfs の更新では初期化されません。
- ログ設定に関わらず、UI・デーモンのログは `/var/log/bananui/`、サブ画面のエラーは `/data/local/kyf31/subdisplay.log` に出力されます（`/data` のマウント失敗時は `/cache/kyf31-mainline.log`）。
- **注意事項:**
  - カーネルログには MAC アドレスが含まれます。外部へ共有する前に確認・マスクしてください。
  - ログ保存が `on` の場合、起動から約 20 秒後に `/cache/pstore/` への書き込みを行います。書き込み中に電源が切れると `/cache` に回復処理が必要な状態が残り、端末が起動しなくなるおそれがあるため、起動後 1 分ほどは電池を外したり強制電源断したりしないでください。

### 4-5. UI セッションのユーザー切り替え

既定の UI セッションは一般ユーザー（`phone`、UID/GID 1100、`kyf31-config` の `postinst` で作成）で起動し、`seatd` を使用します。

- `/etc/bananui/shell.ini` の `[session]` に `user=` が未指定なら `phone`、`user=root` なら root で起動します。
- ただし `/root/.config/bananui` または `/root/.local/share/bananui-utils` が残っている場合は、データ移行が終わるまで自動で root 起動を維持します。
- ユーザーを切り替える際は、UI と関連デーモン（`smsd`、`calllogd`、`alarmd`、`umtprd` 等）を停止し、rootfs 内で root として移行ツール（`python3` 必須）を実行してから再起動します。

```sh
bananui-session-user status    # 移行対象と競合を確認
bananui-session-user phone     # データを移動し shell.ini に user=phone を設定
```

- root へ戻す場合は、同様に UI と関連デーモンを停止して `bananui-session-user root` を実行し再起動します（緊急時は `/etc/bananui/shell.ini` を `user=root` に書き換えて再起動すれば、移行済みデータの所有権を保ったまま root 起動できます）。
- `seatd` が利用できない環境では、`[session]` に `seat=noop` を設定すると `video` / `input` 補助グループ経由で動作します。要件不足で root へフォールバックした場合の理由は `dmesg | grep kyf31-session` で確認できます。
- コンポジタは `labwc` です。0.1.1 以前の設定 `compositor=phoc` は無視され、その旨がカーネルログ（`dmesg`）に記録されます。UI の起動に必要なファイルがない場合は、不足しているファイル名をカーネルログと `/data/local/trixie/var/log/bananui/bananui.log` に記録します。

### 4-6. ランタイムディレクトリとログ

| パス | 所有者・権限 | 用途 |
|---|---|---|
| `/run/bananui` | セッションユーザー (`0700`) | `XDG_RUNTIME_DIR`。Wayland ソケット等を配置 |
| `/run/bananui-sys` | `root` (`0755`) | `BANANUI_SYS_DIR`。`power-request`・`audio-request`・`camera-request`・`usb-request` の FIFO、カメラ・USB 状態、`bananui-sysd` の `control` ソケットを配置 |
| `/var/log/bananui` | `root` (`0750`) | 起動スクリプトが収集する UI・デーモンログ |

---

## 5. リポジトリに含めないデータ

以下の端末固有・再配布不可データはリポジトリに含めず、実機または手元の作業環境のみで管理します。

- モデム・WCNSS・Venus・GPU ファームウェア（端末の `modem` / `system` パーティションから読み取り専用で参照）
- 端末固有の EFS / 較正領域（`modemst1/2`、`fsg`、`fsc`、`persist`、`cdt`）および eMMC ダンプ
- Wi-Fi 設定（`/data/local/kyf31/wifi/wpa_supplicant.conf`）および SSH 鍵
  - `kyf31-net` は root 所有の `wifi/`（`0700`）を chroot 内の `/var/lib/kyf31-wifi` に bind mount します。一般ユーザーの設定アプリは [`system/sysd`](../../system/sysd/README.md) 経由で操作します。
- 第三者の SWF / JAR / KJX コンテンツ、外部音色データ、純正バイナリ由来のカメラ調整テーブル
