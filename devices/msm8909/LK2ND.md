# KYF31 と KYF39 のブートローダー（lk2nd）

京セラの KYF31 と KYF39 では、起動部分（`boot`）を [lk2nd](https://github.com/ohayoyogi/lk2nd) に置き換えて使います。この文書は、**元の中身の保存、lk2nd の書き込み、元の Android への戻し方**です。garaho2k の本体を入れる手順は [PHONE-INSTALL.md](../../docs/PHONE-INSTALL.md)、本体がブートローダーに求めることは [BOOTLOADER.md](../../docs/BOOTLOADER.md) にあります。

> **ここの手順は、まだ実機で最初から最後まで通していません。** どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。文鎮化やデータの消失が起きても困らない携帯で試してください。

- 印の無いところは**両機種で共通**です。片方だけのところには【KYF39】【KYF31】、分からないところには【KYF39 では未確認】と書きます。
- コマンドはリポジトリの一番上で、最初に機種を決めてから実行します（PHONE-INSTALL.md と同じです）。

  ```sh
  # PC
  export DEVICE=kyf39        # KYF31 なら kyf31
  alias fi2k="scripts/first-install.py --device $DEVICE"
  ```

| したいこと | 見るところ |
|---|---|
| 初めて入れる準備 | 1 → 2 → 3 の順。終わったら [PHONE-INSTALL.md の 3](../../docs/PHONE-INSTALL.md#3-本体を入れる) へ |
| fastboot に入る | [lk2nd を fastboot で待たせる](#lk2nd-を-fastboot-で待たせる) |
| 元の Android に戻す | [元の Android に戻す](#元の-android-に戻す) |

ここのコマンドは、すべて PC で打ちます。各段に、手で行うコマンドと、同じことを確認を付けて行う道具 `fi2k`（[`scripts/first-install.py`](../../scripts/first-install.py)）の両方を書きます。道具は、実行するコマンドを `[PC]` の後に表示します。`fi2k --dry-run write-boot …` のように付けると、表示だけで終わります。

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
| 2 | eMMC 全体を保存して照合（道具では `backup`） | なし |
| 3 | 起動部分（`boot`）を lk2nd に置き換え（道具では `write-boot`） | **`boot` だけ** |

道具を使うと、書き込む段は、何が変わるかを表示して止まります。機種名（`KYF39` か `KYF31`）を手で入力したときだけ進み、確認を省くオプションはありません。
2 の保存と照合を終えるまで、携帯には何も書き込まないでください。元に戻すときに必要です。

## 用意するもの

- FAT32 の microSD カード（中身を消してよいもの）
- PC の空き容量。保存に約 17 GB（ビルドとは別）
- PC のコマンド: `python3`（3.9 以降）と pyusb、libusb、`fastboot`、`sudo`（Ubuntu では `python3-usb`、`libusb-1.0-0`、`fastboot`）

## 1. lk2nd と道具を用意する

使う lk2nd の版は、[`versions.lock`](../../versions.lock) の `LK2ND_KYF31_COMMIT` と `LK2ND_KYF39_COMMIT` です。ソースと、lk2nd そのものの説明は lk2nd のリポジトリにあります。次のコマンドは、その版を取ってきて作り、携帯が受け付ける形に署名します（`build-all.sh` を実行してあれば、もうできています）。

```sh
# PC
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
3. 電源を入れて USB で PC につなぎます。【KYF31】ランプが緑に光ります。【KYF39 では未確認】ランプの色。色は見ずに、次の `lsusb` で確かめてください。
4. `lsusb` に `0482:0a7f` が出れば入れています（両機種で確認済み）。

抜けるときは、電池を外してカードを抜き、電池を戻して電源を入れます。
ツールは終わるたびに携帯を再起動します。**入った直後しか通信できない**ので、次のコマンドの前には毎回、電池を外して入れ直してください。カードは入れたままで構いません。

### 保存する

どちらの方法でも、携帯には何も書き込みません。読み出しは約 7.8 GB で、2 時間半から 3 時間かかります。PC がスリープしないようにしてください。`sudo` は、USB の装置を直接開くために使います。

#### 手で行う

1. 書き込みモードに入れて、全体を読み出します。

   ```sh
   # PC
   mkdir -m 700 ~/$DEVICE-backup
   sudo python3 tools/kedl/kedl.py dump --full -o ~/$DEVICE-backup/full_emmc.img
   ```

   途中で止まったら、入り直して、続きから読みます。

   ```sh
   # PC
   sudo python3 tools/scripts/kyf31_resume_dump.py ~/$DEVICE-backup/full_emmc.img
   ```

   **確かめること。** 大きさが、ちょうど 7818182656 バイトであること（`ls -l ~/$DEVICE-backup`）。
2. もう一度入り直して、照合します。読み出したファイルをパーティションごとに分け、それぞれの値を、携帯の側で計算した値と比べます。**1 の後に Android を起動しないでください。** 中身が変わり、照合に失敗します。

   ```sh
   # PC
   sudo python3 tools/scripts/kyf31_verify_dump.py ~/$DEVICE-backup/full_emmc.img ~/$DEVICE-backup/parts
   sudo chown -R $(id -u):$(id -g) ~/$DEVICE-backup
   grep -v ' OK$' ~/$DEVICE-backup/parts/verify.txt
   grep -a -o -m 1 'ro.product.model=[A-Za-z0-9]*' ~/$DEVICE-backup/parts/system.img
   grep -c -a lk2nd ~/$DEVICE-backup/parts/boot.img
   ```

   **確かめること。**
   - 1 つ目の `grep` に、見出しの行と `bootwork` のほかは出ないこと。`bootwork` は起動のたびに変わるので、違っていても正常です。
   - 2 つ目が、手元の携帯の機種（`KYF39` か `KYF31`）であること。
   - 3 つ目が `0` であること。`0` でなければ、すでに lk2nd が入った携帯の保存で、元の `boot` は入っていません。
3. チェックサムを残し、うっかり書き換えないようにします。

   ```sh
   # PC
   (cd ~/$DEVICE-backup && sha256sum full_emmc.img > full_emmc.img.sha256 && chmod 400 full_emmc.img parts/*.img)
   ```

#### 道具で行う

```sh
# PC
fi2k backup ~/$DEVICE-backup
```

- 上の 1 から 3 と確認を続けて行います。書き込みモードに入れるところで、Enter を待って止まります。
- 途中で止まったら、入り直して同じコマンドを実行すると、続きから読みます。手で 1 まで終えた保存を指定すると、2 から始めます。
- `The backup is complete and checked` と出るまで、次へ進まないでください。
- 道具の `write-boot` と `restore-boot` は、`backup` が最後に置く `OK` というファイルのある保存だけを受け付けます。手で 3 まで行った保存は、この後も手のコマンドで使えます。

すでに garaho2k が入っている携帯も保存できますが、元の `boot` が入っていないので、Android に戻すのには使えません（道具は断ります）。**未改造のうちに取った保存を、必ず残してください。**

**保存したものは、別のディスクにも写しを取ってください。人には渡さないでください。** 写真やメッセージのほか、IMEI や無線の調整値など、その携帯だけの情報が入っています。ほかの携帯に書くこともできません。画面に出るシリアル番号も、公開の場に貼らないでください。

## 3. `boot` を lk2nd に置き換える

書き換えるのは `boot` だけです。書いた後、元の Android は電源を入れても起動しなくなります。2 の保存があれば戻せます。

### 手で行う

書き込みモードに入れ、まず `--write` を**付けずに**実行します。確認だけをして、何も書きません。

```sh
# PC
sudo python3 tools/scripts/kyf31_flash_part.py boot boot/out/lk2nd-$DEVICE/lk2nd-$DEVICE-signed.img \
    --expect ~/$DEVICE-backup/parts/boot.img --device-id ~/$DEVICE-backup/parts/device-id
```

| 指定 | 意味 |
|---|---|
| `boot` | 書く場所。`boot` と `recovery` のほかは受け付けない |
| `--expect` | 今の `boot` が、このファイル（保存した元の `boot`）と同じでなければやめる |
| `--device-id` | 保存を取った携帯でなければやめる |
| `--write` | 本当に書く |

```text
boot: write boot/out/lk2nd-kyf39/lk2nd-kyf39-signed.img (sum …), only if it now holds …/parts/boot.img (sum …)
boot now: sum …
checks passed; dry run, not writing
```

**確かめること。** `checks passed` と出ること。`nothing written` と出たら、理由を「[うまくいかないとき](#うまくいかないとき)」で調べます。lk2nd のファイル名が、手元の機種のものかも見てください。この道具は、lk2nd がどの機種用かを調べません。

書き込みモードに入り直して、`--write` を付けて実行します。**終わるまで、USB と電池を外さないでください。**

```sh
# PC
sudo python3 tools/scripts/kyf31_flash_part.py boot boot/out/lk2nd-$DEVICE/lk2nd-$DEVICE-signed.img \
    --expect ~/$DEVICE-backup/parts/boot.img --device-id ~/$DEVICE-backup/parts/device-id --write
```

**確かめること。** 最後の行が `VERIFIED` であること。`MISMATCH` や `write failed` なら、電池を外さずに「[うまくいかないとき](#うまくいかないとき)」へ進みます。

`VERIFIED` を見たら、書いた lk2nd の写しを残します。元に戻すときに使うので、消さないでください。

```sh
# PC
cp boot/out/lk2nd-$DEVICE/lk2nd-$DEVICE-signed.img ~/$DEVICE-backup/lk2nd-written.img
```

### 道具で行う

```sh
# PC
fi2k write-boot ~/$DEVICE-backup boot/out/lk2nd-$DEVICE/lk2nd-$DEVICE-signed.img
```

lk2nd と保存が指定した機種のものかも調べたうえで、機種名の入力を待ち、上の `--write` の書き込みと `cp` をします。

### 書いた後

終わったら電池を外し、**カードを抜いて**電源を入れます。`/cache` に起動ファイルが無いので、lk2nd は fastboot で待ちます。ここから先、元の Android は電源を入れても起動しません。

【KYF39】ケーブルを挿したまま電源を入れると、lk2nd の画面が出ても `fastboot devices` に何も出ない（または 25 秒ほどで消える）ことがあります。画面が出てからケーブルを挿し直すと出ます。原因は分かっていません。

**`fastboot devices` に携帯が出たら、準備は終わりです。** [PHONE-INSTALL.md の 3](../../docs/PHONE-INSTALL.md#3-本体を入れる) に進んでください。

`modemst1/2`、`fsg`、`fsc`、`persist`、`cdt`、`aboot`、`sbl1` には、絶対に書き込まないでください。

## lk2nd を fastboot で待たせる

- `/cache` に起動ファイルが無いか、正しく外れていなければ、電源を入れるだけで待ちます。
- 起動ファイルがあるときは、電源を入れ、lk2nd が始まるところ（5 秒の間）で電源キーを 1 秒ほど押したままにします。
- garaho2k が起動していれば、USB でつないで次を実行しても入れます（両機種で確認済み。`timed out` と出ますが、正常です）。

  ```sh
  # PC
  python3 tools/scripts/kyf31_mlsh.py "sync; chroot /data/local/trixie python3 -c 'import ctypes; ctypes.CDLL(None).syscall(88, 0xfee1dead, 672274793, 0xA1B2C3D4, b\"bootloader\")'"
  ```

`lsusb` では `18d1:d00d` です。

カーネルが起動に失敗したときは、電池を外さずに lk2nd に戻れば、直前のカーネルの記録を取り出せます。

```sh
# PC
fastboot oem ramoops console
fastboot get_staged ramoops.txt
```

`fastboot oem log` は、USB が止まるので使わないでください。

## 元の Android に戻す

**2 で取った保存が必要です。** その携帯から取ったもの以外は使えません。

1. （任意）garaho2k のファイルを消します。残しておいても、Android の動作には影響しないはずです。手順は [PHONE-RESTORE.md](../../docs/PHONE-RESTORE.md#garaho2k-を携帯から消す) にあります。`boot` を戻した後では消せないので、消すなら先に行います。
2. [書き込みモード](#書き込みモードkedlに入る)に入り、`boot` を戻します。3 の書き込みと、書くファイルと `--expect` が入れ替わるだけです。

   手で行うとき（先に `--write` を付けずに実行して、`checks passed` を確かめます）:

   ```sh
   # PC
   sudo python3 tools/scripts/kyf31_flash_part.py boot ~/$DEVICE-backup/parts/boot.img \
       --expect ~/$DEVICE-backup/lk2nd-written.img --device-id ~/$DEVICE-backup/parts/device-id --write
   ```

   道具で行うとき（機種名の入力を待ってから、同じことをします）:

   ```sh
   # PC
   fi2k restore-boot ~/$DEVICE-backup
   ```

   **確かめること。** `VERIFIED` と出ること。

   携帯の `boot` の中身が、書いたときに残した `lk2nd-written.img` と同じときだけ書きます。
   その後に別の lk2nd を書いた携帯や、写しを残さなかった携帯では、**いま入っている lk2nd のファイル**を代わりに指定します（手なら `--expect`、道具なら `fi2k restore-boot ~/$DEVICE-backup <いま入っている lk2nd>`）。作り直した lk2nd は、同じソースでも中身が少し変わるので、代わりには使えません。
3. 電池を外し、カードを抜いて電源を入れます。

garaho2k とここの手順が変えるのは `boot`、`userdata`、`cache` だけなので、これで元に戻るはずです（未確認）。リカバリーや `system` は変えていません。

### 最後の手段: eMMC 全体を書き戻す

上の方法で戻らないときだけのものです。**無線の調整値などの領域や起動の部分も含めて、全部を上書きします。途中で止まると、書き込みモードにも入れなくなるおそれがあります。** この方法は一度も試していません。道具にも入れていません。必ず、その携帯から取った保存を使います。

```sh
# PC
(cd ~/$DEVICE-backup && sha256sum -c full_emmc.img.sha256)
sudo python3 tools/kedl/kedl.py flash --full -i ~/$DEVICE-backup/full_emmc.img
```

## うまくいかないとき

| 症状 | すること |
|---|---|
| `KEDL handshake failed`、`KEDL device not found` | 電池を外して書き込みモードに入り直し、すぐに実行します |
| 書き込みモードに入らない | カードが FAT32 か、ファイル名に `.txt` が付いていないか、中身が `DEVKEYDL` かを見ます |
| 照合で違いが出た | その保存は使わず、別の場所に 2 をやり直します |
| `write failed`、`MISMATCH` | **電池を外さず、まず USB を確かめます。** 書き込みモードは `boot` より前の部分にあるので、入り直せます。`boot` が途中まで書かれていると、`--expect` の確認に合わず、書き込みを断ります。下のコマンドで元の `boot` を書きます |
| `boot` の中身が違うと断られる | いま入っている lk2nd のファイルを指定しているかを見ます。どれか分からなければ、下のコマンドで元の `boot` を書きます（今の中身は確かめません） |
| lk2nd にしたら画面が止まる、USB に何も出ない | [元の Android に戻す](#元の-android-に戻す)の 2 で `boot` を戻します |
| ロゴが出て再起動を繰り返す | `boot` が正しくありません。書き込みモードには入れるので、`boot` を書き直します |

元の `boot` を、今の中身を確かめずに書くコマンド（保存を取った携帯かどうかは確かめます）:

```sh
# PC
sudo python3 tools/scripts/kyf31_flash_part.py boot \
    ~/$DEVICE-backup/parts/boot.img --device-id ~/$DEVICE-backup/parts/device-id --write
```

道具の `write-boot` と `restore-boot` も、中でこの [`kyf31_flash_part.py`](../../tools/scripts/kyf31_flash_part.py) を使います。GPT の位置と大きさを確かめ、`--expect` を付けると今の `boot` の中身（携帯の側で計算した値）も確かめて、違えば書かずに終わります。書いた後は、読み戻した値と照合します。

## 確認の状況

2026-12-31 の時点です。「中のスクリプトだけ」は、`kedl.py`、`kyf31_verify_dump.py`、`kyf31_flash_part.py` を単独で使った、という意味です。手で行う方法と同じスクリプトですが、この文書のとおりのコマンドで通したわけではありません。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| 書き込みモードに入る | 確認済み | 確認済み |
| `backup`: eMMC 全体の読み出しと照合 | 中のスクリプトだけ確認済み | 中のスクリプトだけ確認済み |
| `write-boot`: `boot` への lk2nd の書き込みと照合 | 中のスクリプトだけ確認済み | 中のスクリプトだけ確認済み |
| 同じ携帯かどうかの確認（`--device-id`） | **未確認**（偽の装置だけ） | **未確認**（同じ） |
| 純正の `boot` を書き戻す | **未確認** | 中のスクリプトだけ確認済み（2026-11-03。garaho2k を入れる前の携帯で、lk2nd が起動しなかったときに戻した） |
| lk2nd から純正の Android を RAM 起動 | 未確認 | 確認済み（garaho2k を入れる前） |
| この文書のコマンドを手で打って、2、3、元の Android に戻すを通す | **未確認**（偽の装置だけ） | **未確認**（同じ） |
| 今の英語の表示の `backup`、`write-boot` と `--dry-run` | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| `restore-boot`（機種と携帯の確認を含む） | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| garaho2k を使った後の携帯で、Android が起動して使えること | **未確認** | **未確認** |
| eMMC 全体の書き戻し | **未確認** | **未確認** |

PC でのリハーサルは [PHONE-INSTALL.md](../../docs/PHONE-INSTALL.md#確認の状況) にあります。
