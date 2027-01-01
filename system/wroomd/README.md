# wroomd

Wroomd is a mobile modem manager daemon written in Rust.

Unlike ModemManager, it supports multi-SIM devices by design, as its D-Bus API is centered around SIM slots and not modem devices.

Currently, wroomd only supports Qualcomm SoCs with QRTR and has the following features:
- SIM management and unlocking
- Voice call management (opening and closing the call audio path based on wroomd's call state is implemented in a separate daemon, [`system/callaudio`](../callaudio/README.md))
- Mobile network management
- SMS receiving and sending

## Usage

To set up wroomd, copy the files in `udev` to `/lib/udev/rules.d` and create a file at `/etc/dbus-1/system.d/de.abscue.obp.Wroomd.conf` with the following content:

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

`Network.StartWithApn "<apn>"` starts the call with that APN instead of the profile's (the `Apn` property stays the profile's APN). `Start`, `StartWithApn`, and `Slot.SetRadioPower` return immediately; `Ipv4State` and `Ipv6State` report whether the call came up, and failures are logged.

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

### Sending SMS

`Slot.SendMessage(s number, s text) -> s reference` returns a reference ID immediately, emits `MessageSending(s reference, s number, s text)`, starts transmission, and reports the QMI result via `MessageSent(s reference, s number, s text, b success, s detail)`. A `true` result indicates acceptance by the modem, not delivery to the recipient. Invalid destinations or message bodies return a D-Bus error without transmitting.

Encoding and segmentation rules:
- GSM-7 (including the extension table): up to 160 septets for a single message, 153 septets per part when concatenated. Extension ESC pairs are never split across parts.
- UCS-2: up to 70 characters for a single message, 67 characters per part when concatenated. Characters outside the BMP (supplementary plane) are rejected.
- Concatenation uses an 8-bit reference number with up to 255 parts. Parts are sent sequentially once; on failure, remaining parts are aborted.
- On failure, `detail` includes the number of already accepted parts, the numeric QMI error code, and any RP/TP cause reported by the modem.
- If a part receives no response within 60 seconds, the outcome is reported as unknown and no automatic retry is attempted (to avoid duplicate billing for already accepted parts).

QMI Raw Send corresponds to command `0x0020` in [libqmi's WMS definition](https://github.com/linux-mobile-broadband/libqmi/blob/main/data/qmi-service-wms.json) (incoming ACK IMS selection uses TLV `0x12`). Persistent storage and the UI for received and sent SMS are handled by `bananui-smsd` and `bananui-messages` in `ui/apps/apps/messages/`.

### Environment variables

- `WROOMD_QMUX_DEVICE`: QMUX control port for services without a QRTR server (default `/dev/wwan0qmi0`; empty string for QRTR only).
- `WROOMD_DATA_PORT=<n>`: BAM-DMUX data channel already mapped by the platform (via DPM OpenPort); wroomd uses this channel for every network without sending DPM OpenPort itself.
- `WROOMD_DEFAULT_APN=<apn>`: fallback APN for profiles that have none configured.
- `WROOMD_NET_HOOK=<program>`: invoked serially on network state or address changes with the network object path as its argument and `WROOMD_APN`, `IPV4_STATE`, `IPV4_INTERFACE`, `IPV4_ADDRESS`, `IPV4_GATEWAY`, `IPV4_DNS` (and `IPV6_*` equivalents) in the environment.
- `WROOMD_SMS_SMSC_PREFIX=1` (default): prepend `00` (default SMSC) before the TPDU. Set to `0` to send the TPDU only.
- `WROOMD_SMS_IMS=1` (default): set Raw Send TLV `0x13` to `1`. Set to `0` for explicit `0`, or `auto` to omit the TLV. No automatic fallback is performed.

## Repository structure

The wroomd project consists of multiple crates in this directory:
- `qmi/`: pure functions for constructing and parsing QMI messages
- `qmi-macros/`: derive macros for defining QMI structures and messages
- `qrtr/`: Rust interface for QRTR sockets based on tokio
- `wroomd/`: the daemon itself

The daemon consists of a D-Bus interface (`wroomd/src/dbus.rs`), a device abstraction layer (`wroomd/src/devices/`), and event loops managing state and actions (`wroomd/src/state.rs`, `wroomd/src/context.rs`).
