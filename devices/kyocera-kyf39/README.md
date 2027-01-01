# 京セラ GRATINA (KYF39)

KYF39 向けの機種固有設定を収録しています。KYF31 との共通設定は [`../common/`](../common/README.md) にあります。

## KYF31 とのハードウェア差分

| 項目 | KYF31 (GRATINA 4G) | KYF39 (GRATINA) |
|---|---|---|
| SoC / PMIC | Qualcomm MSM8909 / PM8916 | Qualcomm MSM8909 / PM8916 |
| メイン画面 | FWVGA (480×854、`jdi`) | FWVGA (480×854、`jdi` / `djn1` / `djn2`) |
| サブ画面 | 0.9 インチ モノクロ有機 EL (`LD7032`) | 0.9 インチ モノクロ有機 EL (`LD7032`) |
| 充電 IC / USB | SMB1357 / microUSB | SMB358 / USB Type-C |
| キーパッド | 6×8 マトリクス（F1〜F4 + ワンタッチ F5〜F7） | 6×8 マトリクス（F1〜F4、F5〜F7 なし） |
| 周辺機能 | ワンセグ (FC8180)、赤外線、キー面タッチパッド | NFC、地磁気センサ（ワンセグ・赤外線・キー面タッチパッドなし） |
| カメラ | OV8858（Sunny Q8V19W） | OV8856（電源・ピン・2 レーン・BU64243 フォーカスは共通、I2C バスのみ相違） |
| GPT (p1〜p18) | `boot`=p10、`cache`=p17、`userdata`=p18 | 同一 LBA（`boot`=p10、`cache`=p17、`userdata`=p18） |
| ブートローダー署名 | AVB1 (`avb1_sign.py`) | AVB1 (`avb1_sign.py`、同一鍵) |

## KYF31 と共通の仕組み

以下の機能は機種名のハードコードではなく、Device Tree や sysfs の属性によって自動判別されます。

- **電池・充電**: サブ画面、設定アプリ、`kyf31-sleep-cycle` は `power_supply` の `type`（`Battery` / `USB` / `Mains`）で検出するため、KYF31 の `smb1357` と KYF39 の `smb347-usb` の双方で共通動作します。
- **充電 LED**: `rgb:indicator` のトリガのうち `*-charging-orange-full-green`（USB 充電器優先）を自動選択します。
- **WCNSS 較正データ**: `/system/etc/firmware/wlan/prima` が使えない場合は `/system/etc/wifi` から取得します。
- **機種名・ホスト名・プロファイル**: DT の `kyocera,<機種>` からホスト名、USB 製品名、MTP ストレージ名、写真ファイル名、Flash Lite の機種名を決定します。キー配列と搭載部品（`[parts]` の `tv=false`、`touchpad=false`）は `ui/libbananui/data/devices/kyocera,kyf39.ini` で定義しています。
- **カメラ**: アプリとブリッジ（`kyf31-appbridge`）は共通で、センサ・Bayer 配列・解像度・色調整を本ディレクトリの `camera.conf` に記述します（`kyf31-camera-profile` が自動選択）。

## 外部リポジトリ参照と DT の主な差分（`versions.lock`）

- **Linux カーネル / DTS**: `LINUX_KYF39_BRANCH` = `kyf39`（`qcom-msm8909-kyocera-kyf39.dts`）
  - `&pm8916_l17`: PM8916 PLDO の 12.5 mV 刻みに合わせ `3037500` uV を指定（`3040000` では `-EINVAL` となるため）。
  - **SMB358（`summit,keep-config`）**: 充電設定はブートローダーの初期値（4.2 V / 450 mA）を維持し、ドライバは充電許可と温度管理のみを担当します（`CONFIG_CHARGER_SMB347=y`、`CONFIG_GENERIC_ADC_THERMAL=y`）。
  - **LV5216（`sanyo,rgb-led-on-vled`）**: 通知 LED に昇圧電源（VLED）を有効化します。
  - **カメラ（OV8856 / BU64243）**: `blsp_i2c1` 上に OV8856（`0x10`）と BU64243（`0x0c`）を配置し、MCLK 24 MHz・`link-frequencies` 360 MHz（全画素 3280×2464 / 15 fps）で動作させます（720 MHz モードでは VFE の画素レート上限 266.67 MHz を超過するため 360 MHz を使用。`CONFIG_VIDEO_OV8856=y`）。
- **ブートローダー（lk2nd）**: `LK2ND_KYF39_BRANCH` = `kyf39`（手順は [ブートローダー（lk2nd）の準備と復元](../../docs/guides/bootloader-msm8909.md) を参照）

## ビルドコマンド

```sh
# 一括ビルド（KYF31 とは別ワークスペースを使用）
DEVICE=kyf39 G2K_WORKSPACE=/path/to/workspace-kyf39 scripts/build-all.sh

# コンポーネント別ビルド
make rootfs DEVICE=kyf39
make kernel DEVICE=kyf39
make rootfs-init KBUILD=$PWD/boot/build-kyf39
make initramfs KBUILD=$PWD/boot/build-kyf39
make cache-payload DEVICE=kyf39    # boot/out/extlinux-kyf39.tar.gz（kyf31.nocell 付き）
make lk2nd DEVICE=kyf39            # boot/out/lk2nd-kyf39/lk2nd-kyf39-signed.img
make device-config DEVICE=kyf39    # KYF39 用 shell.ini を収録した kyf31-config
```

## SIM なし運用（`kyf31.nocell`）

KYF39 向けの `/cache` 起動設定には既定で `kyf31.nocell` が付与されます。QDSP6 音声と Wi-Fi のためにモデムファームウェアは起動しますが、無線は低電力状態のまま維持し、ModemManager・`bananui-mm-net`・wroomd は起動しません（モデムバックエンドは `none`）。モデムポートは割り当てられるため、スリープ時に SoC は RPM `vmin` まで省電力化されます。

## 充電とスリープの動作

- 電池温度が 12〜42 ℃ の範囲でのみ充電を行います。スリープ中も充電を継続し、USB ケーブル接続中は 60 秒ごとに起床して温度を監視します。
- スリープ中にケーブルを接続すると充電 IC の STAT（GPIO 58）割り込みで起床します。
- 電源状態は `smb347-usb`（`type=USB`）および `pm8916-bms-vm`（`type=Battery`）から取得できます。
