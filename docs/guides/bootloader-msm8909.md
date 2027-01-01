# ブートローダー（lk2nd）の準備と復元（KYF31 / KYF39）

京セラ KYF31 および KYF39 では、`boot` パーティションを [lk2nd](https://github.com/ohayoyogi/lk2nd) に置き換えて garaho2k を起動します。本書では、eMMC の全体バックアップ、lk2nd の書き込み、fastboot 待機、および純正 Android への復元手順を説明します。

- garaho2k 本体のインストール手順: [初回インストール手順](install.md)
- garaho2k 本体の削除とロールバック: [復元とアンインストール手順](restore.md)
- ブートローダーの共通要件仕様: [ブートローダー要件仕様](../architecture/bootloader-spec.md)

> **作業に伴うリスク:** `boot` パーティションを書き換えると、純正の `boot` を復元するまで Android は起動しなくなります。書き込みに失敗すると端末が起動不能になったりデータを失ったりするおそれがあるため、問題のない端末で実施し、必ず手順 2 のバックアップと検証を完了してから書き込んでください。

---

## 表記と共通コマンド

- 特に記載のない手順は **KYF31 / KYF39 共通** です。片方のみに該当する内容は【KYF39】【KYF31】と示します。
- コマンドはすべて Linux PC で、リポジトリのルートディレクトリから実行します。

```sh
export DEVICE=kyf39        # KYF31 の場合は kyf31
alias fi2k="scripts/first-install.py --device $DEVICE"
```

| 目的 | 参照先 |
|---|---|
| 初回導入の準備 | 手順 1 → 2 → 3 を実施後、[初回インストール手順 3](install.md#3-本体のインストール) へ |
| fastboot で待機させる | [fastboot 待機状態にする](#fastboot-待機状態にする) |
| 純正 Android へ戻す | [純正 Android への復元](#純正-android-への復元) |

`fi2k`（[`scripts/first-install.py`](../../scripts/first-install.py)）は実行するコマンドを事前に `[PC]` 付きで表示し、端末へ書き込むステップでは機種名の入力を必須とします。`--dry-run` を付けると実行予定のコマンドだけを確認できます。

### 機種間の主な違い

| 項目 | KYF39 | KYF31 |
|---|---|---|
| USB 端子 | USB Type-C | microUSB |
| パーティション数 | 42 個（末尾構成のみ異なる） | 41 個 |
| `boot` / `cache` / `userdata` の位置 | 同一（p10 / p17 / p18） | 同一（p10 / p17 / p18） |
| fastboot 認識時の補足 | ケーブルを挿したまま起動すると認識されない場合があり、lk2nd 画面表示後に挿し直す | — |

### 準備ステップの概要

| ステップ | 内容 | 端末への書き込み先 |
|---|---|---|
| 1 | lk2nd イメージと KEDL ツールの準備 | なし |
| 2 | `fi2k backup` で eMMC 全体のバックアップと照合 | なし |
| 3 | `fi2k write-boot` で `boot` を lk2nd へ置き換え | `boot` パーティションのみ |

---

## 前提条件

- FAT32 でフォーマットした microSD カード（中身を消去してよいもの）
- PC の空き容量: バックアップ用に約 17 GB（ビルド用とは別）
- PC 側の必須パッケージ: `python3`（3.9 以降）、pyusb、libusb、`fastboot`、`sudo`（Ubuntu では `python3-usb`、`libusb-1.0-0`、`fastboot`）

---

## 1. lk2nd イメージと KEDL ツールの準備

使用する lk2nd のコミットは [`versions.lock`](../../versions.lock) の `LK2ND_KYF31_COMMIT` / `LK2ND_KYF39_COMMIT` で固定しています。次のコマンドで lk2nd のビルド・AVB1 署名と KEDL ツールの取得を行います（`scripts/build-all.sh` を実行済みであれば lk2nd は生成済みです）。

```sh
make lk2nd DEVICE=$DEVICE    # boot/out/lk2nd-<機種>/lk2nd-<機種>-signed.img
make kedl                    # KEDL 通信ツール（tools/kedl）
```

---

## 2. eMMC 全体のバックアップ

### KEDL モード（書き込みモード）に入る

1. microSD カードのルート直下に、拡張子なしで `NOTPUSH` というファイルを作成し、`DEVKEYDL` と書き込みます。

   ```sh
   printf DEVKEYDL > /media/…/NOTPUSH
   ```

2. 端末の電源を切り、電池を外して microSD カードを挿入し（両機種とも電池の裏にスロットがあります）、電池を戻します。
3. 電源を入れて USB で PC に接続します（【KYF31】通知ランプが緑色に点灯します）。
4. PC で `lsusb` を実行し、`0482:0a7f` が表示されることを確認します。

KEDL モードから抜けるときは、電池を外して microSD カードを抜き、電池を戻して電源を入れます。  
KEDL ツールは 1 回の実行ごとに端末を再起動します。**KEDL モードは入った直後のみ通信できるため、次のコマンドを実行する前には毎回、電池を入れ直して電源を入れ直してください**（microSD カードは挿入したままで構いません）。

### バックアップの取得と照合

```sh
fi2k backup ~/$DEVICE-backup
```

端末への書き込みは行いません。約 7.8 GB の読み出しに 2.5〜3 時間かかるため、PC がスリープしない設定にしてください。読み出し前と照合前の 2 回、KEDL モードへ入って Enter を押すプロンプトが出ます。

- 途中で中断した場合は、KEDL モードに入り直して同じコマンドを再実行すると続きから再開します。
- 読み出し完了後、パーティションごとに端末側チェックサムと照合します。**読み出し完了から照合までの間に Android を起動しないでください**（内容が変化して照合に失敗します）。
- 起動ごとに書き換わる `bootwork` のみ不一致（`verify bootwork   NG`）となっても正常です。
- `The backup is complete and checked` と表示されるまで次へ進まないでください。`fi2k write-boot` は照合済みのバックアップがないと実行できません。

内部では順に `tools/kedl/kedl.py dump --full`（再開時は `kyf31_resume_dump.py`）、`tools/scripts/kyf31_verify_dump.py`、SHA-256 記録と読み取り専用化（`chmod 400`）を実行し、保存した Android の機種名が `--device` と一致することも検証します（USB デバイスへの直接アクセスに `sudo` を使用します）。

すでに garaho2k が導入された端末でもバックアップ自体は取得できますが、純正の `boot` を含まないため `write-boot` や `restore-boot` には使用できません。**必ず純正状態のバックアップを保管してください。**

> **バックアップの取り扱い注意:** 取得したバックアップには写真やメッセージのほか、IMEI や無線の較正値など端末固有の情報が含まれます。別メディアにも複製して保管し、他人へ共有したり他端末へ書き込んだりしないでください。画面に表示されるシリアル番号も公開の場へ貼らないでください。

---

## 3. `boot` パーティションへの lk2nd 書き込み

書き換えるのは `boot` パーティションのみです。書き込み完了後、純正 Android は起動しなくなります（手順 2 のバックアップがあれば復元できます）。

> **警告:** `modemst1/2`、`fsg`、`fsc`、`persist`、`cdt`、`aboot`、`sbl1` には絶対に書き込まないでください。

```sh
fi2k write-boot ~/$DEVICE-backup boot/out/lk2nd-$DEVICE/lk2nd-$DEVICE-signed.img
```

バックアップと lk2nd イメージの機種一致を検証したうえで、次の確認プロンプトで停止します。

```text
This will write to the phone:
  boot: replaced by lk2nd. Android no longer starts (restore-boot puts it back).
Android's data, the modem's areas and all other partitions stay as they are.
Do not unplug USB or the battery until it is done.

Type KYF39 to continue, anything else to stop without changes:
```

機種名を入力し、端末を KEDL モードに入れて Enter を押すと書き込みが始まります。内部では `tools/scripts/kyf31_flash_part.py` を `--expect`（現在の `boot` がバックアップの純正 `boot` と一致することの確認）および `--device-id`（バックアップ元の同一端末であることの確認）付きで実行し、書き込んだイメージのコピーをバックアップ先へ `lk2nd-written.img` として保存します（復元時に使用するため削除しないでください）。

正常に完了すると最後に `VERIFIED` と表示されます。

```text
boot now: sum …
boot after: sum … vs …: VERIFIED
```

- `nothing written` と表示された場合は何も書き込まれていません。[トラブルシューティング](#トラブルシューティング) を確認してください。
- `MISMATCH` または `write failed` が表示された場合は、**電池を外さずに** [トラブルシューティング](#トラブルシューティング) を確認してください。

### 書き込み後の起動確認

完了したら電池を外し、**microSD カードを抜いてから**電源を入れます。`/cache` に起動ファイルがないため、lk2nd が fastboot モードで待機します。

- 【KYF39】USB ケーブルを接続したまま電源を入れると、lk2nd の画面が表示されても `fastboot devices` に認識されない（または約 25 秒で消える）場合があります。画面表示後に USB ケーブルを挿し直してください。

`fastboot devices` に端末が表示されればブートローダーの準備は完了です。[初回インストール手順 3](install.md#3-本体のインストール) へ進んでください。

---

## fastboot 待機状態にする

- `/cache` に起動ファイルがない場合、または `/cache` が正常にアンマウントされていない場合は、電源を入れるだけで fastboot 待機になります。
- 起動ファイルがある場合は、電源を入れて lk2nd の起動中（5 秒間）に電源キーを約 1 秒長押しします。
- garaho2k が起動している場合は、USB 接続した PC から以下を実行して fastboot へ再起動できます（`timed out` と表示されますが正常です）。

  ```sh
  python3 tools/scripts/kyf31_mlsh.py "sync; chroot /data/local/trixie python3 -c 'import ctypes; ctypes.CDLL(None).syscall(88, 0xfee1dead, 672274793, 0xA1B2C3D4, b\"bootloader\")'"
  ```

fastboot 待機中は `lsusb` に `18d1:d00d` が表示されます。

### カーネルクラッシュ時の ramoops 回収

カーネル起動に失敗した場合、電池を外さずに lk2nd（fastboot）へ戻れば直前のカーネルログを取得できます。

```sh
fastboot oem ramoops console
fastboot get_staged ramoops.txt
```

※ `fastboot oem log` は USB 通信が停止するため使用しないでください。

---

## 純正 Android への復元

手順 2 で取得した**その端末のバックアップ**が必要です。

1. （任意）[復元とアンインストール手順](restore.md#garaho2k-の削除) に従い、garaho2k のファイルを削除します（`boot` を戻した後は削除できなくなります）。
2. 端末を [KEDL モード](#kedl-モード書き込みモードに入る) に入れ、`boot` を書き戻します。

   ```sh
   fi2k restore-boot ~/$DEVICE-backup
   ```

   確認プロンプトで機種名を入力し、Enter を押して実行します。内部では現在の `boot` が `lk2nd-written.img` と一致することと同一端末であることを確認したうえで純正 `boot` を書き込みます。`VERIFIED` と表示されれば完了です。

   別の lk2nd に更新した端末や、`fi2k` を使わずに lk2nd を書き込んだ端末では、**現在書き込まれている lk2nd イメージのパス**を引数に追記してください（同じソースから再ビルドしたイメージはバイナリが異なるため代用できません）。

   ```sh
   fi2k restore-boot ~/$DEVICE-backup <現在入っている lk2nd イメージ>
   ```

3. 電池を外し、microSD カードを抜いてから電源を入れます。

### 緊急復旧: eMMC 全体の書き戻し

上記で起動しない場合の最終手段です。**無線較正領域やブート領域を含む eMMC 全体を上書きするため、途中で中断すると KEDL モードにも入れなくなるおそれがあります。** `fi2k` には組み込んでいません。必ずその端末自身のバックアップを使用し、事前にチェックサムを検証してから実行してください。

```sh
(cd ~/$DEVICE-backup && sha256sum -c full_emmc.img.sha256)
sudo python3 tools/kedl/kedl.py flash --full -i ~/$DEVICE-backup/full_emmc.img
```

---

## トラブルシューティング

| 症状 | 対処 |
|---|---|
| `KEDL handshake failed` / `KEDL device not found` | 電池を入れ直して KEDL モードへ入り直し、直ちにコマンドを再実行 |
| KEDL モードに入らない | microSD が FAT32 か、ファイル名が `NOTPUSH`（`.txt` なし）か、中身が `DEVKEYDL` かを確認 |
| バックアップ照合で `bootwork` 以外に不一致が出た | そのバックアップは破棄し、別ディレクトリを指定して手順 2 をやり直す |
| `write failed` / `MISMATCH` | **電池を外さず USB 接続を確認。** KEDL モードは `boot` より前段にあるため再進入可能。途中まで書き込まれた `boot` は `--expect` に一致しなくなるため、下のコマンドで純正 `boot` を書き戻す |
| `boot` の内容不一致で拒否された | 現在端末に入っている lk2nd を指定しているか確認。不明な場合は下のコマンドで `--expect` なしに純正 `boot` を書き戻す |
| lk2nd 起動時に画面停止／USB 無反応 | [純正 Android への復元](#純正-android-への復元) の手順 2 で `boot` を復元 |
| ロゴ表示後に再起動を繰り返す | `boot` イメージが破損または不適合。KEDL モードから `boot` を書き直す |

現在書き込まれている `boot` の照合（`--expect`）を省略して純正 `boot` を書き戻すコマンド（端末 ID の照合は維持されます）:

```sh
sudo python3 tools/scripts/kyf31_flash_part.py boot \
    ~/$DEVICE-backup/parts/boot.img --device-id ~/$DEVICE-backup/parts/device-id --write
```
