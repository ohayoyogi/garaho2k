# Wi-Fi control

`bananui-sysd` accepts root and the configured UI UID on its Unix
`SOCK_SEQPACKET` socket. The UI leaves the wpa_supplicant control socket to
the root daemon, which validates the SSID, key and network ID before sending
control commands. Each request fits in a single packet of up to 256 bytes. Replies are
limited to 128 bytes per packet.
Requests use printable ASCII. Hex fields use lowercase digits.

| Request | Success reply | Behavior |
| --- | --- | --- |
| `wifi-status` | `ok wpa_state=<state> rssi=<dBm>` | Existing shell status protocol, including its existing errors. |
| `wifi-current` | `ok <state> <dBm> <ssidhex or ->` | STATUS and, when connected, SIGNAL_POLL. A missing RSSI uses the existing -90 dBm fallback. |
| `wifi-scan` | `ok` | Starts a scan. `err busy` means a scan is already in progress. |
| `wifi-results` | `ok <count>` | Stores up to 24 results on this client connection, descending by signal. Hidden SSIDs are omitted and duplicates keep their strongest result. |
| `wifi-result <index>` | `ok <dBm> <security> <ssidhex>` | Reads a zero-based row from that snapshot. Security is `open`, `psk`, `sae`, `eap` or `wep`. The `eap` label also covers unsupported protected modes such as OWE. |
| `wifi-networks` | `ok <count>` | Stores up to 24 saved networks on this client connection. |
| `wifi-network <index>` | `ok <id> <flag> <ssidhex>` | Reads a zero-based saved row. The flag is `current`, `disabled` or `-`. |
| `wifi-add <ssidhex> <keyhex or ->` | `ok <id>` | Adds and configures the new network, chooses it as below, removes older networks with the same SSID, and saves the configuration. `-` requests an open network. Success indicates the configuration was saved. Association and DHCP have their own timing. |
| `wifi-add-sae <ssidhex> <keyhex>` | `ok <id>` | As above, with SAE and required protected management frames. |
| `wifi-select <id>` | `ok` | Chooses a saved network: gives it a priority above every other saved network, selects it, enables the others again without connecting, and saves the configuration. `err unknown` means no saved network has that ID. |
| `wifi-remove <id>` | `ok` | Removes a saved network and saves the configuration. |

SSIDs are 1–32 bytes. Passphrases are 8–63 printable ASCII bytes. IDs are
nonnegative decimal integers. Unknown requests, including unknown `wifi-*`
requests, and malformed add or remove requests return `error invalid`.
Other new Wi-Fi command errors use `err <reason>`. Datagrams are read up to 4096 bytes and incomplete table rows are
discarded. An add refuses a detectably truncated saved list. Mutations are
serialized, with a five-second transaction deadline plus up to one second
for cleanup when an ID was allocated. If adding, configuring or selecting
the new network fails, cleanup removes only the new network when its ID is
known. After selection succeeds, a removal or save error leaves the new
network in the running supplicant.
