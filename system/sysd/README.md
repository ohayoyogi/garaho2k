# bananui-sysd

`bananui-sysd` is a root daemon that performs privileged operations on behalf of the unprivileged UI session (`phone`), such as wake locks, airplane mode, LED trigger grants, screen recording handoff, and Wi-Fi configuration.

It listens on a Unix `SOCK_SEQPACKET` socket (typically `/run/bananui-sys/control`) and accepts connections only from `root` and the configured UI UID.

## Wi-Fi control protocol

The UI delegates `wpa_supplicant` control socket operations to `bananui-sysd`, which validates SSIDs, passphrases, and network IDs before issuing commands.

- Requests are single printable-ASCII packets of up to 256 bytes; replies are up to 128 bytes.
- Hex fields use lowercase hexadecimal digits.

| Request | Success reply | Behavior |
|---|---|---|
| `wifi-status` | `ok wpa_state=<state> rssi=<dBm>` | Status protocol used by the shell, preserving existing error replies. |
| `wifi-current` | `ok <state> <dBm> <ssidhex or ->` | Queries `STATUS` and, when connected, `SIGNAL_POLL` (missing RSSI falls back to `-90` dBm). |
| `wifi-scan` | `ok` | Starts a scan (`err busy` if already scanning). |
| `wifi-results` | `ok <count>` | Captures up to 24 scan results per connection, sorted by descending signal strength (omitting hidden SSIDs and deduplicating by strongest signal). |
| `wifi-result <index>` | `ok <dBm> <security> <ssidhex>` | Reads a 0-based row from the captured scan snapshot. `security` is `open`, `psk`, `sae`, `eap`, or `wep` (`eap` also covers unsupported protected modes such as OWE). |
| `wifi-networks` | `ok <count>` | Captures up to 24 saved networks on this client connection. |
| `wifi-network <index>` | `ok <id> <flag> <ssidhex>` | Reads a 0-based saved network row. `flag` is `current`, `disabled`, or `-`. |
| `wifi-add <ssidhex> <keyhex or ->` | `ok <id>` | Adds and configures a network (`-` for open), selects it, removes older entries with the same SSID, and saves the configuration. |
| `wifi-add-sae <ssidhex> <keyhex>` | `ok <id>` | Same as `wifi-add`, using WPA3-SAE with required PMF. |
| `wifi-select <id>` | `ok` | Gives the network the highest priority, selects it, re-enables other networks without connecting, and saves (`err unknown` if not found). |
| `wifi-remove <id>` | `ok` | Removes a saved network and saves the configuration. |

### Validation and error handling

- SSIDs: 1–32 bytes. Passphrases: 8–63 printable ASCII bytes. Network IDs: non-negative decimal integers.
- Unknown requests and malformed `add`/`remove` requests return `error invalid`; other Wi-Fi command failures return `err <reason>`.
- `wpa_supplicant` datagrams are read up to 4096 bytes and incomplete table rows are discarded. `wifi-add*` refuses to proceed if the saved network list appears truncated.
- Mutating operations are serialized with a 5-second deadline (plus up to 1 second for cleanup when a network ID was allocated). If adding, configuring, or selecting fails, cleanup removes the newly allocated network; if removal of old duplicates or saving fails after selection succeeds, the new network remains active in `wpa_supplicant`.
