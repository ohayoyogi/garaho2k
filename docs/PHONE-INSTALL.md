# 携帯に初めて入れる手順

未改造の KYF39 か KYF31 に garaho2k を入れる手順です。**上から順に進めてください。** 2 だけは、機種ごとの文書に移って、終わったらここに戻ります（使うブートローダーが機種で違うためです）。戻すときは [PHONE-RESTORE.md](PHONE-RESTORE.md)、入れた後の更新は [BUILD-AND-DEPLOY.md](BUILD-AND-DEPLOY.md) の「通常の更新」を見てください。

> **未改造の携帯から最初から最後まで通したことは、まだありません。** KYF39 で、前に入れた garaho2k を消してから 3 と 4 を通しました（2026-12-31）。どこまで確かめたかは「[確認の状況](#確認の状況)」にあります。文鎮化やデータの消失が起きても困らない携帯で試してください。

> **緊急通報（110、118、119）につながるかは確かめていません。** 入れた携帯を、ただ 1 台の電話として使わないでください。

- 印の無いところは**両機種で共通**です。片方だけのところには【KYF39】【KYF31】、分からないところには【KYF39 では未確認】と書きます。
- コマンドはリポジトリの一番上で、最初に機種を決めてから実行します。

  ```sh
  export DEVICE=kyf39        # KYF31 なら kyf31
  alias fi2k="scripts/first-install.py --device $DEVICE"
  ```

> **USB の注意: garaho2k の入った携帯は、USB で PC につなぐだけで、パスワード無しで全部を操作できます。** 写真、連絡先、SMS を読むことも、消すこともできます。画面のロックなどでは防げません。携帯を拾った人にも同じことができます。大事な情報を入れたまま手放したり、信用できない PC につないだりしないでください。この版には、切る設定がありません。

## 全体の流れ

| 段 | すること | 携帯への書き込み |
|---|---|---|
| 1 | PC で一式を作る | なし |
| 2 | ブートローダーの準備（中身の保存を含む）。**機種の文書で行う** | 機種による（KYF31 と KYF39 は `boot`） |
| 3 | `install`: 本体と起動ファイルを入れる | **`userdata` と `cache` に追加** |
| 4 | 起動して `setup-ssh` | なし |

書き込む段は、何が変わるかを表示して止まります。機種名（`KYF39` か `KYF31`）を手で入力したときだけ進み、確認を省くオプションはありません。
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
- PC のコマンド: `python3`（3.9 以降）、`fastboot`、`ssh-keygen`、`ssh-keyscan`（Ubuntu では `fastboot`、`openssh-client`）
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
- KYF39 では、確認の入力も含めて 3 分ほどで終わりました。
- 途中で失敗しても、起動ファイルを置き終わるまで、ブートローダーは fastboot で待ちます。3 の初めからやり直せます。
- **「再起動しないでください」と出たら、電源を切らないでください。** `/cache` を正しく外せていません（「[うまくいかないとき](#うまくいかないとき)」へ）。

空き容量が足りないと言われたら、Android のデータが多く残っています。元の Android に戻し（[PHONE-RESTORE.md](PHONE-RESTORE.md#元の-android-に戻す)）、必要なものを写してから、Android の設定で自分で減らすか初期化してください。スクリプトが代わりに消すことはありません。そのあとは、保存を新しい場所に取り直すところ（2）からやり直します。

## 4. 起動して、更新できるようにする

電池を入れ直して電源を入れます。garaho2k が起動したら、USB でつないだまま実行します。

```sh
fi2k setup-ssh
ssh -o UserKnownHostsFile=boot/standalone/out/known_hosts root@172.16.42.1
```

`setup-ssh` は携帯の SSH の鍵と USB のアドレスを `install-cache.sh` に登録します。これで以降の更新は `boot/standalone/out/install-cache.sh` で行えます。

- 最初は時計が 1970 年になっています。設定から Wi-Fi につなぐと合い、その後は再起動しても合ったままです。
- 画面、キー、開け閉め、音、Wi-Fi を自分の目で確かめてください。メイン画面が真っ黒なら、もう一度起動します（KYF31 でまれに起きます）。
- 【KYF39】`kyf31.nocell` を付けて起動するので、電話、SMS、モバイル通信は使えません。
- 新しく入れた携帯は、カーネルのログを残しません。不具合を調べるときは [`kyf31-logs on`](BUILD-AND-DEPLOY.md#動作の記録ログを残す) を実行します。残している間は、起動後 1 分ほど電池を外さないでください（`/cache` に書いている途中で切れると、起動できなくなることがあります）。

## うまくいかないとき

| 症状 | すること |
|---|---|
| `backup`、`write-boot`、`restore-boot` で止まった、書き込みモードに入れない | 機種の文書を見ます（KYF31 と KYF39 は [LK2ND.md](../devices/msm8909/LK2ND.md#うまくいかないとき)） |
| `172.16.42.1 につながりません` | PC の USB ネットワークに 172.16.42.2 が付いているか（`ip addr`）を見ます |
| 「再起動しないでください」 | `python3 tools/scripts/kyf31_mlsh.py 'cat /proc/mounts'` を見ます。`/run/fi-cache` や `/run/fi-data` が残っていれば `python3 tools/scripts/kyf31_mlsh.py 'sync; umount /run/fi-cache; umount /run/fi-data'` を実行し、消えたことを確かめます |
| 起動ファイルを入れたのに、ブートローダーが fastboot で待つ | `/cache` が正しく外れていません。3 の `fastboot boot` をして `python3 tools/scripts/kyf31_mlsh.py 'mkdir -p /run/c; mount -t ext4 /dev/mmcblk0p17 /run/c && umount /run/c'` を実行すると直ります |

## 確認の状況

2026-12-31 の時点です。ブートローダーの準備の状況は、機種の文書にあります（[LK2ND.md](../devices/msm8909/LK2ND.md#確認の状況)）。

| 部分 | KYF39 | KYF31 |
|---|---|---|
| `make install-image` のイメージでの起動 | 確認済み | **未確認**（似たオプションの RAM 起動は確認済み） |
| 未改造の携帯の `userdata` と `cache` を開くこと | **未確認**（保存した中身は ext4 で、空きは足りる） | **未確認** |
| `install` | 確認済み（前の garaho2k を `remove` で消した携帯で） | **未確認**（PC のリハーサルだけ） |
| 新しく作った rootfs での初回の起動、`setup-ssh`、Wi-Fi、メニューからの再起動 | 確認済み | **未確認** |

戻す手順の状況は [PHONE-RESTORE.md](PHONE-RESTORE.md#確認の状況) にあります。

PC でのリハーサル（携帯の代わりに、initramfs と同じ busybox と偽の KEDL 装置を使います。ブートローダーの準備の段も試します。root は要りません）:

```sh
python3 boot/tests/test-first-install.py
boot/tests/rehearse-first-install.sh boot/rootfs-init/bin/busybox $DEVICE     # qemu-user-static、uidmap が必要
```

リハーサルでは、パーティションの代わりにディレクトリを使います。ext4 を開くところと、実際の USB の速さや切断は試していません。
