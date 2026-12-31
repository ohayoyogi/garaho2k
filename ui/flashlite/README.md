# flashlite-player

KYF31 向けの Ruffle ベース Flash Lite プレーヤーです。Wayland の全画面表示とキー操作に対応し、待受、データフォルダ、ブラウザから使います。

## ビルド

以下は `ui/flashlite` で実行します。Ruffle の準備後、Cargo を直接使う場合は最初に `../../patches/alsa/prepare.sh` で crates.io のキャッシュから alsa 0.9.1 を展開します（キャッシュが無ければ、先にホストで `../../patches/alsa/fetch.sh` を実行します）。パッチとライセンスは [SERIES.md](../../patches/alsa/SERIES.md) を参照してください。`make` はこの準備も行います。

```sh
../../patches/alsa/prepare.sh
export CARGO_TARGET_DIR=${CARGO_TARGET_DIR:-$PWD/target}
cargo test --no-default-features
make
make install DESTDIR=/tmp/flashlite-install CARGO_TARGET_DIR="$CARGO_TARGET_DIR"
```

trixie armhf の `libasound2t64` 向けには `G2K_ALSA_TIME64=1` が必要です。`tools/scripts/rust_cross.sh` はこれを自動で渡します。単独の `make` でも `PKG_CONFIG_SYSROOT_DIR`（空のときはホストのルート）に Debian の `libasound2t64:armhf.list` があれば有効になります。パッケージ情報のない trixie 用 sysroot では明示的に渡してください。bookworm armhf は `G2K_ALSA_TIME64=0` を使います。`G2K_ALSA_TIME64` を指定しない armv7 向けの Cargo ビルドは警告を出して従来の time32 のままにします。ほかのターゲットでは設定を無視します。

## キー操作

端末では `flashlite-run --stats FILE.swf` で開きます。

- クリア（BackSpace）で Flash を閉じ、ブラウザの元のページやデータフォルダの一覧に戻ります。SWF が自分で終了したときも同じです。
- 編集可能な入力欄にフォーカスがある間は、クリアでカーソルの前を 1 文字だけ消します。選択範囲があるときはその末尾から 1 文字消します。長押しで繰り返さず、空欄やカーソルが先頭のときも閉じません。ActionScript が独自に描いた入力画面は判定できません。
- 終話で Flash と直接の起動元（ブラウザまたはデータフォルダ）を閉じ、待受に戻ります。入力中も使えます。
- 右ソフトキー（F2）は長押しでも終了せず、押下・解放を SWF に渡します。

Flash Lite プロファイルでは、数字・`*`・`#`・十字キー・決定（十字キーによるフォーカス移動を含む）を `Player::handle_phone_key` で渡します。F1/F2 は左右ソフトキー、F3（メール）は画質切り替え、F4〜F7 は SOFT4〜7、通話キーは Send です。ソフトキーは SWF が `SetSoftKeys` を呼ぶまで届きません。`--profile none` では F1/F2 を PageUp/PageDown として渡します。待受の Flash にキーは渡しません。

### ヘッドレスでのキー試験

`cargo test --test keys` は Python 3 で自作 SWF を生成し、入力欄とボタンのフォーカス、クリア、右ソフトキーの長押しを試験します。`--display none` では `FLASHLITE_KEYS` に `フレーム:キー[:保持フレーム数]` をカンマ区切りで指定できます。フレームは 0 始まり、保持は既定で 1 フレームです。数字・`*`・`#`、十字キー（`U D L R`）、決定（`S`）、左右ソフトキー（`[ ]`）、クリア（`C`）が使えます。

```sh
python3 ../flashlite-standby/make_key_tests.py "$CARGO_TARGET_DIR/key-tests"
export ALSA_CONFIG_PATH="$PWD/tests/asound-file.conf" FLASHLITE_TRACE=1
FLASHLITE_KEYS='2:D,4:1,6:2,8:3,10:C,12:D,14:S,16:C' cargo run -- \
  --display none --audio none --frames 30 "$CARGO_TARGET_DIR/key-tests/fl_edit.swf"
FLASHLITE_KEYS='2:]:24' cargo run -- \
  --display none --audio none --frames 30 "$CARGO_TARGET_DIR/key-tests/fl_soft.swf"
```

前者は決定でボタンが `TestDigits` に `12` を出し、次のクリアで正常終了します。後者は 15 fps の動画で 24 フレーム押し続け、`TestKey` に `Down: soft2` と `Up: soft2` が出て最後まで再生します。

## 描画

`--scale 1|2` はオフスクリーン描画倍率です。既定は 1 で、端末での計測では 2 より高速です。画面への拡大は最近傍補間です。`--stats` は 10 秒ごとの FPS、フレーム処理時間の平均・最大と RSS を stderr に出します。

ヘッドレス描画検証には `EGL_PLATFORM=surfaceless cargo run --no-default-features -- --display none --audio none --frames 3 --dump /tmp/frames --stats movie.swf` を使います。PNG は各フレームの確認用です。

## Flash Lite

- `--profile auto|fl11|fl21|fl30|none`（既定 `auto`）: SWF 4 以下は Flash Lite 1.1、5〜7 は 2.1、8 以上は 3.0 として `$version` と `_cap*` を設定します。`none` は通常の Flash Player として再生します。
- fscommand2 は `src/flashlite.rs` が答えます。対応するのは電池（5 段階）、電源、言語（`ja`）、機種名、日時、`SetSoftKeys`/`ResetSoftKeys`（ソフトキーバーの表示）、`SetQuality`、`StartVibrate`/`StopVibrate`（feedbackd）、`Quit` です。`GetDeviceID` など未対応のコマンドは -1 を返します。`FLASHLITE_TRACE=1` で呼び出しとキー入力を stderr に出します。`FLASHLITE_PROFILE=1` で 100 フレームごとに段階別の平均時間（tick、render、gpu、present）を出します。`--quality low|medium|high` で既定の画質を変えられます（ソフトウェア描画では low が速い）。

描画は既定で CPU（Ruffle の `render/tinyskia`、tiny-skia でメモリ上の画素に直接描く）です。`--renderer gl` または `FLASHLITE_RENDERER=gl` で wgpu の OpenGL（llvmpipe）に戻せます。`FLASHLITE_GPU=1` の A304 経路では `flashlite-run` が gl を選びます。端末での比較（2026-11-24、画質 high、60 フレーム。値は CPU 描画、gl の順）: buturn は 1 フレーム 18 ms と 67 ms、CPU 時間 1.3 秒と 11.7 秒。RSS は machiuke01 で 29 MB と 114 MB。CPU 描画はビットマップキャッシュ・フィルター・アルファマスク・レイヤーが要る合成モードに対応しません（マスクされる側をそのまま描きます）。

CPU 描画は変化した範囲だけを描き直します。前のフレームの描画命令と比べて変わった命令の新旧の外接矩形を集め、周りに 8 px の余白を付けた範囲（作業用の画像）に、重なる命令だけを描き直します。マスクや合成のグループが変わったとき、背景色・画面サイズ・画質が変わったとき、描き直す量が全体の 7 割を超えるときは全体を描きます。変化した範囲だけの描き直しにより、待受 20 秒の CPU 時間は sora で約半分、yozora（星を個別のスプライトにした版）で 2.0 秒から 0.9 秒に減ります。

- `RUFFLE_TINYSKIA_PARTIAL=0`: 毎回全体を描きます。
- `RUFFLE_TINYSKIA_STATS=1`: 100 フレームごとに描き直した割合を出します。
- `RUFFLE_TINYSKIA_CHECK=1`: 毎フレーム、範囲の省略をしない全体描画と比べ、差のある画素数を出します（`RUFFLE_TINYSKIA_CHECK_DUMP=DIR` で両方の画素を保存）。2026-11-24 に端末の SWF と feat〜feat6 で、描き直さなかった範囲の差は 0 でした。描き直した範囲の縁では、アンチエイリアスや 1 px の線で数画素の差が出ることがあります。
- `RUFFLE_TINYSKIA_PAD`、`RUFFLE_TINYSKIA_RECTCOST`（矩形 1 つの固定費、画面面積の %、既定 5）は調整用です。

## 音声

- 既定は `--audio alsa` で、ALSA の `default`（端末では `plug → media softvol → dmix`）を使います。`--audio alsa:DEVICE` で出力先を指定できます。PCM・ADPCM・MP3 を最初に鳴らすときに PCM を開き、48 kHz・2 ch を優先します。開けなければ cpal の既定の設定を試します。開いた設定と所要時間を stderr に出します。最後の音が終わって 1.5 秒経つと PCM を閉じます。
- feedbackd の `Profile` が `quiet` または `silent` の間、および ModemManager が着信・発信・通話・保留・通話待ちを報告している間は抑止します。再生を打ち切って PCM をすぐ閉じ、その間の効果音は捨てます。ストリーム音を打ち切っても映像は進み、解除後は次の独立した再生から鳴ります。ModemManager が動いていない場合は通話による抑止はありません。D-Bus なしのビルドでは両方の抑止が無効です。
- Wayland の描画停止中も、抑止の通知と無音時のタイマーで PCM を閉じます。音声だけのために起きたときはフレームを進めません。ヘッドレスでも同じ処理を使います。
- D-Bus のサービスごとに判定します。起動時は初回の取得が済むまで PCM を開かず、初回が失敗した場合はそのサービスによる抑止をせずに取得を再試行します。以降は取得失敗（一部の通話の状態が不明な場合を含む）や切断でも前回の判定を保ちます。再取得・再接続の間隔は 100 ms から最大 6.4 秒まで倍増します。名前の所有者がいないことを確認した場合や、`full`、通話なし、全通話終了を確認した場合に、そのサービスの抑止を解除します。
- `--audio none` で無音にできます。待受は指定にかかわらず無音です。`alsa` 機能なしのビルドも無音です。PC で動かすと既定で PC の ALSA `default` が開くので、音を出したくないときは `--audio none` を付けるか、`ALSA_CONFIG_PATH=ui/flashlite/tests/asound-file.conf`（file と null だけ）を使います。
- AVM1 の `Sound.start()` は、抑止や無音指定、PCM の開始失敗で再生を打ち切った場合も、次の音声状態の更新で `onSoundComplete` を通知します。
- デバイスサウンド（SWF に埋め込まれた MIDI・SMAF・MLD）は、形式と大きさを記録するだけで鳴らしません。`_capMIDI` などは未定義のままです。
- fscommand2 の `GetMaxVolumeLevel` は 10、`GetVolumeLevel` は `/etc/bananui/audio.ini` の `[volume]` の `media` を返します。`muted=true` または `master=0` なら 0、音量を読めなければ -1 です。設定ファイルは `BANANUI_AUDIO_CONFIG` で差し替えられます。
- 振動は feedbackd の `org.sigxcpu.Feedback.Haptic.Vibrate` を専用スレッドから呼びます。`DBUS_SESSION_BUS_ADDRESS` がなければ振動しません。

## 待受

待受用には `flashlite-run --wallpaper "$XDG_RUNTIME_DIR/standby-flash.frame" --size 240x427 --fps 12 --quality low FILE.swf` を使います。音声・キー・ネットワーク・端末への操作を無効にします。表示領域は showAll、余白は黒です。共有ファイルはリトルエンディアンの `BFW1`、幅、高さ、stride、形式（1 = XRGB8888）、シーケンス（各 32 ビット）の 24 バイトヘッダーと画素で構成します。シーケンスは書き込み中に奇数、完了時に偶数となり、読み手はコピー前後が同じ偶数であることを確認します。ファイルの削除は呼び出し元が行います。

## 音声の録音試験

`alsa,dbus` を含むプレーヤーを使い、`/dev/snd` が見えない環境で実行します。`dbus-daemon` と Python 3 の `dbus`、`gi` が必要です。録音先にはリポジトリ外の新しいディレクトリを渡します。

```sh
/usr/bin/python3 ui/flashlite/tests/record_audio.py \
  "$CARGO_TARGET_DIR/release/flashlite-player" ../flashsound-audio-test
```

自作 SWF を生成し、独立したプライベートバスに feedbackd と ModemManager のテスト用サービスを立てます。ALSA は `tests/asound-file.conf` の file と null を使います。開くたびに分けた WAV、`wavcheck.py` の結果、時刻付きのログが録音先に残ります。

`--alsa-only` を付けると両方のバスを利用できない状態で再生、開閉、完了通知、8-bit PCM シークを試験します。1 fps の自作 SWF でフレームの合間に PCM が閉じることも確認します。通常の実行では、同じフレーム待ちの間にマナーを有効にしてすぐに解除しても曲が再開しないことや、通話の `State` を一時的に読めなくした後の再取得も試験します。

### trixie armhf での時刻の ABI の回帰試験

リポジトリのルートから実行します。ホストには `qemu-arm-static` または `qemu-arm`、ユーザー名前空間を使える `unshare`、Python 3 が必要です。ビルド用の chroot に元の alsa 0.9.1 を含む Cargo キャッシュが必要です。

```sh
tools/scripts/rust_cross.sh '
  set -eu
  cd /work/garaho2k/ui/flashlite
  export CARGO_NET_OFFLINE=true
  ../../patches/alsa/prepare.sh
  target=armv7-unknown-linux-gnueabihf
  original=$CARGO_HOME/registry/src/index.crates.io-1949cf8c6b5b557f/alsa-0.9.1
  cargo build --release --locked --target "$target" --config "patch.crates-io.alsa.path=\"$original\""
  cp "target/$target/release/flashlite-player" target/original-player
  cargo build --release --locked --target "$target"
'
ui/flashlite/tests/armhf_qemu.sh ../rootfs-trixie-armhf ../armhf-qemu-test \
  ui/flashlite/target/armv7-unknown-linux-gnueabihf/release/flashlite-player \
  ui/flashlite/target/original-player
```

出力先にはリポジトリ外の新しいディレクトリを指定します。最後の引数を省くと修正版だけを検査します。試験は rootfs のライブラリを QEMU の `-L` で読み、専用のマウント名前空間で `/dev/snd` を空の tmpfs で覆います。`tests/asound-file.conf` で自作の `snd_event.swf` を再生し、元の版は WAV 作成後の SIGSEGV、修正版は PCM 開始と `wavcheck.py` の結果（48 kHz、2 ch、S16、約 440 Hz）を確認します。ストリーム作成時に cpal の ALSA バックエンドが必ず `get_htstamp` を呼びます。

## ライセンス

このディレクトリのコードは、[MIT](LICENSE-MIT) と [Apache License 2.0](LICENSE-APACHE) のどちらかを選べます（MIT OR Apache-2.0）。一部は Ruffle（同じライセンス、Copyright (c) Ruffle LLC and Ruffle contributors）の作りに沿っています。
