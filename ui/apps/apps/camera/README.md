# カメラ

> ビルド・テスト・インストールのコマンドは `ui/apps/` で実行してください。

Bananui 用のカメラアプリケーションです（C、`bananui2`、GLib/GIO、Pango/Cairo）。撮影処理および音声デバイス制御はアプリに含めず、外部ブリッジへ要求します。撮影した写真は UI セッションユーザーの `$HOME/Pictures` に保存されます。

## 操作と動作

- **右ソフトキー（写真）**: `$HOME/Pictures` の最新写真を開きます。左右キーで前後移動し、戻る・決定・サイドキーでカメラへ戻ります。
- **画面消灯・開閉連動**: 画面が消灯するとカメラを停止し、点灯時に映像を再開します（撮影中は完了後に停止）。合図にはシェルが `login1-shim` 経由で発行する `PrepareForSleep` を使用します（合図のない環境では終了まで動作継続）。動作テストは `tests/test-screen-off.sh` です。

## ビルドと環境変数

```sh
meson setup _build --prefix=/usr/local
ninja -C _build
meson test -C _build --print-errorlogs
ninja -C _build install
```

外部ブリッジの要求先と状態ディレクトリは `BANANUI_CAMERA_REQUEST` および `BANANUI_CAMERA_DIR` で上書きできます（未指定時の基準ディレクトリ優先順: `BANANUI_SYS_DIR` → 存在する場合は `/run/bananui-sys` → `/run/bananui`）。
