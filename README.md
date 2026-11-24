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
  part. Flash 4 at 1 fps (every frame costs ~100 ms of CPU in the phone's software renderer); the hands are sprites turned with `setProperty(_rotation)` from
  `fscommand2` `GetTimeHours`/`Minutes`/`Seconds`, the bars use `GetSignalLevel`,
  `GetMaxSignalLevel`, `GetBatteryLevel` and `GetMaxBatteryLevel`.

- `sora.swf`: the sky, sun or moon and hills follow the time of day (night, dawn 5-6, day
  7-16, dusk 17-18), at 2 fps with a 7-segment clock whose colon blinks and the date in Japanese
  (`11月24日(火)`). The digits are 10-frame sprites driven by `SetTarget` + `GotoFrame2`.
  Text is Shift_JIS, as on Japanese phones; the KYF31 player decodes SWF 5 and older strings
  that way and uses Noto Sans CJK JP for device text.

Stage 240x388 matches the standby area (480x777 at scale 2.5). `swfgen/draw.py` builds
DefineShape3 paths (lines, quadratic curves, circles) with solid and gradient fills. Shapes
that overlap must be separate characters: fills inside one shape share edges, so an inner
path cuts a hole. Only movie clips can be `setProperty` targets; a named plain shape is not
one (the property then lands on the root). After `SetTarget`, variables resolve in the target
clip, so compute values before switching.
