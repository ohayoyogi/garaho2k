# flashlite-player（開発途中）

現時点では `--display none --frames N --dump DIR FILE.swf` のヘッドレス描画だけを実装中です。Wayland、音声、ソフトキー、振動および端末上の操作は未実装です。端末用プレーヤーとしてはまだ使えません。

```sh
CARGO_TARGET_DIR=/path/to/target cargo test
EGL_PLATFORM=surfaceless cargo run -- --display none --frames 3 --dump /tmp/frames movie.swf
```

`--scale 1|2` は描画倍率を指定します。既定値 1 は、端末での計測において 2 より高速です。出力された連番 PNG は各フレームの確認に使えます。これはまだ表示用の低コスト読み戻し経路ではありません。

`DeviceInfo` は今後の FSCommand2 接続用インターフェースです。現在は Ruffle から呼び出されず、バイブレーション等の端末機能も動きません。
