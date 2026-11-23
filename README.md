# flashlite-player（開発途中）

現在は `--display none --frames N --dump DIR FILE.swf` によるヘッドレス描画のみです。Wayland 表示、音声、ソフトキーの接続、振動と端末上の操作はまだ完成していません。端末用プレーヤーとしては使えません。

```sh
export CARGO_TARGET_DIR=/path/to/ruffle-target-flplayer
cargo test
EGL_PLATFORM=surfaceless cargo run -- --display none --frames 3 --dump /tmp/frames --stats movie.swf
```

`--scale 1|2` は描画倍率で、既定値は 2 です。PNG は各フレームの確認用です。`--stats` は描画・読み戻し時間と RSS を表示します。`DeviceInfo` と `FsCommand2Adapter` は将来の Ruffle の FSCommand2 接続用で、まだ呼び出されません。
