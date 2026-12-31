# wroomd

Wroomd is a mobile modem manager daemon written in Rust.

Unlike ModemManager, it supports multi-SIM devices by design, as its D-Bus API is centered around SIM slots and not modem devices.

Currently, wroomd only supports Qualcomm SoCs with QRTR and has the following features:
 - SIM management and unlocking
 - Voice call management (not linked to audio stack yet, would require another daemon)
 - Mobile network management

## Usage

To set up wroomd, copy the files in udev to `/lib/udev/rules.d` and create a file at `/etc/dbus-1/systemd.d/de.abscue.obp.Wroomd.conf` with the following content:

```xml
<!DOCTYPE busconfig PUBLIC
 "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <policy user="root">
    <allow own="de.abscue.obp.Wroomd"/>
    <allow send_destination="de.abscue.obp.Wroomd"/>
  </policy>
</busconfig>
```

Authorization via polkit is not implemented yet.

After reloading the D-Bus configuration and starting wroomd, you can get more information about the API by introspecting `de.abscue.obp.Wroomd`. For example:

```console
# gdbus introspect -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd
```

### SIM unlocking
```console
# gdbus call -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0 -m de.abscue.obp.Wroomd.Slot.Activate # important on DSDS devices - makes the slot primary
# gdbus call -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0 -m de.abscue.obp.Wroomd.Slot.Unlock "pin1" "1234"
```

### Mobile data network
```console
# gdbus call -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0/net/1 -m de.abscue.obp.Wroomd.Network.Start
# gdbus introspect -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0/net/1 -p # shows the IP configuration
# ip l set <interface_name> up arp on
# ip a add <ip_address> dev <interface_name> # Note: DHCP will also work with most providers.
# ip r add default via <gateway> dev <interface_name>
# # IPv6 should work out of the box, but if it doesn't:
# ip -6 a add <ipv6_address> dev <interface_name>
```

`Network.StartWithApn "<apn>"` starts the call with that APN instead of the profile's (the
`Apn` property stays the profile's APN).
`Start`, `StartWithApn` and `Slot.SetRadioPower` return at once; `Ipv4State` and `Ipv6State`
tell whether the call came up, and a failure is only logged.

### Settings from the environment

 - `WROOMD_QMUX_DEVICE`: the QMUX control port for services that have no QRTR server
   (default `/dev/wwan0qmi0`; empty to use QRTR only).
 - `WROOMD_DATA_PORT=<n>`: the platform has already mapped the modem's data port to
   BAM-DMUX channel `n` (with a DPM OpenPort that also maps the control port). Every network
   then uses that channel, and wroomd does not send DPM OpenPort itself.
 - `WROOMD_DEFAULT_APN=<apn>`: the APN to request for a profile that has none.
 - `WROOMD_NET_HOOK=<program>`: run whenever a network's state or addresses change, one call
   at a time and in order, with the network's object path as its argument and `WROOMD_APN`,
   `IPV4_STATE`, `IPV4_INTERFACE`, `IPV4_ADDRESS` (with prefix length), `IPV4_GATEWAY`,
   `IPV4_DNS` and the same for `IPV6_` in the environment, so that it can configure the
   interface.

### Airplane mode
```console
# gdbus call -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0 -m de.abscue.obp.Wroomd.Slot.SetRadioPower false # modem in low power mode
```

### Voice calls
```console
# gdbus call -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0 -m de.abscue.obp.Wroomd.Slot.Dial "+123456789"
# gdbus introspect -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0/call -p -r # shows the current call status
# gdbus call -y -d de.abscue.obp.Wroomd -o /de/abscue/obp/Wroomd/qrtr/0/call/1 -m de.abscue.obp.Wroomd.Call.Hangup
```

## Repository structure

The wroomd project consists of multiple crates, all located in this repository:
 - `qmi/`: Pure functions needed for constructing and parsing QMI messages, and nothing else
 - `qmi-macros/`: Derive macros for defining QMI structures and messages
 - `qrtr/`: Rust interface for QRTR sockets, based on tokio. Contains nothing related to the QMI protocol
 - `wroomd/`: The daemon itself

The daemon consists of a D-Bus interface implementation (`wroomd/src/dbus.rs`), a device abstraction layer (`wroomd/src/devices/`) and multiple event loops managing events, actions and the state of devices (`wroomd/src/state.rs`, `wroomd/src/context.rs`).

Each device type has:
 - its own part of the state
 - one or more modules in `wroomd/src/devices/`, which:
   - establish a connection to the device
   - process incoming messages from the device
   - convert wroomd's actions into outgoing messages

Only one device type is currently implemented, so the infrastructure for supporting multiple devices is still missing a few things, although it has improved since the first commit.


### SMS 送信

スロットの `SendMessage(s number, s text) -> s reference` は受付番号を直ちに返します。
`MessageSending(s reference, s number, s text)` を発行してから送信を開始し、
`MessageSent(s reference, s number, s text, b success, s detail)` で QMI 結果を通知します。
成功はモデムによる受付であり、相手端末への配達確認ではありません。
本文または宛先が不正な場合は D-Bus エラーになり、送信しません。

GSM-7（拡張表を含む）は単独 160 septets、連結 153 septets です。UCS-2 は単独 70 文字、
連結 67 文字です。連結参照番号は 8 ビット、最大 255 パートです。GSM-7 の ESC ペアを分割せず、
UCS-2 にない補助文字は拒否します。連結の各パートは順番に 1 回だけ送信し、失敗時は残りの送信を中止します。
失敗の `detail` には、既に受け付けたパート数、数値の QMI エラー、ある場合は RP/TP cause を含めます。
各パートで 60 秒以内に応答がなければ結果不明とし、自動再送しません。
再送すると、受付済みのパートも重複して課金される可能性があります。

送信設定は wroomd 起動時の環境（`/etc/default/wroomd` の読込み方法）で指定します。

- `WROOMD_SMS_SMSC_PREFIX=1`（既定）：TPDU の前に既定 SMSC を示す `00` を追加します。
  `0` では TPDU だけを渡します。SMSC の実際の番号を推測・上書きしません。
- `WROOMD_SMS_IMS=1`（既定）：Raw Send の TLV `0x13` を 1 にします。
  `0` では明示的に 0 にし、`auto` ではこの TLV を省略します。自動フォールバックはしません。

既定値は LTE の IMS SMS と一般的な 3GPP PDU 形式からの推定です。KYF31 での送信は未確認のため、確認が必要です。
QMI Raw Send のフィールド定義は
[libqmi の WMS 定義](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-wms.json)
の `0x0020` に対応します。受信 ACK の IMS 指定は別の TLV `0x12` です。
受信した SMS の保存と日本語の画面は、`ui/apps/apps/messages/` の `bananui-smsd` と `bananui-messages` が受け持ちます。
