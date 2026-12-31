# ブートローダーに求めること

garaho2k の本体が受け持つのは、**ブートローダーの準備が済んだ携帯に、カーネル、起動用の一式、rootfs を入れるところから**です。どのブートローダーを使うか、どう書き込むか、元の Android にどう戻すかは機種で違うので、機種の文書に分けています。

| 機種 | 使うブートローダー | 準備と戻し方 |
|---|---|---|
| KYF31、KYF39 | lk2nd | [`devices/msm8909/LK2ND.md`](../devices/msm8909/LK2ND.md) |

この文書は、別の機種やブートローダーで動かしたい人のために、今の garaho2k が実際に頼っている機能をまとめたものです。KYF31 と KYF39 に入れるだけなら、読まなくてかまいません（[PHONE-INSTALL.md](PHONE-INSTALL.md) へ）。

> 動かしたことがあるのは、KYF31 と KYF39 の lk2nd だけです。ほかのブートローダーでは試していません。下の条件は、コードを読んでまとめました。

## 無いと起動しない、または使えないもの

| 求めること | 頼っているところ |
|---|---|
| GPT の名前が `cache` の ext4 から、`/extlinux/extlinux.conf` を読んで起動する | [`boot/mk-cache-payload.sh`](../boot/mk-cache-payload.sh) が作る形。使う項目は `default`、`label`（1 つだけ）、`linux`、`initrd`、`fdt`、`append`。ファイル名は、`extlinux.conf` と同じ場所の名前だけを書く |
| 32 ビット ARM の zImage、initramfs、DTB を、重ならない場所に置いて始める | zImage は後ろに DTB を付けたもので、別に `fdt` でも渡す。広げたカーネルは `0x80008000` から `0x81100000` を超える所まで使う（[`boot/mk-boot.sh`](../boot/mk-boot.sh)） |
| DTB に、起動オプション、initramfs の場所、**メモリの大きさ**を書き込む | カーネルの DT では、メモリの大きさが 0 のまま。ブートローダーが埋める |
| **メイン画面を初期化し、映したまま渡す** | カーネルの `msm-mdp3-lite` は、画面を自分では初期化しない。480×854 の出力が動いていて、画像が DT に書かれた場所（`0x83200000`）にあり、クロックと電源が切られていないこと。画面を自分で初期化できるドライバのある機種なら要らない |
| 起動するものが無いとき、または操作したときに、fastboot で待つ | 初めて入れるときと、起動しなくなったときに使う |
| `fastboot boot` で、Android の形のイメージを RAM から起動する | インストール用のイメージ（`make install-image`）と、確認用のイメージ（`make boot-image`） |

`/cache` の ext4 は、**ジャーナルの回復ができないブートローダーでも読める**ように扱います。garaho2k の側で、書いた後に必ず正しく外してから再起動します。

## あれば使うもの

| 機能 | 無いとき |
|---|---|
| RAM の一部を前回の記録（ramoops）のために空け、DT に書く。起動オプション `lk2nd.pass-ramoops` で頼む | 止まったときのカーネルの記録が、次の起動で読めない |
| 再起動の引数 `bootloader` を見て fastboot に入る | キーの操作で入る |
| DT に `serial-number` を書く | USB のシリアル番号が、決まった文字になる |
| DT に Wi-Fi と Bluetooth のアドレスを書く | ドライバに任せる（動きは未確認） |
| 充電器をつないだだけで電源が入ったときに、起動せずに切る | つなぐたびに起動する |

`lk2nd.` で始まる起動オプションは、ほかのブートローダーではただの無視される文字です。

## 別の機種を足すとき

ブートローダーのほかに、次のところが KYF31 と KYF39 を前提にしています。

- 更新の道具（`boot/standalone/out/cache-update.sh`）は、DTB の名前が `kyf31` か `kyf39` のものだけを受け付けます。
- `boot/first-install/phone.sh` は、`userdata` と `cache` という名前の ext4 のパーティションを使います。
- `scripts/first-install.py` は、`kyf31` と `kyf39` だけを受け付けます。`backup`、`write-boot`、`restore-boot` は、この 2 機種の書き込みモードと lk2nd のためのものです。`install`、`setup-ssh`、`remove` は、ブートローダーには触りません。この道具を直さなくても、[PHONE-INSTALL.md](PHONE-INSTALL.md) の 3 のコマンドで手で入れられます。

機種の文書には、使うブートローダー、元の中身の保存、書き込み方、fastboot への入り方、Android への戻し方を書き、上の表に足してください。
