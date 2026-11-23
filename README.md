# flashlite-player

KYF31 向けの Ruffle ベース Flash Lite プレーヤーです。Wayland の全画面表示とキー操作に対応します。音声、振動、FSCommand2 の接続は今後の作業です。実機での動作は未検証です。

```sh
export CARGO_TARGET_DIR=${CARGO_TARGET_DIR:-$PWD/target}
cargo test --no-default-features
cargo build --release --target armv7-unknown-linux-gnueabihf
make install DESTDIR=/tmp/flashlite-install CARGO_TARGET_DIR="$CARGO_TARGET_DIR"
```

端末では `flashlite-run --stats /root/flpoc/corpus/fl11_anim.swf`。右ソフトキー（F2）の 1 秒以上の長押し、または終話キーで終了します。通常の F1/F2 は PageUp/PageDown として SWF に渡します。シェルのソフトキーバーには「メニュー」「終了」を表示します。

`--scale 1|2` はオフスクリーン描画倍率です。既定の 1 は、端末での既存計測で 2 より高速だったため選択しています。画面への拡大は最近傍補間です。`--stats` は 10 秒ごとの FPS、フレーム処理時間の平均・最大と RSS を stderr に出します。

ヘッドレス検証には `EGL_PLATFORM=surfaceless cargo run --no-default-features -- --display none --frames 3 --dump /tmp/frames --stats movie.swf` を使います。PNG は各フレームの確認用です。`DeviceInfo` と `FsCommand2Adapter` は将来の Ruffle の FSCommand2 接続用で、まだ呼び出されません。
