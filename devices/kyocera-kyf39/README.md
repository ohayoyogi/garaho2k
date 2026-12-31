# Kyocera GRATINA (KYF39)

MSM8909 世代の後継ガラホ向けターゲット定義ディレクトリです。

## KYF31 との主なハードウェア差分

| 項目 | KYF31 (GRATINA 4G) | KYF39 (GRATINA) |
|---|---|---|
| SoC / PMIC | Qualcomm MSM8909 / PM8916 | Qualcomm MSM8909 / PM8916 |
| メイン画面 | FWVGA (480×854, `jdi`) | FWVGA (480×854, `jdi` / `djn1` / `djn2`) |
| サブ画面 | 0.9 インチ モノクロ有機 EL (`LD7032`) | 0.9 インチ モノクロ有機 EL (`LD7032`) |
| 充電 IC / USB | SMB1357 / microUSB | SMB358 / USB Type-C |
| キーパッド | 6×8 マトリクス（F1〜F4 + ワンタッチ F5〜F7） | 6×8 マトリクス（F1〜F4、F5〜F7 キーなし） |
| 周辺機能 | ワンセグ (FC8180)・赤外線搭載 | NFC・地磁気センサ搭載、ワンセグ・赤外線なし |
| カメラ | Sunny Q8V19W（OV8858） | Sunny（OV8856）。電源、ピン、2 レーン、フォーカス（BU64243）は KYF31 と同じで、I2C のバスだけ違う |
| GPT (p1〜p18) | `boot`=p10, `cache`=p17, `userdata`=p18 | 同一 LBA (`boot`=p10, `cache`=p17, `userdata`=p18) |
| ブートローダ署名 | AVB1 (`avb1_sign.py`) | AVB1 (`avb1_sign.py` 同一鍵) |

## KYF31 と共通のコード

機種名ではなく、機能や種類で見分けている部分です。KYF39 のために分岐を足す必要はありません。

- 電池と充電器：サブ画面の時計、設定アプリ、`kyf31-sleep-cycle` は `power_supply` の `type`（Battery / USB / Mains）で探すため、KYF31 の `smb1357` と KYF39 の `smb347-usb` のどちらでも動きます。
- 充電 LED：`rgb:indicator` のトリガのうち、`*-charging-orange-full-green` という名前のものを選びます（USB の充電器を優先）。
- WCNSS の較正データ：`/system/etc/firmware/wlan/prima` に無ければ `/system/etc/wifi` から取ります（KYF39 では前者が絶対パスのリンクのため）。
- ホスト名：DT の `kyocera,<機種>` から付けます。
- キー：`ui/libbananui/data/devices/kyocera,kyf39.ini`（DT の compatible で選ばれます）。
- 部品の有無：同じファイルの `[parts]` に書きます。`false` の部品が要るアプリ（`.desktop` の `X-Bananui-Requires`）と設定は、メニューやキー割り当てに出ません。KYF39 では `tv`（ワンセグ）と `touchpad`（キー面タッチ）が `false` です。
- 機種名：USB の製品名、MTP の名前、写真のファイル名、Flash Lite が返す機種名は、DT の `kyocera,<機種>` から付けます。
- カメラ：アプリとブリッジ（`kyf31-appbridge`）は共通です。センサの名前、Bayer の順、プレビューと撮影のモード、黒レベル、色の調整は、このディレクトリの `camera.conf` に書きます（`kyf31-camera-profile` が DT の compatible で選びます）。
- ビルド：`make kernel|cache-payload|lk2nd|device-config DEVICE=kyf39` と `boot/mk-boot.sh kyf39`。設定パッケージは、`devices/common/` の設定に、このディレクトリの `config-pkg/` のファイルを足したものです。同じパスのファイルがあれば、こちらを使います。

## ブートローダ・DTB 参照先（`versions.lock`）

- **Linux カーネル / DTS**：`LINUX_KYF39_BRANCH` = `kyf39`（`qcom-msm8909-kyocera-kyf39.dts`）。公開の `kyf31` に、L17 の電圧の修正、SMB358 の充電制御、通知 LED の電源の設定、メインカメラを足したものです。
  - `&pm8916_l17` は PM8916 PLDO の 12.5 mV 刻みに合わせて `3037500` uV にします（`3040000` では `qcom_rpm_smd_regulator` が `-EINVAL` で失敗します）。
  - SMB358 は `summit,keep-config`：IC の設定はブートローダが残した値（4.2 V / 450 mA）のまま使い、ドライバは充電の許可と温度だけを扱います。`devices/msm8909/kernel.config` の `CONFIG_CHARGER_SMB347=y` と `CONFIG_GENERIC_ADC_THERMAL=y` が要ります（KYF31 の DT には該当するノードがないので、KYF31 では何もしません）。
  - LV5216 の `sanyo,rgb-led-on-vled`：通知 LED（充電ランプ）は、昇圧した電源（VLED）がないと光りません。KYF31 の LED はなしで光るので、KYF31 の DT には付けません。
  - カメラ：OV8856 を `blsp_i2c1` の 0x10、BU64243 を 0x0c に置きます。MCLK は 24 MHz（`ov8856` に 24 MHz の対応を足しました）。`link-frequencies` は 360 MHz だけにします。720 MHz の全画素モードは画素レートが 288 Mpix/s で、VFE（266.67 MHz）の pix 経路があふれて端末がリセットします。360 MHz では、1 ラインの長さを 2 倍にし、全画素（3280×2464）を 15 fps で出します。`devices/msm8909/kernel.config` の `CONFIG_VIDEO_OV8856=y` が要ります。
- **lk2nd**：`LK2ND_KYF39_BRANCH` = `kyf39`（`msm8909-kyocera-kyf39.dts`）。使い方は [`../msm8909/LK2ND.md`](../msm8909/LK2ND.md) を参照してください。

## 作り方

```sh
DEVICE=kyf39 G2K_WORKSPACE=... scripts/build-all.sh   # rootfs も含めて全部。以下は個別に作るとき
make rootfs DEVICE=kyf39
make kernel DEVICE=kyf39
make rootfs-init KBUILD=$PWD/boot/build-kyf39
make initramfs KBUILD=$PWD/boot/build-kyf39
make cache-payload DEVICE=kyf39    # boot/out/extlinux-kyf39.tar.gz（kyf31.nocell 付き）
make lk2nd DEVICE=kyf39            # boot/out/lk2nd-kyf39/lk2nd-kyf39-signed.img
make device-config DEVICE=kyf39    # KYF39 の shell.ini を入れた kyf31-config
```

## SIM なしで使う（`kyf31.nocell`）

KYF39 の /cache の起動オプションには `kyf31.nocell` が付きます。モデムのファームウェアは音声（QDSP6）と Wi-Fi のために動かしますが、低電力（機内モードと同じ）のままにし、ModemManager、bananui-mm-net、wroomd を起動しません（モデムの backend は `none`）。モデムのポートは割り当てるので、モデムは眠り、SoC は RPM vmin まで下がります。

## 充電とスリープ

- 電池が 12〜42 ℃のときだけ充電します。スリープ中も充電を続け、ケーブルが挿さっている間は 60 秒ごとに起きて温度を確かめます。
- スリープ中にケーブルを挿すと、充電 IC の STAT（GPIO 58）で起きます。
- 状態は `smb347-usb`（type USB）と `pm8916-bms-vm`（type Battery）に出ます。
