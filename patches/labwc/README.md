# labwc パッチ

Debian `trixie` の `labwc 0.8.3-1` に対し、以下の変更を加えるパッチ一式です。

- 実 UID/GID と実効 UID/GID が一致する場合の root 起動許可
- `LABWC_HIDE_CURSOR_AT_START=1` 指定時の起動時カーソル非表示（最初のポインタ移動またはボタン入力まで非表示）

UI セッションは既定で一般ユーザー `phone` で起動し、設定により root へ切り替えられます（[UI セッションのユーザー切り替え](../../docs/development/build-and-deploy.md#4-5-ui-セッションのユーザー切り替え)）。

## ビルド

`trixie` `armhf` 環境で `trixie main` の `deb` と `deb-src` を有効にし、本ディレクトリから実行します（APT 操作は root 権限）。

```sh
apt-get update
apt-get install -y build-essential devscripts
apt-get build-dep -y labwc=0.8.3-1
./build.sh
```

`build.sh` は一時ディレクトリで Debian ソースを取得し、バージョンを `0.8.3-1+kyf31.1` としてパッチを適用・ビルドします。出力先は `patches/labwc/out/`（第 1 引数で変更可能）です。

`mmdebstrap` と `armhf` 用 `qemu-user` binfmt を備えたホストでは、リポジトリルートから `sudo rootfs/mk-labwc.sh` でもビルドできます（出力先 `rootfs/out/labwc/`。環境変数 `MIRROR`・`SNAPSHOT` は `mk-feedbackd.sh` と共通）。

## インストール

生成した `.deb` を端末の rootfs 内へコピーし、root 権限でインストールします。

```sh
apt install wlr-randr ./labwc_0.8.3-1+kyf31.1_armhf.deb
```

## エミュレータ向け同梱ビルド

`build-private.sh` は、同一バージョン・同一パッチの `labwc` を Ubuntu 24.04 の専用プレフィックス向け（wlroots・wayland 同梱）にビルドします。バージョンを更新する際は `build.sh` と `versions.lock` の両方を更新してください。

## ライセンス

パッチのライセンスは `labwc` と同じ GPL-2.0-only です。
