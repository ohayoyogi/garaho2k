# Flash Lite player notes

These are working notes, not a compatibility specification. Everything below is from memory and unverified; no authoritative Flash Lite documentation was found or consulted in this tree. The generator is original and uses no third-party SWFs or assets. Test on a real implementation before treating any behavior as a requirement.

## Versions and execution

- Flash Lite 1.0/1.1 generally targeted SWF 4 and an AVM1 / Flash 4-style action subset, with handset extensions. Flash Lite 1.1 added or expanded FSCommand2 and device capabilities. Exact version boundaries and supported tags are unverified.
- Flash Lite 2.x is commonly associated with SWF 7, ActionScript 2 and AVM1; Flash Lite 3.x with a later Flash Player 8-like subset and additional media support. Not every desktop feature necessarily exists on every handset. These are approximate player generations, not guarantees.
- SWF4 text is not generally UTF-8: this corpus uses ASCII. SWF7 uses UTF-8, although the generated samples currently only need ASCII. EditText here uses device fonts, which may differ or be absent.

## FSCommand2

All commands and signatures in this table are from memory, unverified. Results may be numeric, boolean, strings, unsupported, or model-dependent; do not assume a return value for setters. The corpus records the raw result rather than assigning meaning to it.

| Command | Arguments used | Expected purpose, unverified |
|---|---|---|
| FullScreen | true | Set full-screen mode |
| SetSoftKeys | Menu, Back | Set labels |
| GetBatteryLevel, GetMaxBatteryLevel | none | Current and maximum battery levels |
| GetSignalLevel | none | Signal level |
| GetDateDay | none | Day of month, exact convention uncertain |
| GetTimeHours, GetTimeMinutes | none | Clock components |
| GetLanguage, GetPlatform, GetDevice | none | Device identity or locale |
| Vibrate | 1 | Vibrator; argument units and signature uncertain |
| SetQuality | low | Rendering quality |

The SWF4 corpus emits action 0x2D with arguments pushed in reverse order, then the argument count, then command name. It leaves the resulting stack value in a variable. This ordering follows the task's specified Flash Lite stack convention; it is **not independently verified** here. Whether the count includes the command, the exact ordering of multiple arguments, argument types, and which commands exist on a given player all require device testing. The SWF7 file instead calls global `fscommand2` with ActionCallFunction; that calling convention is distinct from emitting 0x2D.

The legacy globals `_capSMS`, `_capMMS`, `_capStreamSound`, `_capMIDI`, `_capSMAF`, `_capMFi`, `_capMP3`, `_capEmail`, and `_capLoadData` are handset capability probes, from memory, unverified. They may be missing or have device-specific representations. `$version` is conventionally a player/version string, but exact Flash Lite formatting is unverified. `System.capabilities.version` is used in the AS2 sample; player support is unverified.

## Input, sound and timing

DefineButton2 keyPress conditions use the SWF special codes left=1, right=2, up=14, down=15, Enter=13, and ASCII for digits, `*` and `#`, from memory, unverified. Physical handset mappings are implementation-specific. AS2 `Key.getCode()` uses the familiar desktop-style arrow codes 37–40, also unverified for Flash Lite handsets. Not all phones generate all these keys or deliver them to the SWF.

Some feature phones could hand device-native sound such as MIDI, SMAF or MFi to handset playback facilities; container/tag formats, codecs, and embedding details are not established here. This corpus deliberately does not invent sound tags or claim support.

Flash content requests a frame rate in its header; actual frame rate can fall below it under load. All samples request 15 fps. `SetQuality` is a request and device implementations may ignore it. No measurement or Ruffle compatibility claim follows from structural validity alone.
