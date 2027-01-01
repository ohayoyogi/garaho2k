# 初回インストール手順

純正状態の京セラ KYF39 または KYF31 に、初めて garaho2k をインストールする手順です。上から順に進めてください。手順 2 のブートローダー準備は機種ごとのドキュメントへ移り、完了後にここへ戻ります。

- インストール後の通常更新: [ビルド・デプロイ・検証ガイド](../development/build-and-deploy.md#4-2-通常の更新)
- ロールバック・削除・Android への復元: [復元とアンインストール手順](restore.md)

> **緊急通報（110、118、119）には使用しないでください。** 生命や安全に関わる連絡には、必ず別の電話を使用してください。

> **インストールに伴うリスク:** ブートローダーの書き込みにより `boot` パーティションを置き換えるため、復元するまで純正 Android は起動しなくなります。手順に Android のデータを消去する処理は含まれませんが、失敗すると端末が起動不能になったりデータを失ったりするおそれがあります。購入時のままの端末でインストールから Android への復元までを一貫して行う手順はまだ通しで検証されていないため、起動不能やデータ消失が起きても問題のない端末で実施してください。

> **USB 接続時のセキュリティ注意:** garaho2k を導入した端末は、USB で PC に接続するだけでパスワードなしに root シェルから端末全体を操作できます（写真、連絡先、SMS などの読み取りや削除を含みます）。画面ロック等では防げません。重要な個人情報を入れたまま手放したり、信頼できない PC に接続したりしないでください。

---

## 表記と共通コマンド

- 特に記載のない手順は **KYF31 / KYF39 共通** です。片方のみに該当する内容は【KYF39】【KYF31】と示します。
- コマンドはすべて Linux PC のターミナルで、リポジトリのルートディレクトリから実行します。作業を始める前に、対象機種とエイリアスを設定してください（新しいターミナルを開いた場合は再実行が必要です）。

```sh
export DEVICE=kyf39        # KYF31 の場合は kyf31
alias fi2k="scripts/first-install.py --device $DEVICE"
```

---

## 全体の流れ

| ステップ | 内容 | 端末への書き込み先 |
|---|---|---|
| 1 | PC でビルドとインストール用イメージを作成 | なし |
| 2 | バックアップとブートローダー準備（[KYF31 / KYF39 手順](bootloader-msm8909.md)） | `boot` パーティション |
| 3 | `fi2k install` で本体と起動ファイルを配置 | `userdata`・`cache` に追加 |
| 4 | 初回起動と `fi2k setup-ssh` で SSH 鍵を PC へ登録 | なし |

Android のパーティションのフォーマットや既存データの消去は行いません。導入後の機種差は次のとおりです。

| 項目 | KYF39 | KYF31 |
|---|---|---|
| モバイル通信・通話 | 無効設定（`kyf31.nocell`）。Wi-Fi と音声は利用可能 | 有効設定 |
| 起動オプション | `clk_ignore_unused` を付与（`make` が自動設定） | 不要 |

---

## インストールスクリプトの動作

書き込みには [`scripts/first-install.py`](../../scripts/first-install.py)（上記の `fi2k`）をステップごとに実行します。機種確認、空き容量チェック、チェックサム検証、中断時の後処理を行うため、内部コマンドの手動実行は推奨しません。

スクリプトの主な仕様は次のとおりです（出力メッセージは英語です）。

- 実行するコマンドを事前に表示します（`[PC]` は PC 側、`[phone]` は端末側）。
- 端末へ書き込むステップでは、実行予定のコマンドと書き込み先をすべて表示して一旦停止し、機種名（`KYF39` または `KYF31`）を手動入力した場合のみ続行します（確認を省略するオプションはありません）。
- `--dry-run` を付けると、端末を接続せずに実行予定のコマンドだけを確認できます。

  ```sh
  fi2k --dry-run install
  ```

- 端末側で実行するスクリプトは [`boot/first-install/phone.sh`](../../boot/first-install/phone.sh) です。端末の RAM（`/run`）に転送して実行し、終了後に削除します。

---

## 前提条件

- 十分に充電した KYF39 または KYF31 と、データ通信対応の USB ケーブル
- Linux PC（ビルド用に約 15 GB の空き容量。ビルド環境の構築は [ビルド・デプロイ・検証ガイド](../development/build-and-deploy.md) を参照）
- PC 側の必須コマンド: `python3`（3.9 以降）、`fastboot`、`ssh-keygen`、`ssh-keyscan`（Ubuntu では `fastboot`、`openssh-client` パッケージ）
- ブートローダー準備に必要な機材（microSD カード、バックアップ用に別途約 17 GB の空き容量など。[KYF31 / KYF39 ブートローダー手順](bootloader-msm8909.md#前提条件) を参照）
- SSH 鍵 `~/.ssh/id_ed25519`（未作成の場合は `ssh-keygen -t ed25519` で作成。更新用スクリプト `install-cache.sh` が使用します）

---

## 1. ビルドとインストール用イメージの作成

```sh
scripts/build-all.sh              # 対象機種の一式をビルド（KYF39 で約 3.5 時間、GPU=1 指定時は約 5.5 時間）
make install-image DEVICE=$DEVICE # インストール用の RAM 起動イメージを作成
```

rootfs の設定は機種ごとに異なるため、**1 つのワークスペースでは 1 機種のみをビルドしてください**（複数機種を扱う場合は `G2K_WORKSPACE` でワークスペースを分けます。詳細は [ビルド・デプロイ・検証ガイド](../development/build-and-deploy.md#一括ビルドと検証) を参照してください）。

このステップで生成され、手順 3 で使用する主なファイルは次のとおりです。

| ファイル | 用途 |
|---|---|
| `boot/out/boot-install-kyf39.img`（KYF31 は `boot-install.img`） | インストール用 RAM 起動イメージ |
| `out/phone-rootfs-<機種>.tar` および `.sha256` | Debian rootfs 本体とチェックサム |
| `out/kyf31-subdisplay`、`boot/out/extlinux-<機種>.tar.gz` | 背面サブディスプレイデーモン、`/cache` 用起動ファイル一式 |

ブートローダーイメージも同時に生成されます。

---

## 2. ブートローダーの準備

[ブートローダー（lk2nd）の準備と復元（KYF31 / KYF39）](bootloader-msm8909.md) の手順 1〜3 を実施し、eMMC のバックアップと lk2nd の書き込みを完了してください。

- **完了の目印:** 端末を起動し、`fastboot devices` に端末が表示されること。
- すでに lk2nd が書き込まれている端末（一度 garaho2k を削除した端末など）では手順 2 は不要です。端末を fastboot 待機状態にして手順 3 へ進んでください。

---

## 3. 本体のインストール

端末が fastboot で待機している状態から開始します。以降のステップではブートローダーには触れません。

書き込み先は Android が使用している既存の ext4 パーティション 2 か所です。フォーマットは行いません。

| パーティション | デバイス | 追加されるファイル |
|---|---|---|
| `userdata` | `/dev/mmcblk0p18` | `/data/local/trixie`（rootfs 本体、約 1.7 GB）、`/data/local/kyf31` |
| `cache` | `/dev/mmcblk0p17` | `/cache/extlinux`（カーネル・initramfs 等、約 10 MB） |

**`/cache/extlinux/extlinux.conf` を配置するまでは、端末の起動方式は変わりません。** 途中で失敗しても、`DO NOT REBOOT` と表示された場合を除き、電源を入れ直して手順 3.1 からやり直せます。

### 3.1 インストール用イメージの RAM 起動

```sh
fastboot boot boot/out/boot-install-kyf39.img      # KYF31 の場合は boot-install.img
```

最小限のカーネルと initramfs を端末の RAM に転送して起動します。この時点では eMMC への書き込みやパーティションのマウントは行いません。

```text
Sending 'boot.img' (… KB)                          OKAY [ … ]
Booting                                            OKAY [ … ]
```

数秒待つと、PC 側に USB ネットワークインターフェースが現れます。PC 側に `172.16.42.2` が割り当てられていることを確認してください。

```sh
ip -4 addr | grep 172.16.42
```

### 3.2 `fi2k install` の実行

```sh
fi2k install
```

処理は次の 5 段階で進みます。

| 表示 | 処理内容 | 書き込み先 |
|---|---|---|
| `== 1. Check the files on this computer` | rootfs のチェックサム検証、不足ファイルや不要な鍵・設定の混入確認 | なし |
| `== 2. Look at the phone (reads only)` | 機種、空き容量、ファイルシステム、既存の garaho2k の有無を確認 | なし（読み取り専用マウント） |
| `== 3. What will run on the phone next` | 端末で実行するコマンドをすべて表示し、確認入力待ちで停止 | なし |
| `== 4. Send and unpack the rootfs` | rootfs を `/data/local/trixie.installing` へ展開しつつチェックサム検証 | `userdata` |
| `== 5. The small files, then /cache` | SSH 公開鍵等を配置し、`trixie` へリネーム後、最後に `/cache/extlinux` を配置 | `userdata`、`cache` |

段階 3 で次のような確認プロンプトが表示されます。

```text
This will write to the phone:
  userdata (mmcblk0p18): add /data/local/trixie (1678 MiB) and /data/local/kyf31
  cache    (mmcblk0p17): add /cache/extlinux; the next start boots garaho2k
Nothing is formatted. Android's apps and data stay.
Do not unplug USB or the battery until it is done.

Type KYF39 to continue, anything else to stop without changes:
```

機種名と書き込み先を確認し、問題なければ機種名を入力します（それ以外の入力では何も変更せず終了します）。所要時間は確認入力を含めて約 3 分です。完了すると次のように表示されます。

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

#### 途中で失敗した場合の対処

| 停止箇所 | 端末の状態 | 対処 |
|---|---|---|
| 段階 1 または 2（`Nothing was written`） | 変更なし | 表示された原因を解消し、`fi2k install` を再実行 |
| 段階 4（`the rootfs was not installed`） | 展開途中の `trixie.installing` が残存（起動方式は未変更） | `fi2k install` を再実行（途中ファイルを自動削除して再開） |
| 段階 5（`stopped in "finish"`） | 同上 | 同上。`installed already` と表示された場合は下の行を参照 |
| 段階 5（`stopped in "cache"`） | rootfs は配置済み、起動ファイルが不完全 | [復元とアンインストール手順](restore.md#garaho2k-の削除) の `fi2k remove` で削除後、再実行 |
| `DO NOT REBOOT` | パーティションのアンマウントに失敗 | **電源を切らずに** [トラブルシューティング](#トラブルシューティング) を実施 |

#### 空き容量が不足している場合

Android のデータが多く残っている場合、`fi2k install` はデータを自動削除せず停止します。[復元とアンインストール手順](restore.md#純正-android-への復元) に従って一度 Android へ戻し、必要なデータを退避したうえで Android 側で空き容量を確保（または初期化）し、手順 2 のバックアップからやり直してください。

### 3.3 スクリプト内部の主な処理

参考として、`fi2k install` が端末側の RAM 環境（USB telnet `172.16.42.1` 経由）で実行する主な処理を以下に示します。全コマンドは `fi2k --dry-run install` で確認できます（手動での入力は不要です）。

1. **検証（段階 2）**: `/proc/device-tree/compatible` で機種を照合し、`userdata` と `cache` をパーティション名で検索して `ro,noload`（ジャーナルへ触れず読み取り専用）でマウントします。
2. **rootfs の転送と展開（段階 4）**: `userdata` を `noatime` でマウントし、残存する `trixie.installing` を削除後、TCP ポート 9100 で tar ストリームを受信しながら展開と同時に SHA-256 を検証します。
3. **付帯ファイルの配置と切り替え（段階 5）**: `authorized_keys`、新規生成した `/etc/machine-id`、`kyf31-subdisplay` を配置してから `trixie.installing` を `/data/local/trixie` へリネームします。
4. **起動ファイルの配置（段階 5 末尾）**: `/cache/extlinux/` に `zImage-dtb`（カーネル）、`initramfs.cpio.gz`（初期起動プログラム）、`<機種>.dtb`（デバイスツリー）を配置してチェックサム照合後、最後に `extlinux.conf` をリネームで確定します。アンマウント後、ext4 スーパーブロックの `RECOVER` フラグが残っていないことを検査します。

---

## 4. 初回起動と SSH の設定

電池を入れ直して電源を入れると garaho2k が起動します。起動後 1 分ほど待ってから、USB を接続したまま以下を実行します。

```sh
fi2k setup-ssh
```

端末の SSH ホスト鍵と USB アドレスが PC 側（`boot/standalone/out/known_hosts` と `boot/standalone/out/phone-addr`）に保存されます（既存の登録がある場合は `.old` を付けて退避します）。端末側への書き込みは行いません。

`Stored the phone's SSH key.` と表示されたら、接続を確認します。

```sh
ssh -o UserKnownHostsFile=boot/standalone/out/known_hosts root@172.16.42.1 date
```

パスワードや鍵確認なしで端末の時刻が表示されれば完了です。以降の更新は `boot/standalone/out/install-cache.sh` を使用できます。なお、`no SSH at 172.16.42.1` と出た場合は起動処理が進行中なので、少し待ってから再実行してください。

### 初回起動後の確認ポイント

- 初回起動直後は時計が 1970 年になっています。設定アプリから Wi-Fi に接続すると自動で時刻が同期され、以降は再起動後も保持されます。
- 画面表示、物理キー、折りたたみ開閉、音声、Wi-Fi の動作を確認してください。
- 【KYF39】`kyf31.nocell` 付きで起動するため、通話・SMS・モバイルデータ通信は無効です。
- 初期設定ではカーネルログを端末内に保存しません。不具合調査でログを有効にする場合は [ビルド・デプロイ・検証ガイド](../development/build-and-deploy.md#4-4-カーネルログの保存設定) を参照してください。

---

## トラブルシューティング

| 症状 | 対処 |
|---|---|
| バックアップや `boot` 書き込みで停止した／KEDL に入れない | [ブートローダー手順のトラブルシューティング](bootloader-msm8909.md#トラブルシューティング) を参照 |
| `cannot reach 172.16.42.1` | PC の USB ネットワークに `172.16.42.2` が付いているか `ip addr` で確認 |
| `DO NOT REBOOT` と表示された | `python3 tools/scripts/kyf31_mlsh.py 'cat /proc/mounts'` でマウント状態を確認し、`/run/fi-cache` や `/run/fi-data` が残っていれば `python3 tools/scripts/kyf31_mlsh.py 'sync; umount /run/fi-cache; umount /run/fi-data'` を実行して解除を確認 |
| `not enough space` | [空き容量が不足している場合](#空き容量が不足している場合) を参照 |
| `arrived damaged` | 転送中のデータ破損または切断。USB ケーブルを確認して再実行 |
| 起動ファイルを配置したのに fastboot で停止する | `/cache` が正常にアンマウントされていません。手順 3.1 の `fastboot boot` で起動し、`python3 tools/scripts/kyf31_mlsh.py 'mkdir -p /run/c; mount -t ext4 /dev/mmcblk0p17 /run/c && umount /run/c'` を実行して修復 |
