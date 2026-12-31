# 元に戻す手順

garaho2k を入れた KYF39 か KYF31 を、前の版か、元の Android に戻す手順です。入れ方は [PHONE-INSTALL.md](PHONE-INSTALL.md) にあります。コマンドの前の準備（`DEVICE` と `fi2k`）、USB の注意、機種で違うところも、そちらと同じです。

> **Android に戻す手順は、まだ実機で最初から最後まで通していません。** どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。

```sh
export DEVICE=kyf39        # KYF31 なら kyf31
alias fi2k="scripts/first-install.py --device $DEVICE"
```

| したいこと | 見るところ | 携帯の中のデータ |
|---|---|---|
| 更新したら調子が悪い | [前の版に戻す](#前の版に戻す) | 残る |
| garaho2k をやめる | [元の Android に戻す](#元の-android-に戻す) | 残すか消すかを選ぶ |
| `boot` を戻しても Android が起動しない | [最後の手段](#最後の手段-emmc-全体を書き戻す) | 保存した時点に戻る |

## 前の版に戻す

**起動ファイル（カーネルと initramfs）:** `install-cache.sh` が 1 つ前のものを残しています。

```sh
boot/standalone/out/install-cache.sh status      # previous と current のファイル名が違うこと
boot/standalone/out/install-cache.sh rollback
```

起動しなくなったときは、lk2nd を fastboot で待たせて、RAM から起動してから同じことをします。手順と、`previous` が使えないときの対処は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md#前世代への復帰と-ram-起動) にあります。入れた直後で一度も更新していない携帯には、前のものはありません。

**本体（rootfs）:** 前の版に戻すスクリプトは、まだありません。前の版のソースで作り直し、下の 1 の `remove` で消してから、[PHONE-INSTALL.md](PHONE-INSTALL.md) の 4 をやり直します。**写真、メモ、SMS、連絡先、設定は消えます。** 先に写しを取ってください。

## 元の Android に戻す

**入れる前に [PHONE-INSTALL.md](PHONE-INSTALL.md) の 2 で取った保存が必要です。** その携帯から取ったもの以外は使えません。

1. （任意）garaho2k のファイルを消します。**garaho2k で撮った写真、メモ、SMS、連絡先も消えます。** 残しておいても、Android の動作には影響しないはずです。
   lk2nd を fastboot で待たせてから、次を実行します。`/cache` に起動ファイルがあると garaho2k が起動するので、そのときは「[lk2nd を fastboot で待たせる](#lk2nd-を-fastboot-で待たせる)」を見てください。

   ```sh
   fastboot boot boot/out/boot-install-kyf39.img      # KYF31: boot-install.img
   fi2k remove
   ```
2. [書き込みモード](PHONE-INSTALL.md#書き込みモードkedlに入る)に入り、`boot` を戻します。

   ```sh
   fi2k restore-boot ~/$DEVICE-backup
   ```

   携帯の `boot` の中身が、`write-boot` が保存先に残した `lk2nd-written.img` と同じときだけ書きます。
   その後に別の lk2nd を書いた携帯や、このスクリプトを使わずに lk2nd を書いた携帯では、**いま入っている lk2nd のファイル**を最後に付けます（`fi2k restore-boot ~/$DEVICE-backup <いま入っている lk2nd>`）。作り直した lk2nd は、同じソースでも中身が少し変わるので、代わりには使えません。
3. 電池を外し、カードを抜いて電源を入れます。

`remove` は、手作業の更新で残した控え（`trixie.prev-…` など）を消さず、名前だけを表示します。

このスクリプトが変えるのは `boot`、`userdata`、`cache` だけなので、これで元に戻るはずです（未確認）。リカバリーや `system` は変えていません。

### 最後の手段: eMMC 全体を書き戻す

`restore-boot` で戻らないときだけの方法です。**無線の調整値などの領域や起動の部分も含めて、全部を上書きします。途中で止まると、書き込みモードにも入れなくなるおそれがあります。** この方法は一度も試していません。スクリプトにも入れていません。必ず、その携帯から取った保存を使います。

```sh
cd ~/$DEVICE-backup && sha256sum -c full_emmc.img.sha256
sudo python3 …/tools/kedl/kedl.py flash --full -i full_emmc.img
```

### lk2nd を fastboot で待たせる

【KYF39】電源を入れ、lk2nd が始まるところで電源キーを 1 秒ほど押したままにします。

どちらの機種でも、garaho2k が起動していれば、USB でつないで次を実行しても入れます【KYF39 では未確認】。

```sh
python3 tools/scripts/kyf31_mlsh.py "sync; chroot /data/local/trixie python3 -c 'import ctypes; ctypes.CDLL(None).syscall(88, 0xfee1dead, 672274793, 0xA1B2C3D4, b\"bootloader\")'"
```

## うまくいかないとき

書き込みモードに入れない、`write failed` や `MISMATCH` が出る、携帯につながらないときは、[PHONE-INSTALL.md](PHONE-INSTALL.md#うまくいかないとき) の表を見てください。

| 症状 | すること |
|---|---|
| `boot` の中身が違うと断られる | いま入っている lk2nd のファイルを指定しているかを見ます。どれか分からなければ、[PHONE-INSTALL.md](PHONE-INSTALL.md#うまくいかないとき) の最後のコマンドで元の `boot` を書きます（今の中身は確かめません） |
| ロゴが出て再起動を繰り返す | `boot` が正しくありません。書き込みモードには入れるので、`boot` を書き直します |

## 確認の状況

2026-12-31 の時点です。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| `install-cache.sh` での更新 | 確認済み | 確認済み |
| `install-cache.sh rollback` | 確認済み | 確認済み |
| 純正の `boot` を書き戻す | **未確認** | 道具だけ確認済み（2026-11-03。garaho2k を入れる前の携帯で、lk2nd が起動しなかったときに戻した） |
| lk2nd から純正の Android を RAM 起動 | 未確認 | 確認済み（garaho2k を入れる前） |
| `restore-boot`（機種と携帯の確認を含む） | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| `remove` | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| garaho2k を使った後の携帯で、Android が起動して使えること | **未確認** | **未確認** |
| eMMC 全体の書き戻し | **未確認** | **未確認** |
