> ビルドとインストールのコマンドは utilities リポジトリのルートで実行してください。TV は `-Dtv=enabled` を指定します。

bananui 用のカメラ画面です。C、bananui2、GLib/GIO、Pango/Cairo を使います。
撮影処理と音声機器の操作はアプリに含めず、外部ブリッジに要求します。端末では撮影した写真を UI セッションのユーザーの `$HOME/Pictures` に保存します。

```
meson setup _build --prefix=/usr/local
ninja -C _build
meson test -C _build --print-errorlogs
ninja -C _build install
```

外部ブリッジの要求先と状態ディレクトリは `BANANUI_CAMERA_REQUEST` と `BANANUI_CAMERA_DIR` で変更できます。
未指定の場合は `BANANUI_SYS_DIR`、存在する場合は `/run/bananui-sys`、最後に `/run/bananui` の順で基準ディレクトリを選びます。
