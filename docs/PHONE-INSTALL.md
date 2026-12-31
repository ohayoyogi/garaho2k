# 携帯に初めて入れる手順

未改造の KYF39 か KYF31 の中身を PC に保存して、garaho2k を入れる手順です。戻すときは [PHONE-RESTORE.md](PHONE-RESTORE.md)、入れた後の更新は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の「通常の更新」を見てください。

> **この手順は、まだ実機で最初から最後まで通していません。** どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。文鎮化やデータの消失が起きても困らない携帯で試してください。

> **緊急通報（110、118、119）につながるかは確かめていません。** 入れた携帯を、ただ 1 台の電話として使わないでください。

- 印の無いところは**両機種で共通**です。片方だけのところには【KYF39】【KYF31】、分からないところには【KYF39 では未確認】と書きます。
- コマンドはリポジトリの一番上で、最初に機種を決めてから実行します。

  ```sh
  export DEVICE=kyf39        # KYF31 なら kyf31
  alias fi2k="scripts/first-install.py --device $DEVICE"
  ```

> **USB の注意: garaho2k の入った携帯は、USB で PC につなぐだけで、パスワード無しで全部を操作できます。** 写真、連絡先、SMS を読むことも、消すこともできます。画面のロックなどでは防げません。携帯を拾った人にも同じことができます。大事な情報を入れたまま手放したり、信用できない PC につないだりしないでください。この版には、切る設定がありません。

### 機種で違うところ

| | KYF39 | KYF31 |
|---|---|---|
| USB の端子 | Type-C | microUSB |
| lk2nd の画面で PC に出ないとき | ケーブルを挿し直すと出る（下の 3） | 記録なし |
| 書き込みモードのランプ | 記録なし | 緑 |
| 電話とモバイル通信 | **使わない設定**（`kyf31.nocell`）。Wi-Fi と音は使える | 使う設定。この版で確かめたことは [CHANGELOG](../CHANGELOG.md) にある |
| 起動オプション | `clk_ignore_unused` が要る（`make` が付けます） | 要らない |
| パーティション | 42 個（末尾だけ違う） | 41 個 |
| 使う `boot`、`cache`、`userdata` の位置 | 同じ | 同じ |

## 全体の流れ

| 段 | すること | 携帯への書き込み |
|---|---|---|
| 1 | PC で一式を作る | なし |
| 2 | `backup`: eMMC 全体を保存して照合 | なし |
| 3 | `write-boot`: 起動部分（`boot`）を lk2nd に置き換え | **`boot` だけ** |
| 4 | `install`: 本体と起動ファイルを入れる | **`userdata` と `cache` に追加** |
| 5 | 起動して `setup-ssh` | なし |

書き込む段は、何が変わるかを表示して止まります。機種名（`KYF39` か `KYF31`）を手で入力したときだけ進み、確認を省くオプションはありません。
`backup` を終えるまで、携帯には何も書き込まないでください。元に戻すときに必要です。
Android のデータを消したり、初期化したりする処理は入っていません。

## 用意するもの

- 電池を十分に充電した携帯と、データ通信のできる USB ケーブル
- FAT32 の microSD カード（中身を消してよいもの）
- Linux の PC。空き容量は、保存に約 17 GB、ビルドに約 15 GB
- ビルドの環境は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の 1 のとおり、`build-all.sh` が作ります
- PC のコマンド: `python3`（3.9 以降）と pyusb、libusb、`fastboot`、`ssh-keygen`、`ssh-keyscan`、`sudo`（Ubuntu では `python3-usb`、`libusb-1.0-0`、`fastboot`、`openssh-client`）
- SSH の鍵 `~/.ssh/id_ed25519`（無ければ `ssh-keygen -t ed25519`）。更新用の `install-cache.sh` がこの名前の鍵を使います

## 1. PC で一式を作る

```sh
scripts/build-all.sh              # DEVICE の機種の一式（KYF39 で 3 時間半から 5 時間半）
make install-image DEVICE=$DEVICE # インストール用の起動イメージ
make kedl                         # 書き込みモードで携帯と話すツール（tools/kedl）
```

rootfs は機種ごとに設定が違います。**1 つの作業ディレクトリでは 1 つの機種だけを作ってください**（分け方は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の「一括ビルドと実機との比較」）。

この手順で使うものは、次のとおりです。

| ファイル | 使う段 |
|---|---|
| `boot/out/lk2nd-<機種>/lk2nd-<機種>-signed.img` | 3 |
| `boot/out/boot-install.img`（KYF39 は `boot-install-kyf39.img`） | 4 |
| `out/phone-rootfs-<機種>.tar` と `.sha256` | 4 |
| `out/kyf31-subdisplay`、`boot/out/extlinux-<機種>.tar.gz` | 4 |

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

```sh
fi2k backup ~/$DEVICE-backup
```

- 読み出しは約 7.8 GB で、2 時間半から 3 時間かかります。PC がスリープしないようにしてください。
- 途中で止まったら、入り直して同じコマンドを実行すると、続きから読みます。
- 読み終わると、もう一度入り直すように言われます。携帯の側で計算した値と、パーティションごとに照合します。**この間に Android を起動しないでください。** 中身が変わり、照合に失敗します。
- 起動のたびに変わる `bootwork` だけは、違っていても正常です。
- 「保存と照合が終わりました」と出るまで、次へ進まないでください。`write-boot` は、照合の済んだ保存が無いと動きません。
- すでに garaho2k が入っている携帯も保存できますが、元の `boot` が入っていないので、`write-boot` と `restore-boot` には使えません（スクリプトが断ります）。**未改造のうちに取った保存を、必ず残してください。**

**保存したものは、別のディスクにも写しを取ってください。人には渡さないでください。** 写真やメッセージのほか、IMEI や無線の調整値など、その携帯だけの情報が入っています。ほかの携帯に書くこともできません。画面に出るシリアル番号も、公開の場に貼らないでください。

## 3. `boot` を lk2nd に置き換える

```sh
fi2k write-boot ~/$DEVICE-backup boot/out/lk2nd-$DEVICE/lk2nd-$DEVICE-signed.img
```

次のすべてを確かめてから書き、書いたあとに照合します。

- lk2nd と保存が、どちらも指定した機種のものである
- つないだ携帯が、保存を取った携帯である
- `boot` の今の中身が、保存したものと同じである

書き込んだ lk2nd の写しを、保存先に `lk2nd-written.img` として残します。元に戻すときに使うので、消さないでください。

終わったら電池を外し、**カードを抜いて**電源を入れます。`/cache` に起動ファイルが無いので、lk2nd は fastboot で待ちます（`fastboot devices` に出ます）。ここから先、元の Android は電源を入れても起動しません。

【KYF39】ケーブルを挿したまま電源を入れると、lk2nd の画面が出ても `fastboot devices` に何も出ない（または 25 秒ほどで消える）ことがあります。画面が出てからケーブルを挿し直すと出ます。原因は分かっていません。

## 4. 本体を入れる

```sh
fastboot boot boot/out/boot-install-kyf39.img      # KYF31: boot-install.img
fi2k install
```

- 初めに PC で rootfs を調べます。鍵や個人の設定が混ざっていたり、足りないものがあったりすれば、携帯につなぐ前に止まります。
- 起動するのは RAM の上だけです。携帯の中身には触れず、USB から操作できる状態で待ちます。PC に USB のネットワークができ、アドレス 172.16.42.2 が割り当てられるまで少し待ってください。
- 次に携帯の中を読み取り専用で、機種、空き容量、ファイルシステム、すでに入っていないかを調べます。だめなら何も書かずに理由を出して終わります。
- **ここで一度止まります。** 機種名を入力すると、次の順に書きます。
  1. rootfs を `/data/local/trixie.installing` に送り、チェックサムを確かめる
  2. SSH の公開鍵、`machine-id`、背面の画面のプログラムを置き、`/data/local/trixie` に名前を変える
  3. `/cache/extlinux` に起動ファイルを置く（設定ファイルは最後）
- 途中で失敗しても、3 が終わるまで lk2nd は fastboot で待ちます。4 の初めからやり直せます。
- **「再起動しないでください」と出たら、電源を切らないでください。** `/cache` を正しく外せていません（「[うまくいかないとき](#うまくいかないとき)」へ）。

空き容量が足りないと言われたら、Android のデータが多く残っています。`restore-boot` で Android に戻し（[PHONE-RESTORE.md](PHONE-RESTORE.md)）、必要なものを写してから、Android の設定で自分で減らすか初期化してください。スクリプトが代わりに消すことはありません。そのあとは `backup` を新しい場所に取り直し、3 からやり直します。

## 5. 起動して、更新できるようにする

電池を入れ直して電源を入れます。garaho2k が起動したら、USB でつないだまま実行します。

```sh
fi2k setup-ssh
ssh -o UserKnownHostsFile=boot/standalone/out/known_hosts root@172.16.42.1
```

`setup-ssh` は携帯の SSH の鍵と USB のアドレスを `install-cache.sh` に登録します。これで以降の更新は `boot/standalone/out/install-cache.sh` で行えます。

- 画面、キー、開け閉め、音、Wi-Fi を自分の目で確かめてください。メイン画面が真っ黒なら、もう一度起動します（KYF31 でまれに起きます）。
- 【KYF39】`kyf31.nocell` を付けて起動するので、電話、SMS、モバイル通信は使えません。
- 新しく入れた携帯は、カーネルのログを残しません。不具合を調べるときは [`kyf31-logs on`](BUILD-AND-DEPLOY.md#動作の記録ログを残す) を実行します。残している間は、起動後 1 分ほど電池を外さないでください（`/cache` に書いている途中で切れると、起動できなくなることがあります）。

## うまくいかないとき

| 症状 | すること |
|---|---|
| `KEDL handshake failed`、`KEDL device not found` | 電池を外して書き込みモードに入り直し、すぐに実行します |
| 書き込みモードに入らない | カードが FAT32 か、ファイル名に `.txt` が付いていないか、中身が `DEVKEYDL` かを見ます |
| 照合で違いが出た | その保存は使わず、別の場所に `backup` をやり直します |
| `write failed`、`MISMATCH` | **電池を外さず、まず USB を確かめます。** 書き込みモードは `boot` より前の部分にあるので、入り直せます。`boot` が途中まで書かれていると、`--expect` の確認に合わず `write-boot` も `restore-boot` も断ります。下のコマンドで元の `boot` を書きます |
| lk2nd にしたら画面が止まる、USB に何も出ない | `restore-boot` で戻します（[PHONE-RESTORE.md](PHONE-RESTORE.md)） |
| `172.16.42.1 につながりません` | PC の USB ネットワークに 172.16.42.2 が付いているか（`ip addr`）を見ます |
| 「再起動しないでください」 | `python3 tools/scripts/kyf31_mlsh.py 'cat /proc/mounts'` を見ます。`/run/fi-cache` や `/run/fi-data` が残っていれば `python3 tools/scripts/kyf31_mlsh.py 'sync; umount /run/fi-cache; umount /run/fi-data'` を実行し、消えたことを確かめます |
| 起動ファイルを入れたのに lk2nd が fastboot で待つ | `/cache` が正しく外れていません。4 の `fastboot boot` をして `python3 tools/scripts/kyf31_mlsh.py 'mkdir -p /run/c; mount -t ext4 /dev/mmcblk0p17 /run/c && umount /run/c'` を実行すると直ります |

`boot` が途中まで書かれたときに、元の `boot` を書くコマンド（今の中身は確かめませんが、保存を取った携帯かどうかは確かめます）:

```sh
sudo env KEDL_DIR=$PWD/tools/kedl python3 tools/scripts/kyf31_flash_part.py boot \
    ~/$DEVICE-backup/parts/boot.img --device-id ~/$DEVICE-backup/parts/device-id --write
```

## 確認の状況

2026-12-31 の時点です。「道具だけ」は、同じ仕事をする中のスクリプトを単独で使った、という意味です。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| 書き込みモードに入る | 確認済み | 確認済み |
| `backup`: eMMC 全体の読み出しと照合 | 道具だけ確認済み | 道具だけ確認済み |
| `write-boot`: `boot` への lk2nd の書き込みと照合 | 道具だけ確認済み | 道具だけ確認済み |
| 同じ携帯かどうかの確認（`--device-id`） | **未確認**（偽の装置だけ） | **未確認**（同じ） |
| `make install-image` のイメージでの起動 | **未確認**（似たオプションの RAM 起動は確認済み） | **未確認**（同じ） |
| 未改造の携帯の `userdata` と `cache` を開くこと | **未確認**（保存した中身は ext4 で、空きは足りる） | **未確認** |
| `install` | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| 新しく作った rootfs での初回の起動、`setup-ssh` | **未確認** | **未確認** |

戻す手順の状況は [PHONE-RESTORE.md](PHONE-RESTORE.md#確認の状況) にあります。

PC でのリハーサル（携帯の代わりに、initramfs と同じ busybox と偽の KEDL 装置を使います。root は要りません）:

```sh
python3 boot/tests/test-first-install.py
boot/tests/rehearse-first-install.sh boot/rootfs-init/bin/busybox $DEVICE     # qemu-user-static、uidmap が必要
```

リハーサルでは、パーティションの代わりにディレクトリを使います。ext4 を開くところと、実際の USB の速さや切断は試していません。
