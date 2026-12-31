# 携帯に初めて入れる手順

未改造の KYF39 か KYF31 に garaho2k を入れる手順です。**上から順に進めてください。** 2 だけは、機種ごとの文書に移って、終わったらここに戻ります（使うブートローダーが機種で違うためです）。戻すときは [PHONE-RESTORE.md](PHONE-RESTORE.md)、入れた後の更新は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の「通常の更新」を見てください。

> **未改造の携帯で、最初から最後まで通したことは、まだありません。** KYF39 で、前に入れた garaho2k を消した状態からの 3 と 4 は通しで確認済みです（2026-12-31）。どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。文鎮化やデータの消失が起きても困らない携帯で試してください。

> **緊急通報（110、118、119）につながるかは確かめていません。** 入れた携帯を、これ 1 台だけの電話として使わないでください。

- 印の無いところは**両機種で共通**です。片方だけのところには【KYF39】【KYF31】、分からないところには【KYF39 では未確認】と書きます。
- コマンドは、PC の端末で、リポジトリの一番上で実行します。最初に機種を決めて、下の 2 行を実行してください。新しい端末を開いたら、もう一度実行します。

  ```sh
  export DEVICE=kyf39        # KYF31 なら kyf31
  alias fi2k="scripts/first-install.py --device $DEVICE"
  ```

## 道具がすること

書き込みは、道具 [`scripts/first-install.py`](../scripts/first-install.py)（上の `fi2k`）を**段ごとに 1 つずつ**実行して進めます。空き容量、機種、ファイルが壊れていないかの確認と、途中で切れたときの後始末が要るので、中のコマンドを手で打つことは勧めません。

代わりに、何をしているかは全部見えるようにしています。

- **実行するコマンドを、実行する前に表示します。** `[PC]` は PC で、`[phone]` は携帯の中で動くものです。
- **携帯に書き込む段は、携帯で動くコマンドと書き込む場所を先に全部見せて、止まります。** 機種名（`KYF39` か `KYF31`）を手で入力したときだけ進みます。確認を省くオプションはありません。
- **`--dry-run` を付けると、表示だけで終わります。** 携帯は要らず、何も変わりません。実行する前に読んでおきたいときに使ってください。

  ```sh
  fi2k --dry-run install
  ```
- 携帯の中で動くのは [`boot/first-install/phone.sh`](../boot/first-install/phone.sh) です。携帯の RAM（`/run`）に送って使い、終わったら消します。
- 表示は英語です。

この文書の「中で動くコマンド」は、その中身の説明です。打つためのものではありません。

> **USB の注意: garaho2k の入った携帯は、USB で PC につなぐだけで、パスワード無しで全部を操作できます。** 写真、連絡先、SMS を読むことも、消すこともできます。画面のロックなどでは防げません。携帯を拾った人にも同じことができます。大事な情報を入れたまま手放したり、信用できない PC につないだりしないでください。この版には、この機能を切る設定がありません。

## 全体の流れ

| 段 | すること | 携帯への書き込み |
|---|---|---|
| 1 | PC で一式を作る | なし |
| 2 | ブートローダーの準備（中身の保存を含む）。**機種の文書で行う** | 機種による（KYF39 と KYF31 は `boot`） |
| 3 | `install`: 本体と起動ファイルを入れる | **`userdata` と `cache` に追加** |
| 4 | 起動して `setup-ssh`: 携帯の SSH の鍵を PC に登録する | なし |

Android のデータを消したり、初期化したりする処理は入っていません。

入れた後は、機種で次のところが違います。

| | KYF39 | KYF31 |
|---|---|---|
| 電話とモバイル通信 | **使わない設定**（`kyf31.nocell`）。Wi-Fi と音は使える | 使う設定。この版で確かめたことは [CHANGELOG](../CHANGELOG.md) にある |
| 起動オプション | `clk_ignore_unused` が要る（`make` が付ける） | 要らない |

## 用意するもの

- 電池を十分に充電した携帯と、データ通信のできる USB ケーブル
- Linux の PC。空き容量は、ビルドに約 15 GB
- ビルドの環境は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の 1 のとおり、`build-all.sh` が作ります
- PC のコマンド: `python3`（3.9 以降）、`fastboot`、`ssh-keygen`、`ssh-keyscan`（Ubuntu ではパッケージ `fastboot`、`openssh-client`）
- ブートローダーの準備で使うもの。機種の文書にあります（KYF39 と KYF31 は [LK2ND.md](../devices/msm8909/LK2ND.md#用意するもの)。microSD カードと、約 17 GB の空きなど）
- SSH の鍵 `~/.ssh/id_ed25519`（無ければ `ssh-keygen -t ed25519`）。更新用の `install-cache.sh` がこの名前の鍵を使います

## 1. PC で一式を作る

```sh
scripts/build-all.sh              # DEVICE の機種の一式（KYF39 で約 3 時間半。GPU=1 で Mesa も作ると約 5 時間半）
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
| KYF39、KYF31 | [`devices/msm8909/LK2ND.md`](../devices/msm8909/LK2ND.md) の 1 から 3 |

**終わりの目印は、`fastboot devices` に携帯が出ることです。** 出たら、ここに戻って 3 に進みます。

ブートローダーの準備が済んだ携帯（一度 garaho2k を入れて消した携帯など）なら、2 は要りません。fastboot で待たせてから 3 に進みます。

## 3. 本体を入れる

携帯が fastboot で待っている状態で始めます。ここから先は、ブートローダーには触りません。

書き込む先は、2 つのパーティションです。どちらも Android が使っている ext4 のまま使い、初期化しません。

| パーティション | 位置 | 足すもの |
|---|---|---|
| `userdata` | `/dev/mmcblk0p18` | `/data/local/trixie`（本体。約 1.7 GB）、`/data/local/kyf31` |
| `cache` | `/dev/mmcblk0p17` | `/cache/extlinux`（カーネルなど。約 10 MB） |

**`/cache/extlinux/extlinux.conf` を置くまで、携帯の起動のしかたは変わりません。** それまでに失敗しても、電源を入れ直せばブートローダーが fastboot で待つので、3.1 からやり直せます。例外は `DO NOT REBOOT` と出たときだけです（3.2）。

### 3.1 インストール用のイメージを起動する

```sh
fastboot boot boot/out/boot-install-kyf39.img      # KYF31: boot-install.img
```

カーネルと最小限のコマンドだけのイメージを、携帯の RAM に送って起動します。携帯の eMMC には何も書かず、パーティションも開きません。

```text
Sending 'boot.img' (… KB)                          OKAY [ … ]
Booting                                            OKAY [ … ]
```

少し待つと、携帯が PC から USB のネットワークとして見えるようになります。

```sh
ip -4 addr | grep 172.16.42        # 172.16.42.2 が出ること（PC の側のアドレス）
```

### 3.2 `install` を実行する

```sh
fi2k install
```

次の順に進みます。

| 表示 | すること | 携帯への書き込み |
|---|---|---|
| `== 1. Check the files on this computer` | rootfs のチェックサムを確かめ、足りないものがないか、鍵や個人の設定が混ざっていないかを調べる | なし |
| `== 2. Look at the phone (reads only)` | 機種、空き容量、ファイルシステム、garaho2k がすでに入っていないかを調べる | なし（読み取り専用で開く） |
| `== 3. What will run on the phone next` | これから携帯で動くコマンドを全部表示し、**ここで止まる** | なし |
| `== 4. Send and unpack the rootfs` | rootfs を `/data/local/trixie.installing` に展開し、チェックサムを確かめる | `userdata` |
| `== 5. The small files, then /cache` | 鍵などを置き、展開先の名前を `/data/local/trixie` に変え、最後に `/cache/extlinux` を置く | `userdata`、`cache` |

3 で止まったときの表示です。

```text
This will write to the phone:
  userdata (mmcblk0p18): add /data/local/trixie (1678 MiB) and /data/local/kyf31
  cache    (mmcblk0p17): add /cache/extlinux; the next start boots garaho2k
Nothing is formatted. Android's apps and data stay.
Do not unplug USB or the battery until it is done.

Type KYF39 to continue, anything else to stop without changes:
```

書く場所と機種を見て、よければ機種名を入力します。ほかの入力なら、何も変えずに終わります。

4 の `sending the rootfs: 100 %` の後、次のように出れば正常です。

```text
first-install: rootfs unpacked
first-install: rootfs in place
extlinux/extlinux.conf: OK
extlinux/initramfs.cpio.gz: OK
extlinux/kyf39.dtb: OK
extlinux/zImage-dtb: OK
first-install: cache in place

Installed. Take the battery out and put it back, then turn the phone on: garaho2k starts.
```

（間に、`[PC]` の行と、届いたファイルの `OK` の行が入ります。）KYF39 の所要時間は、確認の入力も含めて 3 分ほどです（実測）。

**途中で止まったときの対処**

| 止まったところ | 携帯の状態 | すること |
|---|---|---|
| 1 か 2（`Nothing was written`） | 何も変わっていない | 表示された理由を直して、もう一度 `fi2k install` |
| 4（`the rootfs was not installed`） | 展開途中の `trixie.installing` が残っている。起動のしかたは前のまま | もう一度 `fi2k install`。途中のものを消してやり直す |
| 5（`stopped in "finish"`） | 同じ | 同じ。`installed already` と断られたら、次の行のとおりにする |
| 5（`stopped in "cache"`） | 本体はあるが、起動ファイルがそろっていない | [PHONE-RESTORE.md](PHONE-RESTORE.md#garaho2k-を携帯から消す) の `remove` で消してから、もう一度 `fi2k install` |
| `DO NOT REBOOT` | パーティションを正しく外せていない | **電源を切らない。**「[うまくいかないとき](#うまくいかないとき)」へ |

入れたものを全部取り除くには、[PHONE-RESTORE.md](PHONE-RESTORE.md#garaho2k-を携帯から消す) の `remove` を使います。Android のアプリとデータはそのままです。

### 3.3 中で動くコマンド

`install` が携帯の中で実行するもののうち、主なコマンドの説明です。全部は `fi2k --dry-run install` で見られます。コマンドは、携帯の RAM で動いている最小限の Linux に、USB の telnet（172.16.42.1）で送っています。

**調べる（2）。** `ro,noload` は、読み取り専用で、ジャーナルにも触らずに開く指定です。

```text
[phone] tr '\000' '\n' < /proc/device-tree/compatible | grep -x kyocera,kyf39
[phone] mount -t ext4 -o ro,noload /dev/mmcblk0p18 /run/fi-data
[phone] mount -t ext4 -o ro,noload /dev/mmcblk0p17 /run/fi-cache
```

1 行目で、違う機種なら止まります。`userdata` と `cache` は、番号ではなくパーティションの名前で探します（表示の番号は、両機種に共通の値です）。

**rootfs を送る（4）。**

```text
[phone] mount -t ext4 -o noatime /dev/mmcblk0p18 /run/fi-data
[phone] rm -rf /run/fi-data/local/trixie.installing /run/fi-pipe /run/fi-sum
[phone] nc -l -p 9100 < /dev/null | tee /run/fi-pipe | { tar -xpf - -C /run/fi-data/local/trixie.installing; … }
[PC] nc -N 172.16.42.1 9100 < out/phone-rootfs-kyf39.tar
```

- `rw` で開くと、Android が残したジャーナルが反映されます。Android を普通に起動したときと同じです。
- 消すのは、前に途中で止まった `trixie.installing` だけです。
- PC が送る tar を、携帯側で受け取りながら `tar` で展開し、同時にチェックサムを計算します。PC の値と違えば、使わずに止まります。
- PC 側は、進み具合を出すために道具自身が送っていて、`nc` コマンドそのものは使いません。

**小さなファイルを置いて、名前を変える（5）。**

```text
[phone] cp …/authorized_keys …/trixie.installing/root/.ssh/authorized_keys
[phone] tr -d '-' < /proc/sys/kernel/random/uuid > …/trixie.installing/etc/machine-id
[phone] cp …/kyf31-subdisplay /run/fi-data/local/kyf31/kyf31-subdisplay
[phone] mv /run/fi-data/local/trixie.installing /run/fi-data/local/trixie
```

順に、PC から SSH で入るための公開鍵、この携帯だけの番号、背面の画面のプログラムです。全部そろってから、本来の名前にします。

**起動ファイルを置く（5 の最後）。**

```text
[phone] mount -t ext4 /dev/mmcblk0p17 /run/fi-cache
[phone] cp …/extlinux/extlinux.conf /run/fi-cache/extlinux/extlinux.conf.new
[phone] (cd /run/fi-cache && … | sha256sum -c)
[phone] mv /run/fi-cache/extlinux/extlinux.conf.new /run/fi-cache/extlinux/extlinux.conf
[phone] umount /run/fi-cache
[phone] dd if=/dev/mmcblk0p17 bs=1 skip=1120 count=1 | hexdump …
```

| ファイル | 中身 |
|---|---|
| `zImage-dtb` | カーネル |
| `initramfs.cpio.gz` | 最初に動くプログラム。`/data/local/trixie` を開いて画面を起動する |
| `kyf39.dtb`（`kyf31.dtb`） | 機種の部品の表 |
| `extlinux.conf` | ブートローダーが読む設定。上のファイル名と起動オプション |

設定ファイルは、ほかの 3 つがそろって照合できてから、最後に本来の名前にします。これが、起動のしかたが変わる瞬間です。最後の行は、ext4 に「回復が要る」の印が残っていないかを見ています。ブートローダーは、印の残った `/cache` を読めません。

### 空き容量が足りないとき

Android のデータが多く残っています。元の Android に戻し（[PHONE-RESTORE.md](PHONE-RESTORE.md#元の-android-に戻す)）、必要なものを写してから、Android の設定で自分で減らすか初期化してください。道具が代わりに消すことはありません。そのあとは、保存を新しい場所に取り直すところ（2）からやり直します。

## 4. 起動して、更新できるようにする

電池を入れ直して電源を入れます。garaho2k が起動して 1 分ほどたったら、USB でつないだまま実行します。

```sh
fi2k setup-ssh
```

携帯の SSH の鍵と USB のアドレスを PC に登録します。携帯には書きません。中で動くのは次の 2 つで、前の登録があれば `.old` を付けて残します。

```text
[PC] ssh-keyscan -T 10 172.16.42.1 > boot/standalone/out/known_hosts
[PC] echo 172.16.42.1 > boot/standalone/out/phone-addr
```

`Stored the phone's SSH key.` と出れば終わりです。次のコマンドで、パスワードも鍵の確認も無しに携帯の時刻が出れば、つながっています。

```sh
ssh -o UserKnownHostsFile=boot/standalone/out/known_hosts root@172.16.42.1 date
```

`install-cache.sh` はこの 2 つのファイルを読みます。これで以降の更新は `boot/standalone/out/install-cache.sh` で行えます。なお、`fi2k setup-ssh` で `no SSH at 172.16.42.1` と出たら、まだ起動の途中です。少し待ってやり直します。

- 最初は時計が 1970 年になっています。設定から Wi-Fi につなぐと合い、その後は再起動しても合ったままです。
- 画面、キー、開け閉め、音、Wi-Fi を自分で確かめてください。メイン画面が真っ黒なら、もう一度起動します（KYF31 でまれに起きます）。
- 【KYF39】`kyf31.nocell` を付けて起動するので、電話、SMS、モバイル通信は使えません。
- 新しく入れた携帯は、カーネルのログを残しません。不具合を調べるときは [`kyf31-logs on`](BUILD-AND-DEPLOY.md#動作の記録ログを残す) を実行します。残している間は、起動後 1 分ほど電池を外さないでください（`/cache` に書いている途中で切れると、起動できなくなることがあります）。

## うまくいかないとき

| 症状 | すること |
|---|---|
| 保存や `boot` の書き込みで止まった、書き込みモードに入れない | 機種の文書を見ます（KYF39 と KYF31 は [LK2ND.md](../devices/msm8909/LK2ND.md#うまくいかないとき)） |
| `cannot reach 172.16.42.1` | PC の USB ネットワークに 172.16.42.2 が付いているか（`ip addr`）を見ます |
| `DO NOT REBOOT` | `python3 tools/scripts/kyf31_mlsh.py 'cat /proc/mounts'` を実行して結果を見ます。`/run/fi-cache` や `/run/fi-data` が残っていれば `python3 tools/scripts/kyf31_mlsh.py 'sync; umount /run/fi-cache; umount /run/fi-data'` を実行し、消えたことを確かめます |
| `not enough space` | 「[空き容量が足りないとき](#空き容量が足りないとき)」を見ます |
| `arrived damaged` | 送っている途中でデータが化けたか、通信が切れました。ケーブルを確かめて、もう一度行います |
| 起動ファイルを入れたのに、ブートローダーが fastboot で待つ | `/cache` が正しく外れていません。3.1 の `fastboot boot` をして `python3 tools/scripts/kyf31_mlsh.py 'mkdir -p /run/c; mount -t ext4 /dev/mmcblk0p17 /run/c && umount /run/c'` を実行すると直ります |

## 確認の状況

2026-12-31 の時点です。ブートローダーの準備の状況は、機種の文書にあります（[LK2ND.md](../devices/msm8909/LK2ND.md#確認の状況)）。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| `make install-image` のイメージでの起動 | 確認済み | **未確認**（似たオプションの RAM 起動は確認済み） |
| 未改造の携帯の `userdata` と `cache` を開くこと | **未確認**（保存した中身は ext4 で、空きは足りる） | **未確認** |
| `install` の中身（書き込みの順番とコマンド） | 確認済み（前の garaho2k を `remove` で消した携帯で） | **未確認**（PC のリハーサルだけ） |
| 今の `first-install.py` と `phone.sh`（英語の表示と `--dry-run` を含む） | **未確認**（PC のリハーサルだけ） | **未確認**（同じ） |
| 新しく作った rootfs での初回の起動、`setup-ssh`、Wi-Fi、メニューからの再起動 | 確認済み | **未確認** |

戻す手順の状況は [PHONE-RESTORE.md](PHONE-RESTORE.md#確認の状況) にあります。

PC でのリハーサルです。携帯の代わりに、initramfs と同じ busybox と偽の KEDL 装置を使います。ブートローダーの準備の段も試し、root は要りません。

```sh
python3 boot/tests/test-first-install.py
boot/tests/rehearse-first-install.sh boot/rootfs-init/bin/busybox $DEVICE     # qemu-user-static、uidmap が必要
```

リハーサルでは、パーティションの代わりにディレクトリを使います。ext4 を開くところと、実際の USB の速さや切断は試していません。
