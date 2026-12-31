bananui の設定アプリです（KYF31 で開発）。C、bananui2、GLib/GIO、Pango/Cairo を使います。

```
meson setup _build-suite --prefix=/usr/local   # at the top of bananui-utilities
ninja -C _build-suite
meson test -C _build-suite --print-errorlogs
ninja -C _build-suite install
```

「キー割り当て」では機種にあるキーの短押しと長押し（側面キーは短押しのみ）に、
ホーム、アプリ切替、マナーモード、録画の開始・停止、タッチパッド、「何もしない」、アプリの起動を
割り当てられます。メールとブラウザの割り当ては待受でのみ有効です。選択肢は今の値を選んだ状態で
開きます。`toast:` のように一覧にない値は、今の値として先頭に出します。

「画面とスリープ」では明るさ、表示サイズ、暗転・消灯・消灯後のスリープ時間、閉じたときの
スリープ時間を設定できます。時間は今の値を表示し、0 は「しない」とします。
暗転と消灯は無操作からの時間、スリープは消灯してからの時間です。
`shell.ini` の `[power] dim-after`、`blank-after`、`suspend-after-blank` はシェルが毎秒読み直します。
`suspend-on-close` は外側画面のサービスが読みます。

表示サイズはシステムの `shell.ini` の `[display] scale` に保存します。選択肢は 1.75 / 2 / 2.25 / 2.5 倍で、画面の再起動が必要と表示します。設定アプリは自動で
シェルを終了しません。端末では、起動スクリプトがこの設定をコンポジター（labwc）の出力へ渡します。

「モバイルデータ」では、データ通信のオン・オフ、APN の編集、機内モードの切り替えができ、
`wwan0` の状態とアドレスを表示します。APN は `/etc/default/wroomd` の `WROOMD_DEFAULT_APN` に保存し、
他の行をそのまま残して原子的に更新します。半角英数字・ドット・ハイフンの 100 文字以内です。
数字キーで文字を入力し、＃で入力モードを切り替えます。決定は、未確定文字があればその確定、確定後は入力終了です。入力終了後は左ソフトで保存、決定で再編集できます。
右ソフトで取り消しできます。クリアは編集中に 1 文字削除、700ms の長押しで文節削除、
入力終了後は取り消しです。空欄で保存すると既定 APN の指定を外します。
wroomd のときは、変更の反映に wroomd の再起動が必要です。ModemManager のときは、シェルの `[cellular] apn` が空なら、シェルがこの APN でつなぎます。シェルの `[cellular] apn` に個別指定が残っている場合や、
モデムのプロファイルに APN がある場合はそちらが優先されます。
通信と機内モードのスイッチは `shell.ini` の `[cellular] data` と `[radio] airplane` を使います。

「端末情報」はカーネル、起動からの時間、電池残量と電圧、`/` の空き容量を表示します。
電池は `power_supply` 以下の `type=Battery` を自動検出します。端末識別情報は表示しません。

検証時のパスは環境変数 `BANANUI_SYSTEM_SHELL_CONFIG`（既定 `/etc/bananui/shell.ini`）、
`BANANUI_WROOMD_CONFIG`（既定 `/etc/default/wroomd`）、`BANANUI_POWER_SUPPLY_DIR`
（既定 `/sys/class/power_supply`）で指定できます。待機時間などは `$XDG_CONFIG_HOME/bananui/shell.ini` があればそちらを優先します。


## 追加設定ページ（settings.d）

起動時に `$XDG_DATA_DIRS/bananui/settings.d/*.ini` をディレクトリ順、ファイル名順に読みます。`$XDG_DATA_DIRS` が未設定のときは GLib の既定値 `/usr/local/share:/usr/share` を使います。先に読み込んだページ ID が優先され、重複や不正なファイルは標準エラーに警告を出力して読み飛ばします。組み込みページの ID は `display`、`standby`、`volume`、`manner`、`keys`、`input`、`battery`、`wifi`、`cellular`、`info` です。

GKeyFile 形式です。`[page]` に必須の `id`、`title`、任意の `after`、`file`、`section`、`note` を指定します。`after` の参照先がなければ末尾に置きます。`file` には `/etc/bananui` 内のファイル名を指定します。同名のファイルが `~/.config/bananui` にある場合はそちらを使います。`shell.ini` と `home.ini` は環境変数による上書きも使います。

`[item:ID]` は記載順に表示し、必須の `label`、`type` を指定します。値を保存する項目では `key` と、ページまたは項目の `file`、`section` を指定します。任意の `default`、`message`（保存成功時）、`note`（選択画面）も指定できます。選択肢と数値には次を指定します。

- `choice`: `choices=値:表示;値:表示`。
- `toggle`: `true` / `false` を保存。
- `number`: 整数 `min`、`max`、正の `step`、任意の `unit`。
- `file`: `glob` にファイルのパターン。フルパスを保存し、ファイル名を表示。
- `launch`: `exec` をシェル構文で引数に分解し、シェルを介さず起動。
- `page`: `page` に同じファイル内のページ ID。

サブページは `[page:ID]` で追加し、`title` と `nested=true` を指定します。項目の `owner=ID` で所属ページを選びます（省略時は先頭ページ）。単一の `choice` / `file` / `number` 項目を持つサブページは、その選択肢を直接表示します。例えば `ui/flashlite/data/settings.d/flash.ini` を参照してください。ページファイルの変更は設定アプリの再起動後に反映されます。

無線 LAN のインターフェースは既定で `wlan0` です。環境変数 `BANANUI_WIFI_IFACE` で変更できます。

「音量」では全体、メディア、着信音・通知の音量を 0〜10 で変更し、ミュートを切り替えます。 音量を変更すると、操作が止まってから短い確認音が鳴ります（消音・ミュート中は鳴りません）。
`/etc/bananui/audio.ini` の `[volume]` に `master`（既定 5）、`media` と `ring`
（既定 10）、`muted`（`true` / `false`）を保存します。メディアは通常のアプリ音、
着信音・通知は着信音、SMS 音、アラーム音です。変更時は FIFO
`audio-request` にそれぞれ `volume N`、`media N`、`ring N`、
`mute 0|1` を改行付きで送ります。パスは検証用の環境変数
`BANANUI_AUDIO_CONFIG` と `BANANUI_AUDIO_REQUEST` で変更できます。
FIFO の基準ディレクトリは `BANANUI_SYS_DIR`、`/run/bananui-sys`（存在する場合）、`/run/bananui` の順で選びます。

確認音の再生には GSound が必要です（任意依存）。suite の Meson オプション `settings_sound_preview` は既定で `auto` です。
