# 現在地（GPS）

> ビルドとインストールのコマンドは `ui/apps/` で実行してください。

Bananui 向けの位置情報デーモン `bananui-locd` と、物理キー操作用アプリ `bananui-gps` です（MIT License）。既存のモデム設定（スタンドアロン）上で QRTR LOC サービスのみを利用し、ネットワーク支援設定の変更や QMUX デバイスへのアクセスは行いません。

## ビルドと起動

```sh
meson setup build
meson compile -C build -j 2
meson test -C build --print-errorlogs
meson install -C build
```

既定の prefix（`/usr/local`）へ実行ファイル 2 種、`.desktop` ファイル、システム D-Bus ポリシー（`/etc/dbus-1/system.d/de.abscue.obp.Location.conf`）をインストールします。システム D-Bus 準備後、root 権限で `bananui-locd` を起動します。

```sh
install -d -m 0755 /run/bananui-sys
BANANUI_SYS_DIR=/run/bananui-sys /usr/local/bin/bananui-locd
```

UI は `XDG_RUNTIME_DIR=/run/bananui /usr/local/bin/bananui-gps` で起動します。左ソフト・左右・決定で現在地 / 衛星一覧を切替、上下で衛星選択、右ソフトで終了、クリアで戻る/終了します。表示中はシェルの `keep-awake/bananui-gps-<pid>` を使用します（カーネル wake lock は取得しません）。

## D-Bus API

システムバス上のサービス名・インターフェースは `de.abscue.obp.Location`、オブジェクトパスは `/de/abscue/obp/Location` です（所有は `root`、呼び出しは `root` と `phone` を許可）。

- `Start()` / `Stop()` で呼び出し元のバス名ごとに参照カウントを管理し、総参照数が 0 になると GNSS を停止します（バス切断時は自動解放）。
- `PropertiesChanged` は最大 1 秒に 1 回へ集約して通知します（`Stop` によるモデム要求は即時処理）。

| プロパティ | 型・説明 |
|---|---|
| `Fix` | `s`: `none` / `2D` / `3D` |
| `Latitude`, `Longitude` | `d`: 度（未取得は `NaN`） |
| `Altitude` | `d`: 海抜高度 m（GGA） |
| `Speed`, `Course` | `d`: m/s、真北からの度（RMC） |
| `HDOP` | `d`: 水平精度低下率（測位誤差 m ではない） |
| `UTC` | `s`: ISO 8601 UTC（未取得は空文字） |
| `LastFixAge` | `d`: 最終有効位置からの経過秒数（未取得は `-1`） |
| `SatellitesInView`, `SatellitesUsed` | `u`: GSV の重複なし衛星数、GGA の使用数 |
| `Satellites` | `a(sudddb)`: 系統、PRN、仰角°、方位角°、信号強度、使用中 |
| `Active`, `Available`, `References`, `Status` | 稼働中、LOC 検出済み、総参照数、日本語状態文字列 |

- NMEA 文（GGA / RMC / GSA / GSV）のみを解析し、LOC バイナリ位置・衛星形式は使用しません。位置は 5 秒、衛星情報は 15 秒更新がないと無効化します。
- QRTR では `service=16 / version=2 / instance=0` を探索し、通知値 `2` と `4` の両方を受理します。`SIGTERM` / `SIGINT` 時は最大 8 秒間 GNSS 停止応答を待って終了します。

## 生 NMEA 出力（FIFO）

`location.nmea` は所有者のみ読み取り可能な FIFO です（基準ディレクトリ優先順: `BANANUI_SYS_DIR` → `/run/bananui-sys` → `/run/bananui`。`--nmea-fifo=PATH` で変更、空文字で無効化）。`$...*hh\r\n` 形式で出力し、読み手不在時や遅延時はブロックせず破棄します。FIFO 単独では参照カウントが増えないため、D-Bus クライアント（UI 等）の起動中に利用してください。

## テスト

`meson test -C build --print-errorlogs` は `socketpair(AF_UNIX, SOCK_DGRAM)` 上の疑似 LOC（`--session-bus --transport-fd=3`）と架空座標（35° / 135° 等）を使い、実機なしで全プロトコル動作を検証します。
