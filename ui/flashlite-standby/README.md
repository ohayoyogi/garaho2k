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

- `hoshino.swf`: a Live2D-style girl from the chest up under a twilight sky, at 24 fps
  (`hoshino.py`). She breathes (the shoulders, neck and collar scale up 1.4% from the bottom
  edge over a still lower torso, and the head rises with them), blinks every few seconds
  (eyelid shapes swapped in a 170-frame sprite), sways and tilts her head, and her bangs
  (three clumps), side locks, back hair and the strand on top trail the head with phase
  lags; light motes rise behind her. Each part is a sprite whose origin is its joint,
  moved by PlaceObject2 matrices precomputed from sines (no ActionScript, no masks). Loops:
  head and hair 192 frames, breathing 96, blinking 170.

  It is built for the phone's CPU renderer, which redraws only the rectangles of objects
  that changed, falls back to a full redraw past 32 changed objects, and pays per pixel for
  gradients and strokes. So a matrix is written only when a corner of the part moved by a
  device pixel (0.4 px at scale 2.5); each rigid piece is one character drawn in layers
  (`draw.layered_shape`, StateNewStyles), so a head move changes 8 objects, not 50; the
  sky is solid bands instead of a gradient; the big shapes have no outlines. On the host
  (scale 2, tiny-skia) this took a frame from 37 ms to about 12 ms.

- `haguruma.swf`: clockwork at 24 fps (`haguruma.py`). A skeleton dial sits low in the
  clear band between the calendar and the softkeys, in front of an open movement whose brass
  wheels and steel pinions mesh across the whole screen: the fourth wheel behind the dial
  turns once a minute with the sweeping second hand, a train climbs through an
  intermediate wheel and big slow wheels to the mainspring barrel (with its still ratchet
  and click) behind the calendar, an intermediate wheel drives the escape wheel, pallet
  fork and swinging balance (1.25 Hz), and a step-up train spins a fly. A 24-hour disc in
  the dial shows the sun or the moon and stars, a two-hump subdial shows the moon phase
  (from the date), and a small hand shows the battery as the power reserve.

  One DoAction per frame reads fscommand2 time; the second hand adds the frames counted
  since the seconds last changed, divided by the frames the last whole second took. Every
  wheel's angle is omega * t + c from its mesh (same module, centres at the sum of the
  pitch radii, omega1 * N1 = -omega2 * N2, tooth in gap), so the train is locked to the
  clock. For the partial redraw, t is rounded down per wheel to 1 or 3 * 2^k frames, the
  time its rim takes to move about a device pixel, so wheels at the same rim speed update
  on the same frames and the big ones every 1 to 32 seconds; all parts of an arbor are one
  character, the balance rim is still, and rings are sectors so no fill's bounding box
  covers an empty middle. On the host (scale 2, tiny-skia) it redraws about 23% of the
  stage at about 16 ms a frame. A headless run ticks faster than the wall clock, so measure
  `haguruma.build(movie, steady=True)`, which advances time by exactly 1/24 s per frame.

Stage 240x388 matches the standby area (480x777 at scale 2.5). `swfgen/draw.py` builds
DefineShape3 paths (lines, quadratic curves, circles) with solid and gradient fills. Shapes
that overlap must be separate characters: fills inside one shape share edges, so an inner
path cuts a hole. Only movie clips can be `setProperty` targets; a named plain shape is not
one (the property then lands on the root). After `SetTarget`, variables resolve in the target
clip, so compute values before switching.

## License

The scripts are under the [MIT license](LICENSE). The movies (`corpus/*.swf`, `standby/*.swf`) are under [CC BY 4.0](LICENSE-MOVIES).
