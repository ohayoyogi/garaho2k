# 元に戻す手順

garaho2k を入れた KYF39 か KYF31 を、前の版に戻す手順と、garaho2k を消す手順です。元の Android に戻すにはブートローダーも戻すので、続きは機種の文書にあります。入れ方は [PHONE-INSTALL.md](PHONE-INSTALL.md) です。コマンドの前の準備（`DEVICE` と `fi2k`）と USB の注意も、そちらと同じです。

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

**本体（rootfs）:** 前の版に戻すスクリプトは、まだありません。前の版のソースで作り直し、[garaho2k を携帯から消して](#garaho2k-を携帯から消す)から、[PHONE-INSTALL.md](PHONE-INSTALL.md#3-本体を入れる) の 3 をやり直します。**写真、メモ、SMS、連絡先、設定は消えます。** 先に写しを取ってください。

## garaho2k を携帯から消す

**garaho2k で撮った写真、メモ、SMS、連絡先、設定も消えます。元に戻せません。** Android のアプリとデータは残ります。ブートローダーには触りません。

[fastboot で待たせて](#fastboot-で待たせる)から、次を実行します。

```sh
fastboot boot boot/out/boot-install-kyf39.img      # KYF31: boot-install.img
fi2k remove
```

`remove` は、手作業の更新で残した控え（`trixie.prev-…` など）を消さず、名前だけを表示します。

消した後は、電源を入れるとブートローダーが fastboot で待ちます。続けて入れ直すときは、電源を入れ直さずに、そのまま `fi2k install` を実行できます（[PHONE-INSTALL.md](PHONE-INSTALL.md#3-本体を入れる) の 3）。Android に戻すときは次へ進みます。

## 元の Android に戻す

1. （任意）上の手順で garaho2k を消します。残しておいても、Android の動作には影響しないはずです。
2. 機種の文書の手順で、ブートローダーを戻します。**入れる前に取った保存が必要です。**

| 機種 | 文書 |
|---|---|
| KYF31、KYF39 | [`devices/msm8909/LK2ND.md`](../devices/msm8909/LK2ND.md#元の-android-に戻す) |

## fastboot で待たせる

`/cache` に起動ファイルがあると、電源を入れただけでは garaho2k が起動します。待たせ方は機種の文書にあります（KYF31 と KYF39 は [LK2ND.md](../devices/msm8909/LK2ND.md#lk2nd-を-fastboot-で待たせる)）。`fastboot devices` に出れば、待っています。

## うまくいかないとき

携帯につながらないときや「再起動しないでください」と出たときは、[PHONE-INSTALL.md](PHONE-INSTALL.md#うまくいかないとき) の表を見てください。

## 確認の状況

2026-12-31 の時点です。Android に戻すところの状況は、機種の文書にあります（[LK2ND.md](../devices/msm8909/LK2ND.md#確認の状況)）。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| `install-cache.sh` での更新 | 確認済み | 確認済み |
| `install-cache.sh rollback` | 確認済み | 確認済み |
| `remove` | 確認済み | **未確認**（PC のリハーサルだけ） |
