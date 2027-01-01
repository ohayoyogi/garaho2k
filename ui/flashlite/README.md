# flashlite-player

KYF31 / KYF39 向けの Ruffle ベース Flash Lite プレーヤーです。Wayland 全画面表示と物理キー操作に対応し、待ち受け画面、データフォルダ、ブラウザから利用します。

## ビルド

以下は `ui/flashlite` ディレクトリで実行します。Ruffle 展開後、Cargo を直接実行する場合は先に `../../patches/alsa/prepare.sh` で `alsa 0.9.1` パッチを準備してください（キャッシュがない場合はホスト側で先に `../../patches/alsa/fetch.sh` を実行）。`make` はこの準備を自動で行います。パッチの詳細は [patches/alsa/SERIES.md](../../patches/alsa/SERIES.md) を参照してください。

```sh
../../patches/alsa/prepare.sh
export CARGO_TARGET_DIR=${CARGO_TARGET_DIR:-$PWD/target}
cargo test --no-default-features
make
make install DESTDIR=/tmp/flashlite-install CARGO_TARGET_DIR="$CARGO_TARGET_DIR"
```

Debian `trixie` `armhf` の `libasound2t64` 向けには `G2K_ALSA_TIME64=1` が必要です（`tools/scripts/rust_cross.sh` は自動設定します。単独 `make` でも `PKG_CONFIG_SYSROOT_DIR` 内に `libasound2t64:armhf.list` があれば自動有効化されます。`bookworm` `armhf` では `G2K_ALSA_TIME64=0` を指定します）。

## キー操作

端末では `flashlite-run --stats FILE.swf` で再生できます。

- **クリア（BackSpace）**: Flash を閉じて元の画面（ブラウザやデータフォルダ）へ戻ります。編集可能な入力欄にフォーカスがある間は 1 文字削除として動作し、空欄でも閉じません（ActionScript 独自の入力画面は判定対象外）。
- **終話**: 入力中を含め、Flash と直接の起動元アプリを閉じて待ち受け画面へ戻ります。
- **右ソフトキー（F2）**: 長押しでも終了せず、押下・解放を SWF へ渡します。

Flash Lite プロファイルでは、数字・`*`・`#`・十字キー・決定（十字キーによるフォーカス移動を含む）を `Player::handle_phone_key` で渡します。`F1`/`F2` は左右ソフトキー（SWF が `SetSoftKeys` を呼んだ後に有効）、`F3` は画質切り替え、`F4`〜`F7` は `SOFT4`〜`SOFT7`、通話キーは `Send` です。`--profile none` では `F1`/`F2` を `PageUp`/`PageDown` として渡します。待ち受け用モードではキーを渡しません。

## 描画と Flash Lite 対応

- `--profile auto|fl11|fl21|fl30|none`（既定 `auto`）: SWF 4 以下は Flash Lite 1.1、5〜7 は 2.1、8 以上は 3.0 として `$version` と `_cap*` を設定します（`none` は通常の Flash Player 扱い）。
- `--scale 1|2`（既定 `1`）: オフスクリーン描画倍率（画面への拡大は最近傍補間）。
- `--quality low|medium|high`: 描画品質。ソフトウェア描画では `low` が高速です。
- `--stats`: 10 秒ごとに FPS、フレーム処理時間、RSS を標準エラーへ出力します。`FLASHLITE_TRACE=1` で `FSCommand2` とキー入力をトレース、`FLASHLITE_PROFILE=1` で 100 フレームごとの段階別時間を出力します。
- **FSCommand2 対応項目**: 電池残量（5 段階）、電源、言語（`ja`）、機種名、日時、`SetSoftKeys`/`ResetSoftKeys`、`SetQuality`、`StartVibrate`/`StopVibrate`（`feedbackd`）、`GetMaxVolumeLevel`/`GetVolumeLevel`、`Quit`（未対応コマンドは `-1` を返却）。

### CPU 描画と部分再描画

既定のレンダラは CPU 描画（Ruffle の `render/tinyskia`）です。`--renderer gl` または `FLASHLITE_RENDERER=gl` で `wgpu` の OpenGL 経路へ切り替えられます（`FLASHLITE_GPU=1` 指定時は `flashlite-run` が `gl` を選択）。なお CPU 描画はビットマップキャッシュ、フィルター、アルファマスク、レイヤーが必要な合成モードには対応していません。

CPU 描画では前フレームと比較して変化した描画命令の新旧外接矩形（8 px 余白付き）のみを再描画します（マスク・合成グループ・背景色・画面サイズ・画質の変化時、および再描画対象が面積の 70% を超える場合は全体を再描画）。

- `RUFFLE_TINYSKIA_PARTIAL=0`: 部分再描画を無効化し毎フレーム全体を描画
- `RUFFLE_TINYSKIA_STATS=1`: 100 フレームごとに再描画割合を出力
- `RUFFLE_TINYSKIA_CHECK=1`: 全体描画との差分画素数を検証（`RUFFLE_TINYSKIA_CHECK_DUMP=DIR` で両画像を保存）
- `RUFFLE_TINYSKIA_PAD` / `RUFFLE_TINYSKIA_RECTCOST`: 余白および矩形コスト（画面面積比 %、既定 5）の調整用

## 音声

- 既定は `--audio alsa` で ALSA の `default` を使用します（`--audio alsa:DEVICE` で出力先指定可能）。PCM・ADPCM・MP3 を最初に鳴らすタイミングで PCM を開き（48 kHz / 2 ch 優先）、最後の再生終了から 1.5 秒後に閉じます。`--audio none` または `alsa` 機能なしビルドでは無音になります。
- `feedbackd` の `Profile` が `quiet` / `silent` の間、および ModemManager が通話・着信・発信・保留・通話待ちを報告している間は音声を抑止し、直ちに PCM を閉じます。Wayland 描画停止中も抑止通知・無音タイマーで PCM を閉じます。
- デバイスサウンド（SWF 埋め込み MIDI / SMAF / MLD）は再生せず、形式とサイズのみ記録します（`_capMIDI` 等は未定義）。
- `fscommand2` の `GetMaxVolumeLevel` は `10`、`GetVolumeLevel` は `/etc/bananui/audio.ini`（`BANANUI_AUDIO_CONFIG` で変更可）の `media` を返します（ミュートまたは `master=0` 時は `0`）。
- 振動は専用スレッドから `feedbackd` の `org.sigxcpu.Feedback.Haptic.Vibrate` を呼び出します。

## 待ち受けモード

待ち受け再生時は `flashlite-run --wallpaper "$XDG_RUNTIME_DIR/standby-flash.frame" --size 240x427 --fps 12 --quality low FILE.swf` で起動します。音声・キー・ネットワーク・端末操作を無効化し、共有ファイル（24 バイトヘッダ `BFW1` + 幅・高さ・stride・形式 `1=XRGB8888`・シーケンス番号、および画素データ）へフレームを書き込みます。

## テスト

### ヘッドレスでのキー・描画テスト

```sh
# テスト用 SWF によるキー操作・フォーカス・クリア・長押しテスト
cargo test --test keys

# FLASHLITE_KEYS（フレーム:キー[:保持フレーム数]）を使った手動確認
python3 ../flashlite-standby/make_key_tests.py "$CARGO_TARGET_DIR/key-tests"
export ALSA_CONFIG_PATH="$PWD/tests/asound-file.conf" FLASHLITE_TRACE=1
FLASHLITE_KEYS='2:D,4:1,6:2,8:3,10:C,12:D,14:S,16:C' cargo run -- \
  --display none --audio none --frames 30 "$CARGO_TARGET_DIR/key-tests/fl_edit.swf"

# ヘッドレス描画のフレームダンプ
EGL_PLATFORM=surfaceless cargo run --no-default-features -- \
  --display none --audio none --frames 3 --dump /tmp/frames --stats movie.swf
```

### 音声録音テスト

`alsa,dbus` 有効ビルドを使い、`/dev/snd` を使わずにプライベートバス上の模擬 `feedbackd` / ModemManager と ALSA file バックエンドで検証します（`dbus-daemon`、Python 3 の `dbus` / `gi` が必要）。

```sh
/usr/bin/python3 ui/flashlite/tests/record_audio.py \
  "$CARGO_TARGET_DIR/release/flashlite-player" ../flashsound-audio-test
```

`--alsa-only` を付けると D-Bus なし状態で再生・PCM 開閉・完了通知・8-bit PCM シークをテストします。

### `trixie` `armhf` time64 ABI 回帰テスト

リポジトリルートから実行します（`qemu-arm-static` または `qemu-arm`、ユーザー名前空間対応の `unshare`、Python 3、およびビルド用 chroot 内の `alsa 0.9.1` Cargo キャッシュが必要）。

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

## ライセンス

[MIT](LICENSE-MIT) または [Apache License 2.0](LICENSE-APACHE) のデュアルライセンス（`MIT OR Apache-2.0`）です。
