# ワンセグテレビ（`bananui-tv`）

> ビルドとインストールのコマンドは `ui/apps/` で実行してください。TV を有効にするには `-Dtv=enabled` を指定します。

KYF31 のワンセグ（ISDB-T）を視聴する Bananui アプリケーションです。受信は `kyf31-isdbt`（FC8180 チューナーから TS を標準出力へ出力）に委譲し、FFmpeg（`libavformat` / `libavcodec`）で H.264 映像と AAC 音声をデコードして音声クロック同期で再生します。一般ユーザーセッションでは、環境変数 `BANANUI_TV_TUNER` でテスト用受信プログラムを指定した場合に起動できます。

## キー操作

| 画面 | キー | 動作 |
|---|---|---|
| テレビ | 上 / 下 | 次 / 前のチャンネル（0.6 秒後に選局） |
| テレビ | 左 / 右 | 音量調整（設定アプリと同じ `audio.ini` / 音声ブリッジを使用） |
| テレビ | `1`〜`9` | チャンネル一覧の N 番目の局を選局 |
| テレビ | 決定 | 局名表示の切替（一覧未作成時はスキャン開始） |
| テレビ | 右ソフト | チャンネル一覧を開く |
| 一覧 | 決定 / 右ソフト | 選んだ局を視聴 / 再スキャン |
| 共通 | クリア / 終話 | 前の画面へ戻る / 終了 |

初回起動時は `kyf31-isdbt -S -n` で 13〜62 ch をスキャンし、結果を `$XDG_DATA_HOME/bananui-tv/channels`（最終視聴局は同ディレクトリの `last`）へ保存します。再生中は `$XDG_RUNTIME_DIR/keep-awake/bananui-tv` に PID を書き出し、画面の自動消灯を抑止します。

## 環境変数

- `BANANUI_TV_TUNER`（旧名 `KYF31_ISDBT`）: 受信コマンド（既定: PATH 上の `kyf31-isdbt`）
- `BANANUI_AUDIO_CONFIG`: 音量設定ファイル（既定: `/etc/bananui/audio.ini`）
- `BANANUI_AUDIO_REQUEST`: 音声ブリッジ FIFO（既定の基準ディレクトリ優先順: `BANANUI_SYS_DIR` → `/run/bananui-sys` → `/run/bananui`）
- `BANANUI_TV_DEBUG`（旧名 `KYF31_TV_DEBUG`）: 5 秒ごとのデコード統計・ALSA xrun・FFmpeg 警告を標準エラーへ出力

## ビルドと依存

依存: `bananui2`、`gio-unix-2.0`、`pangocairo`、`libavformat`、`libavcodec`、`libavutil`、`libswscale`、`libswresample`、`alsa`。

```sh
meson setup _build --prefix=/usr/local -Dtv=enabled
ninja -C _build
meson test -C _build
```

## ライセンス

MIT License（[`COPYING.md`](COPYING.md)）。
