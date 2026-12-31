<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Keypad Browser（キーパッドブラウザ）

テンキーと十字キーしかない携帯電話（ガラケー、折りたたみ携帯）のための
ウェブブラウザです。WebKitGTK 6.0 と GTK 4 で作られていて、Wayland で
動く Linux なら端末を問いません。開発用に普通のデスクトップでも動きます。

[English README](README.md)

## できること

- **リンクモード**（既定）: 上下キーで、リンクや入力欄を読む順に移動します。
  次のリンクが遠いときは代わりにページがスクロールするので、リンクのない
  文章も読めます。左右キーは、同じ行のリンクへの移動、横に広いページの
  横スクロール、隣の段組への移動に使います。
- **ポインタモード**（`*` キー、メニューからも可）: 十字キーで動かす仮想
  カーソルです。タッチパッドのない端末向けで、押し続けると加速し、画面の端
  ではページがスクロールします。タッチパッド・タッチセンサー・マウスは
  どちらのモードでも常に使え、仮想カーソルもその位置に追従します。
- 数字キーのショートカット（設定ファイルで変更できます）。
- 画面下のソフトキー表示に、左・中央・右キーで今できることを示します。
  端末のシェルがソフトキー表示に対応している場合（`bananui-softkeys` ソケット、`src/kb-softkeys.h` 参照）は、下段の 2 キーも含めてそちらに表示します。
- 文字入力は GTK 標準のインプットメソッド（Wayland text-input-v3）を
  使うので、システムの IME（日本語入力）がそのまま使えます。入力欄は
  まず枠で示され、決定キーを押して初めて入力状態になるので、フォームの上を
  移動するだけで IME が起動することはありません。
- `<select>` の選択肢は全画面のリストで選べます。JavaScript の
  `alert`・`confirm`・`prompt` もキーで操作できます。
- スマートフォン向けのユーザーエージェントと幅 320 CSS ピクセルの
  ビューポートで、サイトのモバイル版が表示されます。拡大・縮小（1/3 キー）はページを折り返し直すので、文字を読みやすいサイズに調整できます。
- ブックマーク、履歴（テキストファイル）、XDG のダウンロードディレクトリへの
  ダウンロード、スタートページとエラーページ、分かりやすい証明書エラー表示。
- タブ（既定で 8 つまで）。ページを保持するのは表示中のタブだけで、他の
  タブは戻る/進むの履歴だけを覚えていて、切り替えたときに読み込み直します。
  そのため、タブを増やしてもメモリはほとんど増えません。
- 省メモリ: Web プロセスは 1 つ（メモリ上限つき）、キャッシュモデルは「document viewer」。画像や JavaScript はメニューからオフに
  できます。
- 英語と日本語の表示。

## キー操作

| キー | リンクモード | ポインタモード |
|---|---|---|
| 上 / 下 | 前 / 次のリンクや入力欄 | カーソル移動 |
| 左 / 右 | 同じ行のリンク、横スクロール、隣の段組 | カーソル移動 |
| 決定（Enter） | リンクを開く、入力欄に入力、リストから選ぶ | クリック |
| 左ソフトキー（F1 / XF86KbdLcdMenu1） | メニュー | メニュー |
| 右ソフトキー（F2 / XF86KbdLcdMenu2） | 戻る | 戻る |
| 下段ソフトキー（F3 / F4） | 前 / 次の画面 | |
| クリア（BackSpace） | 戻る（入力欄では文字を消す） | 戻る |
| 1 / 3 | 縮小 / 拡大 | |
| 2 / 8 | 前 / 次の画面 | |
| 4 / 6 | 戻る / 進む | |
| 5 | アドレス・検索 | |
| 7 / 9 | ページの先頭 / 末尾 | |
| 0 | ブックマーク | |
| * | リンクモードとポインタモードの切り替え | |
| # | 再読み込み（読み込み中は中止） | |

入力欄の中では、キー操作が入力欄で処理されます。数字キーで文字を入力し、
BackSpace で消します。右ソフトキー（「完了」）で入力欄から出ます。1 行の
入力欄なら上下キーでも出られます。

履歴の最初のページで「戻る」を押すとタブを閉じます。タブが 1 つだけの
ときは、もう一度「戻る」を押すと終了します。

デスクトップでは次のキーも使えます: Ctrl+L（アドレス）、Ctrl+T（新しいタブ）、
Ctrl+W（タブを閉じる）、Ctrl+Tab（次のタブ）、Ctrl+D（ブックマークに追加）、
Ctrl+H（履歴）、Ctrl+B（ブックマーク）、Ctrl+R/F5（再読み込み）、Alt+←/→
（戻る/進む）、Ctrl+Q（終了）。Escape は右ソフトキー、Menu キーは左ソフトキーです。

## 設定

設定は次の順に読み込まれ、後のものが前のものを上書きします。

1. 組み込みの既定値
2. `$XDG_CONFIG_DIRS` の各ディレクトリの `keypad-browser/config.ini`
   （端末やディストリビューションの既定値）
3. `~/.config/keypad-browser/config.ini`
4. `--config ファイル` で指定したファイル

すべての設定項目と既定値、説明は
[`data/config.ini.example`](data/config.ini.example) にあります。キーの割り当ては
`[keys]` グループに `操作=キー;キー` の形で書きます。たとえばソフトキーが F3/F4 を送る端末で、5 に「次の画面」を割り当てるには:

```ini
[keys]
soft-left=F3
soft-right=F4
page-down=5
address=asterisk
```

キー名は GDK/xkbcommon のキーシンボル名（`Return`、`F1`、`asterisk`、
`numbersign`、`KP_5`、`XF86Back` など）、`*` のような 1 文字、または
`<Control>l` のような修飾キーつきの名前です。キー名は `wev` や `xkbcli interactive-wayland` を起動してキーを押すと分かります。

操作の名前: `up`、`down`、`left`、`right`、`select`、`soft-left`、
`soft-right`、`back`、`menu`、`go-back`、`go-forward`、`reload`、
`address`、`bookmarks`、`history`、`page-up`、`page-down`、`top`、
`bottom`、`zoom-in`、`zoom-out`、`zoom-reset`、`pointer-toggle`、`tabs`、
`new-tab`、`next-tab`、`close-tab`、`add-bookmark`、`images-toggle`、
`quit`。

ファイルの場所:

| 内容 | 場所 |
|---|---|
| ブックマーク | `~/.local/share/keypad-browser/bookmarks.tsv` |
| 履歴 | `~/.local/share/keypad-browser/history.tsv` |
| Cookie、サイトのデータ | `~/.local/share/keypad-browser/` |
| キャッシュ | `~/.cache/keypad-browser/` |
| 拡大率、画像・JavaScript の設定 | `~/.local/state/keypad-browser/state.ini` |
| ダウンロード | `$XDG_DOWNLOAD_DIR`（なければ `~/Downloads`） |

ブックマークと履歴のファイルは 1 行に 1 件、`時刻<TAB>URL<TAB>タイトル` の
形式で、古いものが先です。ブラウザを起動していないときなら、テキスト
エディタで編集できます。

## GPU が使えない端末

設定ファイルに次のように書きます。

```ini
[rendering]
software-rendering=true
```

こうすると GPU デバイスを一切開きません。GTK は cairo で描画し、WebKit が使う
EGL は Mesa の llvmpipe（CPU）で動き、ページの画像は共有メモリで受け渡し
します。`hardware-acceleration=true` はそのままにしてください。WebKit の
合成処理も CPU で動き、Cortex-A7 4 コアの端末では、オフにした場合に比べて
最初の表示までの時間が約半分、スクロールは数倍滑らかでした。

ここで設定される環境変数は、どれも起動時に指定して上書きできます（`src/main.c` の `force_software_rendering()` を参照）。

### chroot 内でのサンドボックス

WebKitGTK はページを bubblewrap のサンドボックスで動かします。ルートが
マウントポイントでない chroot の中では、bubblewrap が
`Failed to make / slave: Invalid argument` で失敗します。その場合は、
`/` をバインドマウントした専用のマウント名前空間でブラウザを起動します
（root で実行）。

```sh
mkdir -p /run/kb-root
unshare -m --propagation unchanged sh -c \
  'mount --rbind / /run/kb-root && cd /run/kb-root && exec chroot . keypad-browser'
```

## ビルド

必要なもの: meson、C コンパイラ、GTK 4.12 以上、WebKitGTK 6.0（2.44 以上）、
gettext。Debian/Ubuntu では:

```sh
sudo apt install meson gcc gettext libgtk-4-dev libwebkitgtk-6.0-dev
meson setup _build
ninja -C _build
./_build/src/keypad-browser --size 240x320 https://example.org/
```

`meson install -C _build` で、本体、翻訳、desktop ファイル、設定例が
インストールされます。

## テスト

```sh
meson test -C _build                 # 単体テスト
meson test -C _build --suite slow    # スモークテストも（weston が必要）
```

- `test-keymap`: キー名の解釈、既定の割り当て、設定ファイル、入力した文字が URL になるか検索になるかの判定。
- `test-store`: ブックマーク・履歴ファイル。
- `test-linkorder`: `data/nav.js` の読む順の並べ方と上下左右の移動判断を、DOM なしで JavaScriptCore 上で実行します。
- `smoke-test.sh`: ヘッドレスの weston の中で `tests/data/nav-test.html` を
  開き、`--run-actions` でキーを押して、そのたびにフォーカスのある要素を
  確かめます。`KB_SMOKE_DISPLAY=1` を付けると、weston の代わりに今の
  Wayland ディスプレイを使います（携帯電話の実機など）。

テスト用のオプションは手動でも使えます。

```sh
keypad-browser --new-instance --print-timing --print-focus \
  --run-actions=down,down,select,wait,go-back,open:example.com https://example.org/
```

操作の名前は `[keys]` グループのものと、`wait`（1 回分何もしない）、
`open:URL` です。

## 仕組み

- `src/kb-window.c` — ウィンドウ: タイトルバー、ページ表示、ソフトキー表示、
  メニューなどのリスト、アドレス入力、タブ、ダウンロード、ダイアログ、
  キー処理。
- `data/nav.js` — 分離されたスクリプトワールドで各ページに挿入されます
  （ページのスクリプトからは見えません）。リンクや入力欄を探して並べ、
  枠を動かし、スクロールし、入力欄にフォーカスが入ったことを知らせます。
- `src/kb-keymap.c`、`src/kb-config.c`、`src/kb-store.c` — キーの割り当て、
  設定、ブックマーク・履歴ファイル（WebKit に依存せず、単体テストあり）。
- `src/kb-pages.c` — スタートページ（`keypad:start`）とエラーページ。

ビューポートは WebKit のページ拡大で再現しています。拡大率は
`ウィンドウの幅 / viewport-width × 利用者の拡大率` なので、幅 192 ピクセルの
ウィンドウでもページは幅 320 CSS ピクセルで組まれます。

## 制限

- ポインタモードでのクリックやリンクのクリックは、合成した DOM イベントです。利用者の
  操作であることが必要なページ（一部のポップアップ、ファイル選択、
  動画の全画面表示）は反応しないことがあります。
- リンクモードでは `<iframe>` の中のリンクに移動できません。ポインタモードを
  使ってください。
- `<iframe>` の中の入力欄では、上下キーで入力欄から出られないことがあります。
  先に右ソフトキー（完了）を押してください。
- 複数選択の `<select multiple>` は、決定キー 1 回で 1 つの選択肢を
  切り替えます。
- 起動中にもう一度起動すると、今のウィンドウが前面に出るだけで、コマンドラインで指定した URL は開きません。

## ライセンス

GPL-3.0-or-later。[LICENSE](LICENSE) を参照してください。すべての
ソースファイルに SPDX ヘッダがあります。

メニューの「サイト別UA」から、表示中のホストごとに標準または
au・docomo・SoftBank の携帯電話向け設定を選べます。「標準」を選ぶと
保存済みの設定を削除します。端末 ID や契約者 ID は追加しません。
