> ビルドとインストールのコマンドは `ui/apps/` で実行してください。TV は `-Dtv=enabled` を指定します。

# 現在地

bananui 向けの位置情報サービス `bananui-locd` と、キー操作専用の `bananui-gps` です。
既存のモデム設定（スタンドアロン）で QRTR LOC のみを利用します。
ネットワーク支援の設定変更やサーバーへの接続、QMUX デバイスへのアクセスはありません。

## ビルド・設置

```sh
meson setup build
meson compile -C build -j 2
meson test -C build --print-errorlogs
meson install -C build
```

既定の prefix は `/usr/local` です。実行ファイル 2 個、デスクトップファイル、
`/etc/dbus-1/system.d/de.abscue.obp.Location.conf` を設置します。
Meson によるインストールでは自動起動用ユニットや D-Bus activation は設置しません。Debian パッケージには systemd ユニットが含まれます。バスのポリシー反映後、起動スクリプトから root で次を起動してください。

```sh
install -d -m 0755 /run/bananui-sys
BANANUI_SYS_DIR=/run/bananui-sys /usr/local/bin/bananui-locd
```

UI は `XDG_RUNTIME_DIR=/run/bananui /usr/local/bin/bananui-gps` で起動します。
左ソフトキー・左右・決定で現在地／衛星一覧を切り替え、上下で衛星を選択します。
右ソフトキーで終了、クリアで一覧から現在地へ戻り、現在地では終了します。
開いている間だけシェルの `keep-awake/bananui-gps-<pid>` を使用します。
ウェイクロックは取得しません。

## D-Bus

システムバスのサービス名・インターフェースは `de.abscue.obp.Location`、
オブジェクトは `/de/abscue/obp/Location` です。サービスの所有は root に許可し、呼び出しは root と一般ユーザーの `phone` に許可します。

`Start()` は呼び出し元の一意なバス名に参照を 1 個追加します。
`Stop()` は同じ利用者の参照を 1 個減らします（0 個なら何もしません）。
バス切断でその利用者の全参照を解放します。`Start()` の返答は参照の受理を表し、
測位開始の完了は `Active` で確認します。全利用者の合計が 0 なら GNSS を停止します。
アプリはサービス再起動後に再度 `Start()` を呼び出します。

| プロパティ | 型・単位 |
|---|---|
| Fix | s: `none` / `2D` / `3D` |
| Latitude, Longitude | d: 度 |
| Altitude | d: 海抜高度 m（GGA） |
| Speed, Course | d: m/s、真北からの度（RMC） |
| HDOP | d: 水平精度の指標。測位誤差 m ではありません |
| UTC | s: 協定世界時、ISO 8601、未取得なら空 |
| LastFixAge | d: 最終有効位置からの秒数、未取得は -1 |
| SatellitesInView, SatellitesUsed | u: 完了した GSV の重複なし衛星数、GGA の使用数 |
| Satellites | a(sudddb): 系統、PRN、仰角°、方位角°、信号強度、使用中 |
| Active, Available | b: 開始応答済み、LOC サービス発見済み |
| References | u: 全利用者の参照数 |
| Status | s: 日本語の動作状況 |

未取得の数値は NaN です。衛星の信号強度の空欄は NaN、明示された 0 は 0 とします。
位置は 5 秒間更新がないと無効化し、衛星は 15 秒で破棄します。
GGA・RMC の有効位置と GSA の次元・使用衛星、GSV の各衛星を使用します。
未確認の LOC バイナリ位置情報・衛星情報は復号しません。
`PropertiesChanged` は変更をまとめて最大 1 秒に 1 回です。
`Stop` の参照解放とモデムへの要求は通知間隔を待たずに処理します。

QRTR は実行時にローカルノードの制御ポートで service 16 / version 2 / instance 0
を検索します。Linux の通知値 4 と実機試験で報告された値 2 の両方を受理します。
削除通知では再検索、ソケット障害では 3 秒後に再接続します。
QMI の応答待ちは 5 秒、失敗した操作の再試行は 3 秒後です。
開始応答が失われた場合も同じクライアントへ停止を要求し、不明な稼働状態を放置しません。
SIGTERM / SIGINT / デーモン自身のバス切断では停止応答を待ちます（上限 8 秒）。
応答がないまま終了した場合、GNSS が停止した保証はなく、その旨を標準エラーに記録します。

## 生の測位文

`location.nmea` は所有者だけが読める FIFO です。基準ディレクトリは
`BANANUI_SYS_DIR`、存在する場合は `/run/bananui-sys`、最後に `/run/bananui` の順です。
`--nmea-fifo=別のパス` または `--nmea-fifo=` で変更／無効化できます。
親ディレクトリは事前に作成してください。読み手が開くことや、満杯の FIFO が空くのを待ちません。
遅い読み手では文を落とします。複数の読み手には分配されるため、一つの読み手を想定します。
NMEA は `$...*hh\r\n` で流れます。gpsd などの NMEA 入力へ利用できます。
FIFO の利用自体は測位の参照を追加しないため、ツール利用中も D-Bus の参照が必要です。
例えば UI を開いたまま、FIFO の所有者が `cat /run/bananui-sys/location.nmea` で確認できます。
実測の位置をログへ保存する際は取扱いに注意してください。

## 実機なしの試験・撮影

```sh
meson test -C build --print-errorlogs

```

偽 LOC は `socketpair(AF_UNIX, SOCK_DGRAM)` を使います。
`--session-bus --transport-fd=3` が試験専用のデーモン起動オプションです。
各データグラムはリトルエンディアン u32 node、u32 port、実際の QRTR ペイロードです。
通信インターフェースは `src/transport.h` に分離しています。
試験は実パケットとの完全比較、複数利用者・入れ子の開始・過剰停止・切断、
開始途中での停止、モデム再告知、古い削除通知、測位文出力、通知間隔、
デーモン終了時の停止を確認します。
座標データは 35 度・135 度などの架空の値です。

ライセンスは MIT です。描画補助は同じツリーの `apps/messages/src/ui.h` に基づきます。
