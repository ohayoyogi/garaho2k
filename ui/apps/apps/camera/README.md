> ビルドとインストールのコマンドは utilities リポジトリのルートで実行してください。TV は `-Dtv=enabled` を指定します。

bananui 用のカメラ画面です。C、bananui2、GLib/GIO、Pango/Cairo を使います。
撮影処理と音声機器の操作はアプリに含めず、外部ブリッジに要求します。端末では撮影した写真を UI セッションのユーザーの `$HOME/Pictures` に保存します。

右ソフトキー（写真）で、`$HOME/Pictures` の最も新しい写真を開きます。左キーで前の写真、右キーで次の写真に移り、戻る・決定・側面キーでカメラに戻ります。

画面が消えると（携帯をたたんだとき、放置したとき）カメラを止め、点くと同じ画面のまま映像を戻します。撮影の途中なら、撮り終えてから止まります。合図には、シェルが `login1-shim` に出させる `PrepareForSleep` を使います。合図が無い環境では、アプリを閉じるまでカメラは動いたままです。この動きの試験は `tests/test-screen-off.sh` です（使い方はファイルの先頭）。

```
meson setup _build --prefix=/usr/local
ninja -C _build
meson test -C _build --print-errorlogs
ninja -C _build install
```

外部ブリッジの要求先と状態ディレクトリは `BANANUI_CAMERA_REQUEST` と `BANANUI_CAMERA_DIR` で変更できます。
未指定の場合は `BANANUI_SYS_DIR`、存在する場合は `/run/bananui-sys`、最後に `/run/bananui` の順で基準ディレクトリを選びます。
