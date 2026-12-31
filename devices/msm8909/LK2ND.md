# KYF31 と KYF39 のブートローダー（lk2nd）

京セラの KYF31 と KYF39 では、起動部分（`boot`）を [lk2nd](https://github.com/ohayoyogi/lk2nd) に置き換えて使います。この文書では、**元の中身の保存、lk2nd の書き込み、元の Android への戻し方**を説明します。garaho2k の本体を入れる手順は [PHONE-INSTALL.md](../../docs/PHONE-INSTALL.md)、本体がブートローダーに求めることは [BOOTLOADER.md](../../docs/BOOTLOADER.md) にあります。

> **ここの手順は、まだ実機で最初から最後まで通していません。** どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。文鎮化やデータの消失が起きても困らない携帯で試してください。

- 印の無いところは**両機種で共通**です。片方だけのところには【KYF39】【KYF31】、分からないところには【KYF39 では未確認】と書きます。
- コマンドはリポジトリの一番上で、最初に機種を決めてから実行します（PHONE-INSTALL.md と同じです）。

  ```sh
  export DEVICE=kyf39        # KYF31 なら kyf31
  alias fi2k="scripts/first-install.py --device $DEVICE"
  ```

| したいこと | 見るところ |
|---|---|
| 初めて入れる準備 | 1 → 2 → 3 の順。終わったら [PHONE-INSTALL.md の 3](../../docs/PHONE-INSTALL.md#3-本体を入れる) へ |
| fastboot に入る | [lk2nd を fastboot で待たせる](#lk2nd-を-fastboot-で待たせる) |
| 元の Android に戻す | [元の Android に戻す](#元の-android-に戻す) |

コマンドは、すべて PC で実行します。道具 `fi2k`（[`scripts/first-install.py`](../../scripts/first-install.py)）は、中で動くコマンドを、実行する前に `[PC]` に続けて表示します。`fi2k --dry-run write-boot …` のように `--dry-run` を付けると、表示だけで終わります。「中で動くコマンド」は中身の説明で、打つためのものではありません（[道具がすること](../../docs/PHONE-INSTALL.md#道具がすること)）。

### 機種で違うところ

| | KYF39 | KYF31 |
|---|---|---|
| USB の端子 | Type-C | microUSB |
| lk2nd の画面で PC に出ないとき | ケーブルを挿し直すと出る（下の 3） | 記録なし |
| 書き込みモードのランプ | 記録なし | 緑 |
| パーティション | 42 個（末尾だけ違う） | 41 個 |
| 使う `boot`、`cache`、`userdata` の位置 | 同じ | 同じ |

### 書き込みと携帯の変化

| 段 | すること | 携帯への書き込み |
|---|---|---|
| 1 | lk2nd と道具を用意する | なし |
| 2 | `backup`: eMMC 全体を保存して照合 | なし |
| 3 | `write-boot`: 起動部分（`boot`）を lk2nd に置き換え | **`boot` だけ** |

書き込む段は、何が変わるかを表示して止まります。機種名（`KYF39` か `KYF31`）を手で入力したときだけ進み、確認を省くオプションはありません。
2 の保存と照合を終えるまで、携帯には何も書き込まないでください。元に戻すときに必要です。

## 用意するもの

- FAT32 の microSD カード（中身を消してよいもの）
- PC の空き容量: 保存に約 17 GB（ビルドとは別）
- PC のコマンドとライブラリ: `python3`（3.9 以降）、pyusb、libusb、`fastboot`、`sudo`（Ubuntu では `python3-usb`、`libusb-1.0-0`、`fastboot`）

## 1. lk2nd と道具を用意する

使う lk2nd の版は、[`versions.lock`](../../versions.lock) の `LK2ND_KYF31_COMMIT` と `LK2ND_KYF39_COMMIT` です。ソースと、lk2nd そのものの説明は lk2nd のリポジトリにあります。次のコマンドは、その版を取ってきて作り、携帯が受け付ける形に署名します（`build-all.sh` を実行してあれば、もうできています）。

```sh
make lk2nd DEVICE=$DEVICE    # boot/out/lk2nd-<機種>/lk2nd-<機種>-signed.img
make kedl                    # 書き込みモードで携帯と話すツール（tools/kedl）
```

## 2. eMMC 全体を保存する

### 書き込みモード（KEDL）に入る

1. microSD カードの一番上に、`NOTPUSH` という名前（拡張子なし）のファイルを作り、中に `DEVKEYDL` と書きます。

   ```sh
   printf DEVKEYDL > /media/…/NOTPUSH
   ```
2. 携帯の電源を切って電池を外し、カードを入れて、電池を戻します。カードの差し込み口は、両機種とも電池の裏です。
3. 電源を入れて USB で PC につなぎます。【KYF31】ランプが緑に光ります。【KYF39 では未確認】ランプの色は分かっていないため、色は見ずに次の `lsusb` で確かめてください。
4. `lsusb` に `0482:0a7f` が出れば入れています（両機種で確認済み）。

抜けるときは、電池を外してカードを抜き、電池を戻して電源を入れます。
ツールは終わるたびに携帯を再起動します。**入った直後しか通信できない**ので、次のコマンドの前には毎回、電池を外して入れ直し、電源を入れてください。カードは入れたままで構いません。

### 保存する

```sh
fi2k backup ~/$DEVICE-backup
```

携帯には何も書き込みません。読み出しは約 7.8 GB で、2 時間半から 3 時間かかります。PC がスリープしないようにしてください。書き込みモードに入る場面（読み出し前と照合前の 2 回）で、Enter を待って止まります。

- 途中で止まったら、入り直して同じコマンドを実行すると、続きから読みます。
- 読み終わると、もう一度入り直すように言われます。携帯の側で計算した値と、パーティションごとに照合します。**この間に Android を起動しないでください。** 中身が変わり、照合に失敗します。
- 起動のたびに変わる `bootwork` だけは、違っていても正常です（`verify bootwork   NG` と出ます）。
- `The backup is complete and checked` と出るまで、次へ進まないでください。`write-boot` は、照合の済んだ保存が無いと動きません。

中で動くコマンド:

```text
[PC] sudo python3 tools/kedl/kedl.py dump --full -o …/full_emmc.img
[PC] sudo python3 tools/scripts/kyf31_verify_dump.py …/full_emmc.img …/parts
[PC] cd … && sha256sum full_emmc.img > full_emmc.img.sha256 && chmod 400 full_emmc.img parts/*.img
```

1 行目が全体の読み出し（続きからのときは `kyf31_resume_dump.py`）、2 行目がパーティションごとに分けて照合、3 行目がチェックサムの記録と書き込みの禁止です。`sudo` は、USB の装置を直接開くために使います。このほかに、保存した Android の機種名が `--device` と同じことを確かめます。

すでに garaho2k が入っている携帯も保存できますが、元の `boot` が入っていないので、`write-boot` と `restore-boot` には使えません（道具が断ります）。**未改造のうちに取った保存を、必ず残してください。**

**保存したものは、別のディスクにも写しを取ってください。人には渡さないでください。** 写真やメッセージのほか、IMEI や無線の調整値など、その携帯だけの情報が入っています。ほかの携帯に書くこともできません。画面に出るシリアル番号も、公開の場に貼らないでください。

## 3. `boot` を lk2nd に置き換える

書き換えるのは `boot` だけです。書いた後、元の Android は電源を入れても起動しなくなります。2 の保存があれば戻せます。

```sh
fi2k write-boot ~/$DEVICE-backup boot/out/lk2nd-$DEVICE/lk2nd-$DEVICE-signed.img
```

lk2nd と保存が、どちらも指定した機種のものかを調べてから、止まります。

```text
This will write to the phone:
  boot: replaced by lk2nd. Android no longer starts (restore-boot puts it back).
Android's data, the modem's areas and all other partitions stay as they are.
Do not unplug USB or the battery until it is done.

Type KYF39 to continue, anything else to stop without changes:
```

機種名を入力し、書き込みモードに入れて Enter を押すと書きます。中で動くコマンド:

```text
[PC] sudo python3 tools/scripts/kyf31_flash_part.py boot boot/out/lk2nd-kyf39/lk2nd-kyf39-signed.img --expect …/parts/boot.img --device-id …/parts/device-id --write
[PC] cp boot/out/lk2nd-kyf39/lk2nd-kyf39-signed.img …/lk2nd-written.img
```

| 指定 | 意味 |
|---|---|
| `boot` | 書く場所。`boot` と `recovery` のほかは受け付けない |
| `--expect` | 今の `boot` が、このファイル（保存した元の `boot`）と同じでなければ、書かずにやめる |
| `--device-id` | 保存を取った携帯でなければ、書かずにやめる |
| `--write` | 本当に書く（無ければ、確認だけで終わる） |

正常なら、最後に `VERIFIED` と出ます。

```text
boot now: sum …
boot after: sum … vs …: VERIFIED
```

- `nothing written` と出たら、何も変わっていません。理由を「[うまくいかないとき](#うまくいかないとき)」で調べます。
- `MISMATCH` や `write failed` なら、**電池を外さずに**「[うまくいかないとき](#うまくいかないとき)」へ進みます。

道具は、書いた lk2nd の写しを保存先に `lk2nd-written.img` として残します。元に戻すときに使うので、消さないでください。

### 書いた後

終わったら電池を外し、**カードを抜いて**電源を入れます。`/cache` に起動ファイルが無いので、lk2nd は fastboot で待ちます。ここから先、元の Android は電源を入れても起動しません。

【KYF39】ケーブルを挿したまま電源を入れると、lk2nd の画面が出ても `fastboot devices` に何も出ない（または 25 秒ほどで消える）ことがあります。画面が出てからケーブルを挿し直すと出ます。原因は分かっていません。

**`fastboot devices` に携帯が出たら、準備は終わりです。** [PHONE-INSTALL.md の 3](../../docs/PHONE-INSTALL.md#3-本体を入れる) に進んでください。

`modemst1/2`、`fsg`、`fsc`、`persist`、`cdt`、`aboot`、`sbl1` には、絶対に書き込まないでください。

## lk2nd を fastboot で待たせる

- `/cache` に起動ファイルが無いときや、`/cache` が正しく外れていない（アンマウントされていない）ときは、電源を入れるだけで待ちます。
- 起動ファイルがあるときは、電源を入れ、lk2nd が始まるところ（5 秒の間）で電源キーを 1 秒ほど押したままにします。
- garaho2k が起動していれば、USB でつないで次を実行しても入れます（両機種で確認済み。`timed out` と出ますが、正常です）。

  ```sh
  python3 tools/scripts/kyf31_mlsh.py "sync; chroot /data/local/trixie python3 -c 'import ctypes; ctypes.CDLL(None).syscall(88, 0xfee1dead, 672274793, 0xA1B2C3D4, b\"bootloader\")'"
  ```

`lsusb` では `18d1:d00d` です。

カーネルが起動に失敗したときは、電池を外さずに lk2nd に戻れば、直前のカーネルの記録を取り出せます。

```sh
fastboot oem ramoops console
fastboot get_staged ramoops.txt
```

`fastboot oem log` は、USB が止まるので使わないでください。

## 元の Android に戻す

**2 で取った保存が必要です。** その携帯から取ったもの以外は使えません。

1. （任意）garaho2k のファイルを消します。残しておいても、Android の動作には影響しないはずです。手順は [PHONE-RESTORE.md](../../docs/PHONE-RESTORE.md#garaho2k-を携帯から消す) にあります。`boot` を戻した後では消せないので、消すなら先に行います。
2. [書き込みモード](#書き込みモードkedlに入る)に入り、`boot` を戻します。

   ```sh
   fi2k restore-boot ~/$DEVICE-backup
   ```

   何が変わるかを表示して機種名の入力を待ち、保存した元の `boot` を書きます。`VERIFIED` と出れば終わりです。中で動くのは 3 と同じコマンドで、書くファイルと `--expect` が入れ替わります。

   ```text
   [PC] sudo python3 tools/scripts/kyf31_flash_part.py boot …/parts/boot.img --expect …/lk2nd-written.img --device-id …/parts/device-id --write
   ```

   携帯の `boot` の中身が、書いたときに残した `lk2nd-written.img` と同じときだけ書きます。
   その後に別の lk2nd を書いた携帯や、この道具を使わずに lk2nd を書いた携帯では、**いま入っている lk2nd のファイル**を最後に付けます（`fi2k restore-boot ~/$DEVICE-backup <いま入っている lk2nd>`）。作り直した lk2nd は、同じソースでも中身が少し変わるので、代わりには使えません。
3. 電池を外し、カードを抜いて電源を入れます。

garaho2k とここの手順が変えるのは `boot`、`userdata`、`cache` だけなので、これで元に戻るはずです（未確認）。リカバリーや `system` は変えていません。

### 最後の手段: eMMC 全体を書き戻す

上の方法で戻らないときだけのものです。**無線の調整値などの領域や起動に関わる部分も含めて、全部を上書きします。途中で止まると、書き込みモードにも入れなくなるおそれがあります。** この方法は一度も試していません。道具にも入れていません。必ず、その携帯から取った保存を使います。

```sh
(cd ~/$DEVICE-backup && sha256sum -c full_emmc.img.sha256)
sudo python3 tools/kedl/kedl.py flash --full -i ~/$DEVICE-backup/full_emmc.img
```

## うまくいかないとき

| 症状 | すること |
|---|---|
| `KEDL handshake failed`、`KEDL device not found` | 電池を外して書き込みモードに入り直し、すぐに実行します |
| 書き込みモードに入らない | カードが FAT32 か、ファイル名に `.txt` が付いていないか、中身が `DEVKEYDL` かを見ます |
| 照合で違いが出た（`bootwork` 以外） | その保存は使わず、保存先を別の場所にして 2 をやり直します |
| `write failed`、`MISMATCH` | **電池を外さず、まず USB を確かめます。** 書き込みモードは `boot` より前の部分にあるので、入り直せます。`boot` が途中まで書かれていると、`--expect` の確認に合わず、書き込みを断ります。下のコマンドで元の `boot` を書きます |
| `boot` の中身が違うと断られる | 今入っている lk2nd のファイルを指定しているかを見ます。どれか分からなければ、下のコマンドで元の `boot` を書きます（今の中身は確かめません） |
| lk2nd にしたら画面が止まる、USB に何も出ない | [元の Android に戻す](#元の-android-に戻す)の 2 で `boot` を戻します |
| ロゴが出て再起動を繰り返す | `boot` が正しくありません。書き込みモードには入れるので、`boot` を書き直します |

元の `boot` を、今の中身を確かめずに書くコマンド（保存を取った携帯かどうかは確かめます）:

```sh
sudo python3 tools/scripts/kyf31_flash_part.py boot \
    ~/$DEVICE-backup/parts/boot.img --device-id ~/$DEVICE-backup/parts/device-id --write
```

道具の `write-boot` と `restore-boot` も、中でこの [`kyf31_flash_part.py`](../../tools/scripts/kyf31_flash_part.py) を使います。GPT の位置と大きさを確かめ、`--expect` を付けると今の `boot` の中身（携帯の側で計算した値）も確かめて、違えば書かずに終わります。書いた後は、読み戻した値と照合します。

## 確認の状況

2026-12-31 の時点です。「中のスクリプトだけ」は、`kedl.py`、`kyf31_verify_dump.py`、`kyf31_flash_part.py` を単独で使った、という意味です。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| 書き込みモードに入る | 確認済み | 確認済み |
| `backup`: eMMC 全体の読み出しと照合 | 中のスクリプトだけ確認済み | 中のスクリプトだけ確認済み |
| `write-boot`: `boot` への lk2nd の書き込みと照合 | 中のスクリプトだけ確認済み | 中のスクリプトだけ確認済み |
| 同じ携帯かどうかの確認（`--device-id`） | **未確認**（偽の装置だけ） | **未確認**（同じ） |
| 純正の `boot` を書き戻す | **未確認** | 中のスクリプトだけ確認済み（2026-11-03。garaho2k を入れる前、lk2nd が起動しない状態からの書き戻し） |
| lk2nd から純正の Android を RAM 起動 | **未確認** | 確認済み（garaho2k を入れる前） |
| 今の英語表示の `backup`、`write-boot` と `--dry-run` | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| `restore-boot`（機種と携帯の確認を含む） | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| garaho2k を使った後の携帯で、Android が起動して使えること | **未確認** | **未確認** |
| eMMC 全体の書き戻し | **未確認** | **未確認** |

PC でのリハーサルは [PHONE-INSTALL.md](../../docs/PHONE-INSTALL.md#確認の状況) にあります。
