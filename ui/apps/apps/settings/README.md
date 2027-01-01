# 設定アプリ（`bananui-settings`）

> ビルド・テスト・インストールのコマンドは `ui/apps/` で実行してください。

Bananui 用のシステム設定アプリケーションです（C、`bananui2`、GLib/GIO、Pango/Cairo）。

## ビルド

```sh
meson setup _build-suite --prefix=/usr/local
ninja -C _build-suite
meson test -C _build-suite --print-errorlogs
ninja -C _build-suite install
```

音量変更時の確認音再生には任意依存として GSound を使用します（Meson オプション `settings_sound_preview`、既定 `auto`）。

## 主な設定ページ

- **キー割り当て**: 端末が持つキーの短押し・長押し（サイドキーは短押しのみ）へホーム、アプリ切替、マナーモード、録画、タッチパッド、何もしない、アプリ起動を割り当てます。メール / ブラウザキーは待ち受け時のみ有効です。
- **画面とスリープ**: 明るさ、表示倍率（`shell.ini` `[display] scale`: `1.75` / `2` / `2.25` / `2.5`、反映にはシェル再起動が必要）、暗転・消灯・消灯後スリープ（`shell.ini` `[power]`、`0` で無効）、閉じたときのスリープ（`suspend-on-close`）を設定します。
- **音量**: 全体（`master`、既定 5）、メディア（`media`、既定 10）、着信音・通知（`ring`、既定 10）、ミュートを `/etc/bananui/audio.ini` へ保存し、`audio-request` FIFO へ通知します。
- **無線 LAN**: 既定インターフェース `wlan0`（`BANANUI_WIFI_IFACE` で変更可）を `bananui-sysd` 経由でスキャン・接続・削除します。
- **モバイルデータ**: データ通信・機内モード（`shell.ini`）の切替、`wwan0` の状態表示、および既定 APN（`/etc/default/bananui-modem` の `BANANUI_DEFAULT_APN`、半角英数字・ドット・ハイフン 100 文字以内）の編集を行います。`/etc/default/bananui-modem` がない場合は、0.1.1 以前の設定（`/etc/default/wroomd` の `WROOMD_DEFAULT_APN`）、出荷時の既定値（`/usr/local/share/bananui/modem.default`）の順に参照します。
- **端末情報**: カーネル、稼働時間、電池残量・電圧、`/` 空き容量を表示します（端末識別情報は表示しません）。

### 検証用環境変数

`BANANUI_SYSTEM_SHELL_CONFIG`（既定 `/etc/bananui/shell.ini`）、`BANANUI_MODEM_CONFIG`（`/etc/default/bananui-modem`）、`BANANUI_POWER_SUPPLY_DIR`（`/sys/class/power_supply`）、`BANANUI_AUDIO_CONFIG`（`/etc/bananui/audio.ini`）、`BANANUI_AUDIO_REQUEST`、`BANANUI_SYS_DIR` でパスを差し替えられます。

## 追加設定ページ（`settings.d`）

起動時に `$XDG_DATA_DIRS/bananui/settings.d/*.ini`（未設定時は `/usr/local/share:/usr/share`）を順に読み込み、外部パッケージから設定ページを追加できます（組み込みページ ID: `display`、`standby`、`volume`、`manner`、`keys`、`input`、`battery`、`wifi`、`cellular`、`info`）。

- GKeyFile 形式で `[page]`（必須: `id`、`title`、任意: `after`、`file`、`section`、`note`）と `[item:ID]`（必須: `label`、`type`）を記述します。
- 対応する `type`: `choice`（`choices=値:表示;...`）、`toggle`、`number`（`min` / `max` / `step` / `unit`）、`file`（`glob`）、`launch`（`exec`）、`page`。
- サブページは `[page:ID]`（`nested=true`）と項目の `owner=ID` で構成します。実装例は `ui/flashlite/data/settings.d/flash.ini` を参照してください。変更はアプリ再起動後に反映されます。
