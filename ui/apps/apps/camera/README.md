> ビルド・テスト・インストールのコマンドは utilities リポジトリのルートで実行してください。TV は `-Dtv=enabled` を指定します。

bananui 用のカメラ画面です。C、bananui2、GLib/GIO、Pango/Cairo を使います。
撮影処理と音声機器の操作はアプリに含めず、外部ブリッジに要求します。端末では、撮影した写真が UI セッションのユーザーの `$HOME/Pictures` に保存されます。

右ソフトキー（写真）で、`$HOME/Pictures` の最も新しい写真を開きます。左キーで前の写真、右キーで次の写真に移り、戻る・決定・側面キーでカメラに戻ります。

```
meson setup _build --prefix=/usr/local
ninja -C _build
meson test -C _build --print-errorlogs
ninja -C _build install
```

外部ブリッジの要求先と状態ディレクトリは `BANANUI_CAMERA_REQUEST` と `BANANUI_CAMERA_DIR` で変更できます。
未指定の場合は、基準ディレクトリを `BANANUI_SYS_DIR`、`/run/bananui-sys`（存在する場合）、`/run/bananui` の順で選びます。
