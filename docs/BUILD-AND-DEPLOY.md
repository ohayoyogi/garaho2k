# ビルド・配置・検証ガイド

本書は、**Garaho2k** モノレポと [`versions.lock`](../versions.lock) に記載された外部リポジトリから、実機（KYF31 / KYF39）およびデスクトップエミュレータ向けの環境をビルド・配置する手順をまとめます。

---

## 1. ビルド環境（chroot ラッパ）

ホスト環境を汚さず再現性を保つため、[`tools/scripts/`](../tools/scripts/) の mount namespace 分離ラッパ（`unshare -m`）を使用します。各スクリプトはデフォルトで `garaho2k` の 1 つ上のディレクトリ（`G2K_WORKSPACE` で変更可）に chroot ツリーがある前提で動作します。

| スクリプト | 用途 |
|---|---|
| `tools/scripts/mm_chroot.sh` | Debian 12 (`amd64`) クロスビルド環境（カーネル、`lk2nd`、`subdisplay`、`micromidp`、`mmdebstrap`） |
| `tools/scripts/trixie_chroot.sh` | Debian 13 (`trixie` `armhf`) qemu-user 環境（`libbananui`, `shell`, `apps`, `clock`, `browser`, `callaudio`, `wroomd`） |
| `tools/scripts/rust_cross.sh` | Rust `armv7-unknown-linux-gnueabihf` クロスビルド環境（`ui/flashlite`） |
| `tools/scripts/amd64_chroot.sh` | Debian 13 (`trixie` `amd64`) 環境（デスクトップエミュレータ `emulator/`） |

---

## 2. コンポーネント別ビルド手順

### ホスト構文チェック・設定パッケージ
```sh
make check
make device-config   # out/debs/kyf31-config_1.0_all.deb を生成
```

### UI スタック & システムデーモン
```sh
# libbananui → shell → apps → clock → browser → callaudio を依存順にビルド & インストール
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
# mmdebstrap + rootfs/packages.txt + パッチ済み feedbackd + 設定パッケージ
make rootfs
# 既存の feedbackd .deb がある場合は FEEDBACKD_DEBS=/path/to/debs を指定して再ビルドを省略可能
```

### カーネル・`lk2nd`・`initramfs`・`micromidp`
外部リポジトリの固定コミットは [`versions.lock`](../versions.lock) を参照してください。

- **カーネル**: [`devices/msm8909/kernel.config`](../devices/msm8909/kernel.config) を `.config` にコピーし、`mm_chroot.sh` 内で `ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- zImage dtbs modules` を実行。
  - KYF31: `qcom-msm8909-kyocera-kyf31.dtb`
  - KYF39: `qcom-msm8909-kyocera-kyf39.dtb`（`&pm8916_l17` は `3037500` uV を使用）
- **ブートローダ (`lk2nd`)**: `lk2nd` リポジトリの `tools/kyf31/build.sh` でビルドし、[`tools/scripts/avb1_sign.py`](../tools/scripts/avb1_sign.py) で AVB1 署名。
- **`initramfs`**: カーネルのビルド後に次の 2 段階で作ります。`KBUILD` はカーネルのビルド（`O=`）ディレクトリで、省略時は `boot/build`。
  1. `make rootfs-init KBUILD=...`: [`boot/fetch-busybox.sh`](../boot/fetch-busybox.sh) が `versions.lock` で固定した Debian 12 の `busybox-static` を `boot/dl/` に取得・照合し、[`boot/mk-rootfs-init.sh`](../boot/mk-rootfs-init.sh) が `mm_chroot.sh` 内で `boot/rootfs-init/` を作る（busybox とアプレットのリンク、静的リンクの `kyf31-pixcam`・`kyf31-sntp`、`kinj`、`kyf31-camera`、`ld7032.ko`）。
  2. `make initramfs KBUILD=...`（[`boot/mk-initramfs.sh`](../boot/mk-initramfs.sh)）: `boot/initramfs/` のスクリプトと残りのモジュール（`qcom_bam_dmux`・`rpmsg_wwan_ctrl`・venus、あれば `usb_f_fs.ko`）を加えて `boot/initramfs-kyf31.cpio.gz` を作る。`usb_f_fs.ko` は [`boot/mk-usb-f-fs.sh`](../boot/mk-usb-f-fs.sh)（`KSRC`・`KBUILD`）で先に作っておく。
- **`micromidp`**: `versions.lock` の `MICROMIDP_COMMIT` および `MICRO_SMAF_SYNTH_COMMIT` を用い、`mm_chroot.sh` 内で `linuxdev` ターゲットを `VKVM_SYNTH=mss` でビルド。

### デスクトップエミュレータ
```sh
make emulator
```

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

---

## 4. リポジトリに含めないもの（端末固有・再配布不可データ）

以下のデータは本リポジトリには含めず、実機または手元の作業環境のみで管理します。

- モデム・WCNSS・Venus・GPU ファームウェア（実機の `modem` / `system` パーティションから読み込み専用で利用）
- 端末固有の EFS / 較正領域（`modemst1/2`, `fsg`, `fsc`, `persist`, `cdt`）および純正 eMMC ダンプ
- Wi-Fi 設定（`/data/local/kyf31/wpa_supplicant.conf`）および SSH 鍵
- 第三者の SWF / JAR / KJX コンテンツ、外部音色データ、純正バイナリ由来のカメラ調整テーブル
