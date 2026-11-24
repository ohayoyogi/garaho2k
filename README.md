# Flash Lite SWF corpus

Original, deterministic sample SWFs generated using Python 3's standard library. No downloaded content is used.

```sh
python3 make_corpus.py corpus
python3 tools/swfdump.py corpus/fl11_keys.swf
python3 -m unittest
```

See [Flash Lite notes](docs/flashlite-notes.md) for assumptions and compatibility uncertainties. Structural tests do not replace playback on a device.

## Standby (待受) SWFs

`make_standby.py` draws original standby movies for the KYF31 Flash wallpaper
(`wallpaper=*.swf` in the shell's `home.ini`). They are generated from code, so they can be
committed and shared.

```sh
python3 make_standby.py standby
```

- `yozora.swf`: night town with a full moon and twinkling stars. An analog clock, signal
  bars and battery sit in the lower part, because the shell's calendar covers the upper
  part. Flash 4 at 4 fps; the hands are sprites turned with `setProperty(_rotation)` from
  `fscommand2` `GetTimeHours`/`Minutes`/`Seconds`, the bars use `GetSignalLevel`,
  `GetMaxSignalLevel`, `GetBatteryLevel` and `GetMaxBatteryLevel`.

Stage 240x388 matches the standby area (480x777 at scale 2.5). `swfgen/draw.py` builds
DefineShape3 paths (lines, quadratic curves, circles) with solid and gradient fills. Shapes
that overlap must be separate characters: fills inside one shape share edges, so an inner
path cuts a hole. Only movie clips can be `setProperty` targets; a named plain shape is not
one (the property then lands on the root).
