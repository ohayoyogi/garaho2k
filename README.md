# KYF31 mainline: 端末側スクリプトと道具

京セラ KYF31（MSM8909）で mainline Linux と bananui を動かすための、initramfs のスクリプトと端末用の小さな道具です。カーネルは別のリポジトリ（`linux` の `kyf31-public` ブランチ）にあります。

- `initramfs/`: init と常駐スクリプト（WiFi、ssh、UI、アプリとハードウェアの橋渡し、システム rootfs の選択）
- `mk-initramfs.sh`, `mk-boot.sh`: initramfs と起動イメージを作る
- `kyf31-modem.sh`, `kyf31-audio.sh`: モデム（QDSP6 の音声を含む）の起動と音声の経路・音量
- `kyf31-pixshot.sh`, `tools/kyf31-pixcam.c`: VFE32 の PIX 経路で 3A をかけて撮影する（色の調整表は別ファイルで、ここには含めない）
- `feedback/`: feedbackd（振動・LED・通知音）の KYF31 用パッチとテーマ、udev 規則、音を混ぜる ALSA 設定（`sound/asound.conf`）。`feedback/DESIGN.md` を参照
- `standalone/out/`: 端末へ入れるスクリプト（/cache の起動設定、UI 一式、充電の監視試験）

端末のアドレスは環境変数 `PHONE_WIFI_ADDR`、またはこのリポジトリに含めない `standalone/out/phone-addr` から読みます。
