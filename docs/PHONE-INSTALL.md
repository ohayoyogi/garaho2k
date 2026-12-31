# 携帯に初めて入れる手順

未改造の KYF39 か KYF31 に garaho2k を入れる手順です。**上から順に進めてください。** 2 だけは、機種ごとの文書に移って、終わったらここに戻ります（使うブートローダーが機種で違うためです）。戻すときは [PHONE-RESTORE.md](PHONE-RESTORE.md)、入れた後の更新は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の「通常の更新」を見てください。

> **未改造の携帯から最初から最後まで通したことは、まだありません。** KYF39 で、前に入れた garaho2k を消してから 3 と 4 を通しました（2026-12-31）。どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。文鎮化やデータの消失が起きても困らない携帯で試してください。

> **緊急通報（110、118、119）につながるかは確かめていません。** 入れた携帯を、ただ 1 台の電話として使わないでください。

- 印の無いところは**両機種で共通**です。片方だけのところには【KYF39】【KYF31】、分からないところには【KYF39 では未確認】と書きます。
- PC のコマンドは、リポジトリの一番上で実行します。コマンドの 1 行目の `# PC` と `# 携帯` は、打つ場所です。最初に、PC の端末で機種を決めてください。新しい端末を開いたら、もう一度実行します。

  ```sh
  # PC
  export DEVICE=kyf39        # KYF31 なら kyf31
  alias fi2k="scripts/first-install.py --device $DEVICE"
  ```

### 手で行う方法と、道具を使う方法

**どの段も、ここに書いたコマンドだけで終わらせられます。** 同じことをまとめて行う道具 [`scripts/first-install.py`](../scripts/first-install.py)（上の `fi2k`）もあります。やり方は段ごとに選べます。

- 道具は、実行するコマンドを先に表示します。`[PC]` は PC で、`[phone]` は携帯の中で動くものです。携帯の中で動くのは [`boot/first-install/phone.sh`](../boot/first-install/phone.sh) で、携帯の RAM（`/run`）に送って使い、終わったら消します。
- `--dry-run` を付けると、表示だけで終わります。携帯は要りません。何が起きるかを先に読みたいときに使ってください。

  ```sh
  # PC
  fi2k --dry-run install
  ```
- 道具の表示は英語です。
- 道具が手作業に足しているのは確認です。機種と空き容量、ファイルが壊れていないこと、鍵や個人の設定が混ざっていないこと、すでに入っていないことを調べ、違えば書かずに止まります。手で行うときは、各段の「確かめること」を自分で見てください。

> **USB の注意: garaho2k の入った携帯は、USB で PC につなぐだけで、パスワード無しで全部を操作できます。** 写真、連絡先、SMS を読むことも、消すこともできます。画面のロックなどでは防げません。携帯を拾った人にも同じことができます。大事な情報を入れたまま手放したり、信用できない PC につないだりしないでください。この版には、切る設定がありません。

## 全体の流れ

| 段 | すること | 携帯への書き込み |
|---|---|---|
| 1 | PC で一式を作る | なし |
| 2 | ブートローダーの準備（中身の保存を含む）。**機種の文書で行う** | 機種による（KYF31 と KYF39 は `boot`） |
| 3 | 本体と起動ファイルを入れる（道具では `install`） | **`userdata` と `cache` に追加** |
| 4 | 起動して、SSH の鍵を登録する（道具では `setup-ssh`） | なし |

道具を使うと、書き込む段は、何が変わるかを表示して止まります。機種名（`KYF39` か `KYF31`）を手で入力したときだけ進み、確認を省くオプションはありません。
Android のデータを消したり、初期化したりする処理は入っていません。

入れた後は、機種で次のところが違います。

| | KYF39 | KYF31 |
|---|---|---|
| 電話とモバイル通信 | **使わない設定**（`kyf31.nocell`）。Wi-Fi と音は使える | 使う設定。この版で確かめたことは [CHANGELOG](../CHANGELOG.md) にある |
| 起動オプション | `clk_ignore_unused` が要る（`make` が付けます） | 要らない |

## 用意するもの

- 電池を十分に充電した携帯と、データ通信のできる USB ケーブル
- Linux の PC。空き容量は、ビルドに約 15 GB
- ビルドの環境は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の 1 のとおり、`build-all.sh` が作ります
- PC のコマンド: `python3`（3.9 以降）、`fastboot`、`telnet`、`nc`、`ssh-keygen`、`ssh-keyscan`（Ubuntu では `fastboot`、`telnet`、`netcat-openbsd`、`openssh-client`）。`telnet` と `nc` は、手で行うときだけ使います
- ブートローダーの準備で使うもの。機種の文書にあります（KYF31 と KYF39 は [LK2ND.md](../devices/msm8909/LK2ND.md#用意するもの)。microSD カードと、約 17 GB の空きなど）
- SSH の鍵 `~/.ssh/id_ed25519`（無ければ `ssh-keygen -t ed25519`）。更新用の `install-cache.sh` がこの名前の鍵を使います

## 1. PC で一式を作る

```sh
scripts/build-all.sh              # DEVICE の機種の一式（KYF39 で 3 時間半から 5 時間半）
make install-image DEVICE=$DEVICE # インストール用の起動イメージ
```

rootfs は機種ごとに設定が違います。**1 つの作業ディレクトリでは 1 つの機種だけを作ってください**（分け方は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の「一括ビルドと実機との比較」）。

この手順で使うものは、次のとおりです。

| ファイル | 使う段 |
|---|---|
| `boot/out/boot-install.img`（KYF39 は `boot-install-kyf39.img`） | 3 |
| `out/phone-rootfs-<機種>.tar` と `.sha256` | 3 |
| `out/kyf31-subdisplay`、`boot/out/extlinux-<機種>.tar.gz` | 3 |

ブートローダーのイメージもここで作られます。使い方は 2 の文書にあります。

## 2. ブートローダーを準備する

機種の文書に移って、元の中身の保存と、ブートローダーの書き込みを済ませてください。

| 機種 | 文書 |
|---|---|
| KYF31、KYF39 | [`devices/msm8909/LK2ND.md`](../devices/msm8909/LK2ND.md) の 1 から 3 |

**終わりの目印は、`fastboot devices` に携帯が出ることです。** 出たら、ここに戻って 3 に進みます。

ブートローダーの準備が済んだ携帯（一度 garaho2k を入れて消した携帯など）なら、2 は要りません。fastboot で待たせてから 3 に進みます。

## 3. 本体を入れる

携帯が fastboot で待っている状態で始めます。ここから先は、ブートローダーには触りません。

書き込む先は、2 つのパーティションです。どちらも Android が使っている ext4 のまま使い、初期化しません。

| パーティション | 位置 | 足すもの |
|---|---|---|
| `userdata` | `/dev/mmcblk0p18` | `/data/local/trixie`（本体。約 1.7 GB）、`/data/local/kyf31` |
| `cache` | `/dev/mmcblk0p17` | `/cache/extlinux`（カーネルなど。約 10 MB） |

**`/cache/extlinux/extlinux.conf` を置くまで、携帯の起動のしかたは変わりません。** それまでに失敗しても、電源を入れ直せばブートローダーが fastboot で待つので、3.1 からやり直せます。

### 3.1 インストール用のイメージを起動する

```sh
# PC
fastboot boot boot/out/boot-install-kyf39.img      # KYF31: boot-install.img
```

カーネルと最小限のコマンドだけのイメージを、携帯の RAM に送って起動します。携帯の eMMC には何も書かず、パーティションも開きません。

```text
Sending 'boot.img' (… KB)                          OKAY [ … ]
Booting                                            OKAY [ … ]
```

少し待つと、PC から見て携帯が USB のネットワークになります。

```sh
# PC
ip -4 addr | grep 172.16.42        # 172.16.42.2 が出ること（PC の側のアドレス）
```

ここまで来たら、**道具を使う人は [3.7](#37-道具で行う) へ**進みます。3.2 から 3.6 を代わりに行います。

手で行う人は、端末をもう 1 つ開いて携帯に入ります。パスワードはありません。`# 携帯` のコマンドは、この中で打ちます。

```sh
# PC（2 つ目の端末）
telnet 172.16.42.1
```

### 3.2 携帯を調べる（読むだけ）

```sh
# 携帯
tr '\000' '\n' < /proc/device-tree/compatible
grep -E '^PARTNAME=(cache|userdata)$' /sys/class/block/*/uevent
mkdir -p /run/data /run/cache
mount -t ext4 -o ro,noload /dev/mmcblk0p18 /run/data
mount -t ext4 -o ro,noload /dev/mmcblk0p17 /run/cache
df -k /run/data /run/cache
ls /run/data/local /run/cache
umount /run/data
umount /run/cache
```

`ro,noload` は、読み取り専用で、ジャーナルにも触らずに開く指定です。

**確かめること。** 1 つでも違えば、ここでやめてください。まだ何も書いていません。

| 出力 | こうなっていること |
|---|---|
| 1 行目から | `kyocera,kyf39`（KYF31 なら `kyocera,kyf31`）の行がある |
| `PARTNAME=` の行 | `mmcblk0p17` が `cache`、`mmcblk0p18` が `userdata` |
| `mount` | エラーが出ない。出るなら、`userdata` が暗号化されているか、ext4 ではない |
| `df` の `Available` | `/run/data` が 2100000 以上、`/run/cache` が 11000 以上 |
| `ls` | `trixie` と `extlinux` が**無い**。あれば、もう入っている（更新は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md)、入れ直しは [PHONE-RESTORE.md](PHONE-RESTORE.md#garaho2k-を携帯から消す)） |

`trixie.installing` があれば、前に途中で止まった残りです。3.3 で消します。

### 3.3 rootfs を入れる

**ここから携帯に書きます。終わるまで、USB と電池を外さないでください。**

携帯の側で受け取る準備をします。最後のコマンドは、PC から届くまで待ったままになります。

```sh
# 携帯
mount -t ext4 -o noatime /dev/mmcblk0p18 /run/data
mkdir -p /run/data/local
rm -rf /run/data/local/trixie.installing
mkdir /run/data/local/trixie.installing
mkfifo /run/pipe
sha256sum < /run/pipe > /run/sum &
nc -l -p 9100 < /dev/null | tee /run/pipe | { tar -xpf - -C /run/data/local/trixie.installing; echo "tar: $?"; cat > /dev/null; }
```

- `rw` で開くと、Android が残したジャーナルが反映されます。Android を普通に起動したときと同じです。
- `nc` が受け取ったものを、`tar` が展開し、同時に `sha256sum` がチェックサムを計算します。`tar` の `-p` は、持ち主の権限や setuid をそのまま残す指定です。
- 終わるまで `trixie.installing` という名前にしておきます。途中で止まったものを、本物と間違えないためです。

PC の側から送ります。

```sh
# PC
nc -N 172.16.42.1 9100 < out/phone-rootfs-$DEVICE.tar
cat out/phone-rootfs-$DEVICE.tar.sha256
```

KYF39 で 2 分から 3 分ほどかかります。終わると、両方のコマンドが戻ります。

```sh
# 携帯
wait
cat /run/sum
```

**確かめること。** `tar: 0` と出ていて、`/run/sum` の値が PC の `.sha256` の値と同じであること。違うときは、携帯で `rm /run/pipe` をしてから、`rm -rf` の行からやり直します。

### 3.4 鍵と小さなファイルを置く

PC から、携帯の RAM に 3 つ送ります。`kyf31_mlsh.py --push` は、telnet で携帯の `nc -l` を動かして送るだけのものです。

```sh
# PC
python3 tools/scripts/kyf31_mlsh.py --push ~/.ssh/id_ed25519.pub /run/authorized_keys
python3 tools/scripts/kyf31_mlsh.py --push out/kyf31-subdisplay /run/kyf31-subdisplay
python3 tools/scripts/kyf31_mlsh.py --push boot/out/extlinux-$DEVICE.tar.gz /run/extlinux.tar.gz
sha256sum ~/.ssh/id_ed25519.pub out/kyf31-subdisplay boot/out/extlinux-$DEVICE.tar.gz
```

```sh
# 携帯
sha256sum /run/authorized_keys /run/kyf31-subdisplay /run/extlinux.tar.gz
```

**確かめること。** 3 つの値が、PC の値と同じであること。違うものは送り直します。同じなら、置いて名前を変えます。

```sh
# 携帯
cd /run/data/local/trixie.installing
mkdir -p -m 700 root/.ssh
cp /run/authorized_keys root/.ssh/authorized_keys
chmod 600 root/.ssh/authorized_keys
chown -R 0:0 root/.ssh
tr -d - < /proc/sys/kernel/random/uuid > etc/machine-id
chmod 444 etc/machine-id
mkdir -p /run/data/local/kyf31
cp /run/kyf31-subdisplay /run/data/local/kyf31/kyf31-subdisplay
chmod 755 /run/data/local/kyf31/kyf31-subdisplay
cd /
sync
mv /run/data/local/trixie.installing /run/data/local/trixie
umount /run/data
```

| 置くもの | 使いみち |
|---|---|
| `root/.ssh/authorized_keys` | PC から SSH で入るための公開鍵 |
| `etc/machine-id` | この携帯だけの番号。rootfs では空にしてある |
| `/data/local/kyf31/kyf31-subdisplay` | 背面の画面のプログラム |

`umount` がエラーになったら、`cd /` を忘れていないか見ます。

### 3.5 起動ファイルを置く

**ここを終えると、次に電源を入れたとき garaho2k が起動します。** 設定ファイル `extlinux.conf` は、ほかがそろってから最後に置きます。

```sh
# 携帯
mkdir /run/x
tar -xzf /run/extlinux.tar.gz -C /run/x
mount -t ext4 /dev/mmcblk0p17 /run/cache
mkdir -p /run/cache/extlinux
cd /run/x/extlinux
cp zImage-dtb initramfs.cpio.gz *.dtb /run/cache/extlinux/
sync
cp extlinux.conf /run/cache/extlinux/
sync
cd /run/cache
sha256sum -c /run/x/SHA256SUMS
cd /
umount /run/cache
```

| ファイル | 中身 |
|---|---|
| `zImage-dtb` | カーネル |
| `initramfs.cpio.gz` | 最初に動くプログラム。`/data/local/trixie` を開いて画面を起動する |
| `kyf39.dtb`（`kyf31.dtb`） | 機種の部品の表 |
| `extlinux.conf` | ブートローダーが読む設定。上のファイル名と起動オプション |

**確かめること。** `sha256sum -c` が 4 つとも `OK` で、`umount` がエラーにならないこと。`OK` でないものがあれば、`cp` からやり直します。

### 3.6 `/cache` が正しく外れたか確かめる

ブートローダーは、正しく外していない ext4 を読めません。

```sh
# 携帯
grep mmcblk0 /proc/mounts
echo $(( $(dd if=/dev/mmcblk0p17 bs=1 skip=1120 count=1 2>/dev/null | hexdump -v -e '1/1 "%d"') & 4 ))
```

**確かめること。** `grep` が何も出さず、2 行目が `0` であること。`0` は、ext4 に「回復が要る」の印が付いていないという意味です。

**どちらかが違うときは、電源を切らないでください。** 残っているものを `sync; umount /run/cache; umount /run/data` で外して、もう一度確かめます。`grep` が空なのに `4` と出るなら、`mount -t ext4 /dev/mmcblk0p17 /run/cache && umount /run/cache` をしてから確かめます。

終わったら `exit` で telnet を抜け、[4](#4-起動して更新できるようにする) へ進みます。

### 3.7 道具で行う

3.2 から 3.6 を、確認を付けて一度に行います。3.1 の後で実行します。

```sh
# PC
fi2k install
```

次の順に進みます。

1. PC のファイルを調べます。壊れている、足りない、鍵や個人の設定が混ざっている、のどれかなら、携帯につなぐ前に止まります。
2. 携帯を読み取り専用で調べます（3.2）。だめなら、何も書かずに理由を出して終わります。
3. これから携帯で動くコマンドを全部表示し、**ここで一度止まります。**

   ```text
   This will write to the phone:
     userdata (mmcblk0p18): add /data/local/trixie (1678 MiB) and /data/local/kyf31
     cache    (mmcblk0p17): add /cache/extlinux; the next start boots garaho2k
   Nothing is formatted. Android's apps and data stay.
   Do not unplug USB or the battery until it is done.

   Type KYF39 to continue, anything else to stop without changes:
   ```

   機種名を入力すると進みます。ほかの入力なら、何も変えずに終わります。
4. rootfs を送り（3.3）、鍵などを置き（3.4）、起動ファイルを置いて（3.5）、正しく外れたか確かめます（3.6）。最後に `Installed.` と出れば終わりです。

- KYF39 では、確認の入力も含めて 3 分ほどで終わりました（今の英語の版より前のもので）。
- 途中で失敗したら、もう一度 `fi2k install` を実行します。途中のものを消してやり直します。
- **`DO NOT REBOOT` と出たら、電源を切らないでください。** `/cache` を正しく外せていません（3.6 と「[うまくいかないとき](#うまくいかないとき)」）。

### 空き容量が足りないとき

Android のデータが多く残っています。元の Android に戻し（[PHONE-RESTORE.md](PHONE-RESTORE.md#元の-android-に戻す)）、必要なものを写してから、Android の設定で自分で減らすか初期化してください。道具が代わりに消すことはありません。そのあとは、保存を新しい場所に取り直すところ（2）からやり直します。

## 4. 起動して、更新できるようにする

電池を入れ直して電源を入れます。garaho2k が起動して 1 分ほどたったら、USB でつないだまま、携帯の SSH の鍵と USB のアドレスを PC に登録します。

```sh
# PC
ssh-keyscan -T 10 172.16.42.1 > boot/standalone/out/known_hosts
echo 172.16.42.1 > boot/standalone/out/phone-addr
```

道具では `fi2k setup-ssh` です。前の登録があれば `.old` を付けて残します。

**確かめること。** 次のコマンドで、パスワードも鍵の質問も無しに携帯の時刻が出ること。

```sh
# PC
ssh -o UserKnownHostsFile=boot/standalone/out/known_hosts root@172.16.42.1 date
```

`install-cache.sh` はこの 2 つのファイルを読みます。これで以降の更新は `boot/standalone/out/install-cache.sh` で行えます。`known_hosts` が空なら、まだ起動の途中です。少し待ってやり直します。

- 最初は時計が 1970 年になっています。設定から Wi-Fi につなぐと合い、その後は再起動しても合ったままです。
- 画面、キー、開け閉め、音、Wi-Fi を自分の目で確かめてください。メイン画面が真っ黒なら、もう一度起動します（KYF31 でまれに起きます）。
- 【KYF39】`kyf31.nocell` を付けて起動するので、電話、SMS、モバイル通信は使えません。
- 新しく入れた携帯は、カーネルのログを残しません。不具合を調べるときは [`kyf31-logs on`](BUILD-AND-DEPLOY.md#動作の記録ログを残す) を実行します。残している間は、起動後 1 分ほど電池を外さないでください（`/cache` に書いている途中で切れると、起動できなくなることがあります）。

## うまくいかないとき

| 症状 | すること |
|---|---|
| 保存や `boot` の書き込みで止まった、書き込みモードに入れない | 機種の文書を見ます（KYF31 と KYF39 は [LK2ND.md](../devices/msm8909/LK2ND.md#うまくいかないとき)） |
| `cannot reach 172.16.42.1`、`telnet` がつながらない | PC の USB ネットワークに 172.16.42.2 が付いているか（`ip addr`）を見ます |
| `DO NOT REBOOT` | `python3 tools/scripts/kyf31_mlsh.py 'cat /proc/mounts'` を見ます。`/run/fi-cache` や `/run/fi-data` が残っていれば `python3 tools/scripts/kyf31_mlsh.py 'sync; umount /run/fi-cache; umount /run/fi-data'` を実行し、消えたことを確かめます |
| `not enough space` | 「[空き容量が足りないとき](#空き容量が足りないとき)」を見ます |
| `arrived damaged` | 送っている途中で化けたか切れました。ケーブルを確かめて、もう一度行います |
| 起動ファイルを入れたのに、ブートローダーが fastboot で待つ | `/cache` が正しく外れていません。3 の `fastboot boot` をして `python3 tools/scripts/kyf31_mlsh.py 'mkdir -p /run/c; mount -t ext4 /dev/mmcblk0p17 /run/c && umount /run/c'` を実行すると直ります |

## 確認の状況

2026-12-31 の時点です。ブートローダーの準備の状況は、機種の文書にあります（[LK2ND.md](../devices/msm8909/LK2ND.md#確認の状況)）。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| `make install-image` のイメージでの起動 | 確認済み | **未確認**（似たオプションの RAM 起動は確認済み） |
| 未改造の携帯の `userdata` と `cache` を開くこと | **未確認**（保存した中身は ext4 で、空きは足りる） | **未確認** |
| `install` の中身（書き込みの順番とコマンド） | 確認済み（前の garaho2k を `remove` で消した携帯で） | **未確認**（PC のリハーサルだけ） |
| 英語の表示と `--dry-run` を付けた今の `first-install.py` と `phone.sh` | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| 3.2 から 3.6 を手で行う | **未確認**（この文書のコマンドを、PC のリハーサルで実行しただけ） | **未確認**（同じ） |
| 新しく作った rootfs での初回の起動、`setup-ssh`、Wi-Fi、メニューからの再起動 | 確認済み | **未確認** |

戻す手順の状況は [PHONE-RESTORE.md](PHONE-RESTORE.md#確認の状況) にあります。

PC でのリハーサル（携帯の代わりに、initramfs と同じ busybox と偽の KEDL 装置を使います。ブートローダーの準備の段も試します。root は要りません）:

```sh
python3 boot/tests/test-first-install.py
boot/tests/rehearse-first-install.sh boot/rootfs-init/bin/busybox $DEVICE     # qemu-user-static、uidmap が必要
```

リハーサルでは、パーティションの代わりにディレクトリを使います。ext4 を開くところと、実際の USB の速さや切断は試していません。
