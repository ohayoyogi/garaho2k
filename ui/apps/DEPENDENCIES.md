# 依存ライブラリ

## libbananui

アプリは、同じリポジトリの [`ui/libbananui/`](../libbananui/) にある libbananui（pkg-config の名前は `bananui2`）を使います。libbananui のライセンスは LGPL-3.0-or-later で、アプリの MIT ライセンスとは別です。

[`patches/libbananui-input.patch`](patches/libbananui-input.patch) は、libbananui の文字入力の修正です。`src/input.c` と `src/input_method.c` だけを変え、公開 API と ABI は変えません。UTF-8 の文字の削除とカーソルの処理、空の文字列での範囲外の参照、文字列の解放を直します。パッチの著作権とライセンス（LGPL-3.0-or-later）は [patches/README.md](patches/README.md) にあります。

この修正は、`ui/libbananui/` にすでに入っています。garaho2k でビルドするときに、パッチを当てる必要はありません。`ui/libbananui/` にはその後の変更もあるので、パッチはそのままでは当たりません。

パッチは、上流の libbananui に当てるときのために残しています。元にした上流のコミットは次のとおりです。

- libbananui: `aa7edf259fb27036682d23556f6c92c5be6560b2`
- igel-interpreter サブモジュール: `4fcf8c8e4522209485454d343f14cacf6ea922a7`

上流の libbananui のチェックアウトの中で、次のように当てます（`/path/to/garaho2k` は、このリポジトリの絶対パスに置き換えます）。同じ修正が入っている版には、二重に当てないでください。

```sh
git apply --check /path/to/garaho2k/ui/apps/patches/libbananui-input.patch
git apply /path/to/garaho2k/ui/apps/patches/libbananui-input.patch
```

## ビルドに要るもの

- アプリ: Meson 0.56 以降、Ninja、C コンパイラ、pkg-config、GLib 2.74 以降、GIO、Pango と Cairo。libbananui をビルドするときは、libbananui の依存も要ります。
- `apps/` の下のアプリ: `gio-unix-2.0`。GPS は libm も使います。
- テレビと動画: FFmpeg（libavformat、libavcodec、libavutil、libswscale、libswresample）、ALSA、スレッド。テレビは既定で無効です（`-Dtv=enabled` で有効）。
- 設定アプリの音量の確認音: GSound（任意。既定は `-Dsettings_sound_preview=auto`）。

## 動かすときに要るもの

- 表示は Wayland です。文字入力には text-input-v3 と、対応する IME を使います。日本語のかな漢字変換は、Bananui のシェルの IME を使います。日本語を表示するには、日本語のフォントも要ります。
- アプリによっては、外のプログラムやサービスを使います。GPS は NMEA の FIFO、カメラは撮影のブリッジ、テレビはチューナーのコマンドを使います。チューナーのコマンドは既定で `kyf31-isdbt` で、`BANANUI_TV_TUNER` で変えられます。
