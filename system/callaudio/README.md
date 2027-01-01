# kyf31-callaudio

KYF31 の VoLTE 用 hostless PCM を、ModemManager（既定）または wroomd の通話状態に合わせて開閉する常駐デーモンです。C / GLib・GIO / alsa-lib で実装されており、ライセンスは GPL-3.0-or-later です。

## ビルドと起動

ビルド依存: `build-essential`、`meson`、`ninja-build`、`pkg-config`、`libglib2.0-dev`、`libasound2-dev`、`dbus-daemon`

```sh
meson setup build --prefix=/usr/local
meson compile -C build
meson test -C build --print-errorlogs
meson install -C build
```

システム D-Bus と音声デバイスを操作するため、起動時に root 権限で `kyf31-callaudio` を実行します。

- `--card`: 音声カード（既定: `hw:0`）
- `--pcm`: VoLTE 用 hostless PCM（既定: `hw:0,2`）
- `--session-bus`: プライベートバスでのテスト用（サービス名の二重取得時は終了）

## 通話状態の判定と PCM 制御

- **ModemManager**: `active`、または発信（`outgoing`）で `dialing` / `ringing-out` の通話が 1 件以上ある間、音声経路を開きます。着信呼び出し中・保留・`terminated` では開きません。
- **wroomd**: `outgoing` + `initializing`、`outgoing` + `ringing`、または `active` の通話が 1 件以上ある間、音声経路を開きます。着信の `ringing` / `waiting`、`hold` のみ、`ending` / `unknown` では開きません。
- PCM は `S16_LE`・モノラル・8000 Hz で再生・録音の両方を開いて `prepare` / `start` します（音声データの読み書きは行いません）。
- 音声カードが消失した場合は切断し、通話継続中のみ 1・2・4・8・16・30 秒（以後 30 秒間隔）で再接続を試みます。独自の wake lock は取得しません。

## D-Bus API

システムバス上のサービス名・インターフェース名は `de.abscue.obp.CallAudio`、オブジェクトパスは `/de/abscue/obp/CallAudio` です（付属ポリシーでは root のみ操作可能）。

| メソッド | 引数 | 説明 |
|---|---|---|
| `SetOutput` | `s` | `earpiece`（受話口）または `speaker`（スピーカー） |
| `SetMuted` | `b` | マイク消音。コーデックの `TX1 Digital Volume` を最小化（上り音声ミキサーを切断すると約 15 秒でネットワーク側から切断されるためミキサーは維持） |
| `SetVolume` | `u` | `0`〜`10`。`0` はデジタル音量 `0`、`1`〜`10` は `84 - (10 - level) * 4` |

読み取り専用プロパティは `Output(s)`、`Muted(b)`、`Volume(u)`、`Active(b)`（PCM 開始中のみ `true`）で、`PropertiesChanged` を通知します。

- 初期状態は受話口・消音なし・音量 10 です。通話がすべて終了すると受話口・消音なしへ戻ります（音量は次回通話へ引き継ぎ）。
- 音量変更・消音変更時は出力経路を再接続しません。適用失敗時はエラーを返し、再接続時に保持値を再適用します。

```sh
gdbus call --system --dest de.abscue.obp.CallAudio \
  --object-path /de/abscue/obp/CallAudio \
  --method de.abscue.obp.CallAudio.SetOutput speaker
```

## 音声設定の復元と注意事項

- 変更する 14 個のコーデック制御について変更前の生値を保存し、終了時（`SIGTERM` / `SIGINT`）および初期化失敗時に両 PCM のクローズ、VoLTE ミキサーの切断、保存値の復元を行います（強制終了や電源断時は復元されません）。
- 音楽再生用の `PRI_MI2S_RX Audio Mixer MultiMedia1`、GPIO、initramfs 音声スクリプトには触れません。
- 通話中は本デーモンがコーデック経路を占有するため、他の音声設定ツールとの同時操作は避けてください。
- 単体テストは `dbus-run-session` 上に疑似モデムと疑似 ALSA を立てて実行し、実機デバイスにはアクセスしません。
