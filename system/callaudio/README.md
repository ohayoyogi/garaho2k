# kyf31-callaudio

KYF31 の VoLTE 用 hostless PCM を、ModemManager（既定）か wroomd の通話に合わせて開く常駐サービスです。
C / GLib・GIO / alsa-lib、ライセンスは GPL-3.0-or-later です。

```sh
meson setup build --prefix=/usr/local
meson compile -C build
meson test -C build --print-errorlogs
meson install -C build
```

ビルド依存は `build-essential meson ninja-build pkg-config libglib2.0-dev libasound2-dev dbus-daemon` です。
起動時に root で `kyf31-callaudio` を実行してください。システム D-Bus と音声デバイスを使います。
音声カードは `--card hw:0`、PCM は `--pcm hw:0,2` が既定値で、両方とも変更できます。
`--session-bus` はプライベートバスでの検証用です。サービス名の二重取得を拒否し、終了します。

## 通話状態

wroomd の実装では、発信開始は `outgoing` + `initializing`、相手の呼び出し中は
`outgoing` + `ringing`、接続済みは `active` です。これらの状態が 1 件でもあれば
音声経路を開きます。着信の `ringing` / `waiting` では開きません。`hold` だけになったら
閉じ、ほかに `active` があれば開いたままにします。`ending` / `unknown` では開きません。
オブジェクト削除と wroomd の消失も監視し、再起動後の既存通話も取得します。

ModemManager では、`active` の通話か、発信（`outgoing`）で `dialing` / `ringing-out` の通話が
1 件でもあれば音声経路を開きます。着信の呼び出し中や保留では開きません。
`terminated` の通話は ModemManager が残すので、数えません。

PCM は S16_LE、モノラル、8000 Hz で再生・録音の両方を開き、それぞれ設定・prepare して
start します。音声データの読み書きはしません。音声カードが消えた場合は通知を受けてカードとの接続を切断し、
音声が必要な通話が続く間だけ、1、2、4、8、16、30 秒（以後 30 秒）の間隔で再試行します。
独自の wake lock はありません。

## D-Bus API

システムバス上のサービス名・インターフェース名は `de.abscue.obp.CallAudio`、
オブジェクトパスは `/de/abscue/obp/CallAudio` です。付属ポリシーでは root のみ操作できます。

| メソッド | 引数 | 意味 |
| --- | --- | --- |
| `SetOutput` | `s` | `earpiece`（受話口）または `speaker`（スピーカー） |
| `SetMuted` | `b` | マイク消音。コーデックの TX1 Digital Volume を最小にする。上り音声ミキサーはつないだまま（切るとモデムが上り音声を送らず、約 15 秒でネットワークが通話を切る） |
| `SetVolume` | `u` | 0〜10。0 はデジタル音量 0、1〜10 は `84 - (10 - level) * 4` |

読み取り専用プロパティは `Output(s)` / `Muted(b)` / `Volume(u)` / `Active(b)` です。
`PropertiesChanged` を送信します。`Active` は PCM を開始できた時だけ真です。
起動時は受話口、消音なし、音量 10 です。通話オブジェクトがすべてなくなると受話口・
消音なしに戻ります。保留中と音声カード再接続中は出力・消音の指定を維持します。
音量は次の通話にも引き継ぎ、再起動時に 10 に戻ります。設定の適用に失敗した場合はメソッドからエラーを返し、指定値を保持して
音声経路の再接続時に再適用します。音量変更と消音だけの場合は出力をつなぎ直しません。

```sh
gdbus call --system --dest de.abscue.obp.CallAudio \
  --object-path /de/abscue/obp/CallAudio \
  --method de.abscue.obp.CallAudio.SetOutput speaker
```

## 音声設定の復元と制約

変更する 14 個のコーデック制御について、変更前に全チャンネルの生値を保存します。
終了時は両 PCM を閉じ、VoLTE の上り・下りミキサーを切り、保存値を復元します。
初期化の途中で失敗した場合も同じ後始末を行います。音楽用 `PRI_MI2S_RX Audio Mixer MultiMedia1`
には触れません。GPIO や initramfs の音声スクリプトも操作しません。

物理的に消えたカードへの復元はできません。その場合も全制御の復元を試みて記録し、
古いスナップショットを破棄します。再生成されたカードでは改めて設定を保存します。
通話中はこのサービスがコーデック経路を占有するため、別の音声設定ツールとの同時操作は
避けてください。SIGTERM / SIGINT による正常終了時は復元します。強制終了や停電時は復元できません。

テストは `dbus-run-session` のプライベートバス上に疑似 wroomd（または疑似 ModemManager）と疑似 ALSA を置き、
実際の音声カードとモデムを使用しません。
