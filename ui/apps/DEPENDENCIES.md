# 依存ライブラリ

## `libbananui`

本スイートは同一リポジトリの [`ui/libbananui/`](../libbananui/)（pkg-config 名 `bananui2`、ライセンス LGPL-3.0-or-later）に依存します。

[`patches/libbananui-input.patch`](patches/libbananui-input.patch) は `src/input.c` と `src/input_method.c` に対する文字入力関連の修正パッチ（UTF-8 削除・カーソル処理・空文字列での範囲外参照・メモリ解放修正。公開 API/ABI 変更なし）です。ライセンスは LGPL-3.0-or-later です（[`patches/README.md`](patches/README.md)）。

この修正は `ui/libbananui/` へ取り込み済みのため、garaho2k リポジトリ内での通常ビルド時に適用する必要はありません。パッチは upstream の `libbananui`（基準コミット `aa7edf259fb27036682d23556f6c92c5be6560b2`、`igel-interpreter` サブモジュール `4fcf8c8e4522209485454d343f14cacf6ea922a7`）へ単独適用する場合のために保持しています。

```sh
git apply --check /path/to/garaho2k/ui/apps/patches/libbananui-input.patch
git apply /path/to/garaho2k/ui/apps/patches/libbananui-input.patch
```

## ビルド依存

- **共通**: Meson 0.56 以降、Ninja、C コンパイラ、pkg-config、GLib 2.74 以降、GIO、Pango、Cairo、`libbananui`
- **`apps/` 配下**: `gio-unix-2.0`（GPS は `libm` も使用）
- **テレビ・動画**: FFmpeg（`libavformat`、`libavcodec`、`libavutil`、`libswscale`、`libswresample`）、ALSA、スレッド（テレビは既定無効、`-Dtv=enabled` で有効化）
- **設定アプリの音量確認音**: GSound（任意、既定 `-Dsettings_sound_preview=auto`）

## 実行時依存

- Wayland コンポジタ、text-input-v3 対応 IME（日本語かな漢字変換には Bananui シェルの IME）、日本語フォント
- 外部連携コンポーネント: GPS は NMEA FIFO（`bananui-locd`）、カメラは撮影ブリッジ、テレビはチューナーコマンド（既定 `kyf31-isdbt`、`BANANUI_TV_TUNER` で変更可）
