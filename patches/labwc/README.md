# KYF31 用 labwc

Debian trixie の labwc 0.8.3-1 に、実 UID/GID と実効 UID/GID が一致する場合の root 起動許可と、起動時のカーソル非表示を追加します。`LABWC_HIDE_CURSOR_AT_START=1` を指定すると、最初のポインタ移動（相対・絶対）またはボタン入力までカーソルを隠します。

UI セッションは既定で一般ユーザーの `phone` で起動し、設定で root に切り替えられます。[セッションの切り替え手順](../../docs/BUILD-AND-DEPLOY.md#3-4-ui-セッションのユーザー切り替え)を参照してください。

## ビルド

trixie armhf 環境で trixie main の `deb` と `deb-src` を有効にし、このディレクトリから以下を実行します。APT の操作は root で行います。

```sh
apt-get update
apt-get install -y build-essential devscripts
apt-get build-dep -y labwc=0.8.3-1
./build.sh
```

`build.sh` は一時ディレクトリで Debian ソースを取得し、パッチを `debian/patches/series` に追加します。版を `0.8.3-1+kyf31.1` に更新し、`dpkg-buildpackage -b -uc -us` で quilt パッチの適用とバイナリビルドを行います。出力は `patches/labwc/out/`（第 1 引数で変更可）です。

mmdebstrap と armhf の qemu-user binfmt があるビルドホストでは、リポジトリ直下から `sudo rootfs/mk-labwc.sh` でもビルドできます。出力は `rootfs/out/labwc/` です。`MIRROR` と `SNAPSHOT` は feedbackd と共通です。

## インストール

生成したパッケージを KYF31 の trixie に置き、そのディレクトリに移動して root で `apt install wlr-randr ./labwc_0.8.3-1+kyf31.1_armhf.deb` を実行します。

## エミュレータの deb への同梱

`build-private.sh` は、同じ版に同じ修正を加えた labwc を、Ubuntu 24.04 で専用ディレクトリ向けにビルドします（wlroots と wayland を同梱）。版を上げるときは、`build.sh` と `versions.lock` の両方を更新してください。

## ライセンス

パッチのライセンスは labwc と同じ GPL-2.0-only です。
