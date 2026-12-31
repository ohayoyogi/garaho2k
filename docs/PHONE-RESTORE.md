# 元に戻す手順

garaho2k を入れた KYF39 か KYF31 を、前の版に戻す手順と、garaho2k を消す手順です。元の Android に戻すにはブートローダーも戻すので、続きは機種の文書にあります。入れ方は [PHONE-INSTALL.md](PHONE-INSTALL.md) です。コマンドの前の準備（`DEVICE` と `fi2k`）、[道具がすること](PHONE-INSTALL.md#道具がすること)、USB の注意も、そちらと同じです。

> 消す手順は、KYF39 で確かめました（2026-12-31）。KYF31 では試していません。どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。

```sh
export DEVICE=kyf39        # KYF31 なら kyf31
alias fi2k="scripts/first-install.py --device $DEVICE"
```

| したいこと | 見るところ | 携帯の中のデータ |
|---|---|---|
| 更新したら調子が悪い | [前の版に戻す](#前の版に戻す) | 残る |
| 消して、もう一度入れ直したい | [garaho2k を携帯から消す](#garaho2k-を携帯から消す) → [PHONE-INSTALL.md](PHONE-INSTALL.md#3-本体を入れる) の 3 | **消える** |
| garaho2k をやめて、Android に戻す | [元の Android に戻す](#元の-android-に戻す) | 残すか消すかを選ぶ |

## 前の版に戻す

**起動ファイル（カーネルと initramfs）:** `install-cache.sh` が 1 つ前のものを残しています。

```sh
boot/standalone/out/install-cache.sh status      # previous と current のファイル名が違うこと
boot/standalone/out/install-cache.sh rollback
```

起動しなくなったときは、[fastboot で待たせて](#fastboot-で待たせる)、RAM から起動してから同じことをします。手順と、`previous` が使えないときの対処は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md#前世代への復帰と-ram-起動) にあります。入れた直後で一度も更新していない携帯には、前のものはありません。

**本体（rootfs）:** 前の版に戻す道具は、まだありません。前の版のソースで作り直し、[garaho2k を携帯から消して](#garaho2k-を携帯から消す)から、[PHONE-INSTALL.md](PHONE-INSTALL.md#3-本体を入れる) の 3 をやり直します。**写真、メモ、SMS、連絡先、設定は消えます。** 先に写しを取ってください。

## garaho2k を携帯から消す

**garaho2k の写真、メモ、SMS、連絡先、設定も消えます。元に戻せません。** Android のアプリとデータは残ります。ブートローダーには触りません。

[fastboot で待たせて](#fastboot-で待たせる)から、インストール用のイメージを RAM から起動します。普段の garaho2k が動いたままでは消せません。

```sh
fastboot boot boot/out/boot-install-kyf39.img      # KYF31: boot-install.img
```

少し待って、PC に 172.16.42.2 のアドレスが付いたら（`ip -4 addr` で確認）、次を実行します。

```sh
fi2k remove
```

携帯の機種を調べ、実行するコマンドと消えるものを表示して、入力待ちで止まります。

```text
[phone] rm -rf /run/fi-cache/extlinux /run/fi-cache/extlinux.prev /run/fi-cache/.kyf31-update /run/fi-cache/pstore /run/fi-cache/kyf31-mainline.log
[phone] rm -rf /run/fi-data/local/trixie /run/fi-data/local/trixie.installing /run/fi-data/local/kyf31

This will delete garaho2k from the phone. It cannot be undone.
  userdata: /data/local/trixie and /data/local/kyf31, with garaho2k's photos, videos, notes,
            SMS, contacts and settings
  cache:    the boot files
Android's apps and data stay, and so does lk2nd in boot (restore-boot brings Android back).

Type KYF39 to continue, anything else to stop without changes:
```

- `/run/fi-cache` は携帯の `/cache`、`/run/fi-data` は `/data` です。消すのは、上の名前のものだけです。1 行目が起動ファイルと記録、2 行目が本体と写真などのデータです。
- 機種名を入力すると消します。ほかの入力なら、何も変えずに終わります。`fi2k --dry-run remove` なら、表示だけです。
- `garaho2k removed from userdata and cache` と出れば終わりです。
- 手作業の更新で残した控え（`trixie.prev-…` など）は消さず、`still there:` に名前だけを出します。Android が作った `data/local/tmp` も、ここに出ます。
- 途中で止まったら、もう一度 `fi2k remove` を実行します。`DO NOT REBOOT` と出たら、電源を切らずに [PHONE-INSTALL.md](PHONE-INSTALL.md#うまくいかないとき) の表を見ます。

### 消した後

電源を入れるとブートローダーが fastboot で待ちます。続けて入れ直すときは、電源を入れ直さずに、そのまま `fi2k install` を実行できます（[PHONE-INSTALL.md](PHONE-INSTALL.md#32-install-を実行する) の 3.2）。Android に戻すときは次へ進みます。

## 元の Android に戻す

1. （任意）上の手順で garaho2k を消します。残しておいても、Android の動作には影響しないはずです。
2. 機種の文書の手順で、ブートローダーを戻します。**入れる前に取った写しが必要です。**

| 機種 | 文書 |
|---|---|
| KYF39、KYF31 | [`devices/msm8909/LK2ND.md`](../devices/msm8909/LK2ND.md#元の-android-に戻す) |

## fastboot で待たせる

`/cache` に起動ファイルがあると、電源を入れただけでは garaho2k が起動します。待たせ方は機種の文書にあります（KYF39 と KYF31 は [LK2ND.md](../devices/msm8909/LK2ND.md#lk2nd-を-fastboot-で待たせる)）。`fastboot devices` に出れば、待っています。

## うまくいかないとき

携帯につながらないときや `DO NOT REBOOT` と出たときは、[PHONE-INSTALL.md](PHONE-INSTALL.md#うまくいかないとき) の表を見てください。

## 確認の状況

2026-12-31 の時点です。Android に戻すところの状況は、機種の文書にあります（[LK2ND.md](../devices/msm8909/LK2ND.md#確認の状況)）。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| `install-cache.sh` での更新 | 確認済み | 確認済み |
| `install-cache.sh rollback` | 確認済み | 確認済み |
| `remove` の中身（消すコマンド） | 確認済み | **未確認**（PC のリハーサルだけ） |
| 今の `remove`（英語の表示を含む） | **未確認**（PC のリハーサルだけ） | **未確認**（PC のリハーサルだけ） |
