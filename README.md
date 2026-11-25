# bananui-emu-modem

エミュレーター用の wroomd 互換モデムです。GLib/GDBus の C 実装です。python3-gi を必要とせず、実機用モデムや通信機器にはアクセスしません。

## ビルドと起動

```sh
meson setup _build
meson compile -C _build
meson test -C _build --print-errorlogs
meson install -C _build
```

エミュレーターはプライベート D-Bus を起動し、`DBUS_SYSTEM_BUS_ADDRESS` と `DBUS_SESSION_BUS_ADDRESS` の両方をそのアドレスに設定した上で、シェルや SMS・通話履歴デーモンの前に `bananui-emu-modem` を起動してください。実際のシステムバスには接続しないでください。名前が既に所有されている場合は終了します。

別の端末からも同じ `DBUS_SYSTEM_BUS_ADDRESS` を設定し、次のように操作します。

```sh
bananui-emu-modem-ctl sms 090-0000-0001 'テストメッセージ'
bananui-emu-modem-ctl call 090-0000-0001
bananui-emu-modem-ctl hangup
bananui-emu-modem-ctl signal 3
bananui-emu-modem-ctl roam on
bananui-emu-modem-ctl sim absent
bananui-emu-modem-ctl sim present
bananui-emu-modem-ctl data on
```

SMS の送受信は `${XDG_STATE_HOME:-$HOME/.local/state}/bananui-emu-modem/messages.log` に追記し、D-Bus で通知します。個人情報を含む場合はこのファイルに注意してください。保存失敗時は通知しません。

## 対応範囲

| インターフェース | 対応内容 |
|---|---|
| ObjectManager | スロット、ネットワーク、動的な通話の追加・削除 |
| Wroomd | Version |
| Slot | SIM、登録、電波、ローミングのプロパティ、Activate、Deactivate、Dial、SetPowerSave、SetRadioPower、SendMessage と SMS シグナル |
| Network | APN、IPv4/IPv6 状態と設定、Start、StartWithApn、Stop |
| Call | Number、Direction、State、Accept、Hangup |
| Emulator | Execute（制御コマンド専用） |

データ通信は状態のみで IP アドレスやトラフィックはありません。通話は一件だけで、発信は直ちに応答済みになります。PIN の Unlock/Unblock、実際の SMS 分割・配送、無線や電力制御、再起動をまたぐモデム状態、複数 SIM や複数通話は模擬しません。SMS ログは wroomd の JSONL 形式ではありません。通知を見逃したクライアントへの再送もありません。

スクリーンショット試験は `SHOT_RUNTIME_DIR=/tmp/xdg-mockmodem tests/shot.sh "$PWD/_build/bananui-emu-modem" "$PWD/bananui-emu-modem-ctl" /work/bananui-src/shots/mock-modem` で実行できます。
