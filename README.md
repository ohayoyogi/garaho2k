# flashlite-player

KYF31 向けの Ruffle ベース Flash Lite プレーヤーです。Wayland の全画面表示とキー操作に対応します。実機での動作は未検証です。

```sh
export CARGO_TARGET_DIR=${CARGO_TARGET_DIR:-$PWD/target}
cargo test --no-default-features
cargo build --release --target armv7-unknown-linux-gnueabihf
make install DESTDIR=/tmp/flashlite-install CARGO_TARGET_DIR="$CARGO_TARGET_DIR"
```

端末では `flashlite-run --stats /root/flpoc/corpus/fl11_anim.swf`。右ソフトキー（F2）の 1 秒以上の長押し、または終話キーで終了します。Flash Lite プロファイルでは、キーを `Player::handle_phone_key` で渡します。数字・`*`・`#`・十字キー・決定（D-pad によるフォーカス移動を含む）・クリアを渡します。F1/F2 は左右ソフトキー、F3〜F7（メール・ブラウザ・刻印 F1〜F3）は SOFT3〜7 として渡し、通話キーは Send として渡します。ソフトキーは SWF が `SetSoftKeys` を呼ぶまで届きません。`--profile none` では従来どおり F1/F2 を PageUp/PageDown として渡します。シェルのソフトキーバーには「メニュー」「終了」を表示します。

`--scale 1|2` はオフスクリーン描画倍率です。既定の 1 は、端末での既存計測で 2 より高速だったため選択しています。画面への拡大は最近傍補間です。`--stats` は 10 秒ごとの FPS、フレーム処理時間の平均・最大と RSS を stderr に出します。

ヘッドレス検証には `EGL_PLATFORM=surfaceless cargo run --no-default-features -- --display none --frames 3 --dump /tmp/frames --stats movie.swf` を使います。PNG は各フレームの確認用です。
## Flash Lite

- `--profile auto|fl11|fl21|fl30|none`（既定 `auto`）：SWF 4 以下は Flash Lite 1.1、5〜7 は 2.1、8 以上は 3.0 として `$version` と `_cap*` を設定します。`none` は通常の Flash Player として再生します。
- fscommand2 は `src/flashlite.rs` が答えます。電池（5 段階）、電源、言語（`ja`）、機種名、日時、`SetSoftKeys`/`ResetSoftKeys`（ソフトキーバーの表示）、`SetQuality`、`StartVibrate`/`StopVibrate`（feedbackd）、`Quit`。電波、音量、`GetDeviceID` などは -1（未対応）です。`FLASHLITE_TRACE=1` で呼び出しとキー入力を stderr に出します。`FLASHLITE_PROFILE=1` で 100 フレームごとに段階別の平均時間（tick、render、gpu、present）を出します。`--quality low|medium|high` で既定の画質を変えられます（ソフトウェア描画では low が速い）。

描画は既定で CPU（Ruffle の `render/tinyskia`、tiny-skia でメモリ上の画素に直接描く）です。`--renderer gl` または `FLASHLITE_RENDERER=gl` で wgpu の OpenGL（llvmpipe）に戻せます。`FLASHLITE_GPU=1` の A304 経路では `flashlite-run` が gl を選びます。電話での比較（2026-11-24、画質 high、60 フレーム）: buturn は 1 フレーム 18 ms と 67 ms、CPU 時間 1.3 秒と 11.7 秒。RSS は machiuke01 で 29 MB と 114 MB。CPU 描画はビットマップキャッシュ・フィルター・アルファマスク・レイヤーが要る合成モードに対応しません（マスクされる側をそのまま描きます）。
- デバイスサウンド（SWF に埋め込まれた MIDI・SMAF・MLD）は、形式と大きさを記録するだけで鳴らしません。`_capMIDI` などは未定義のままです。
- `--audio none|alsa[:DEVICE]`（既定 `none`）：Ruffle 自身の音（PCM・ADPCM・MP3）を ALSA へ出します。端末には dmix がなく、ALSA のデバイスを開くと着信音や通話の音声が同じデバイスを開けなくなるため、既定では出しません。
- 振動は feedbackd の `org.sigxcpu.Feedback.Haptic.Vibrate` を専用スレッドから呼びます。`DBUS_SESSION_BUS_ADDRESS` がなければ振動しません。


待受用には `flashlite-run --wallpaper "$XDG_RUNTIME_DIR/standby-flash.frame" --size 240x427 --fps 12 --quality low FILE.swf` を使います。音声・キー・ネットワーク・端末への操作を無効にします。表示領域は showAll、余白は黒です。共有ファイルはリトルエンディアンの `BFW1`、幅、高さ、stride、形式（1 = XRGB8888）、シーケンス（各32ビット）の24バイトヘッダーと画素で構成します。シーケンスは書込み中に奇数、完了時に偶数となり、読手はコピー前後が同じ偶数であることを確認します。ファイルの削除は呼出し元が行います。
