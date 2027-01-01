# Flash Lite SWF Corpus and Standby Movies

Original, deterministic SWF files generated with the Python 3 standard library. No third-party SWFs or assets are used.

## Test corpus

```sh
python3 make_corpus.py corpus
python3 tools/swfdump.py corpus/fl11_keys.swf
python3 -m unittest
```

## Standby (待受) SWFs

`make_standby.py` generates original standby movies for the garaho2k Flash wallpaper (`wallpaper=*.swf` in `home.ini`).

```sh
python3 make_standby.py standby
```

- `yozora.swf`: night town with a full moon and twinkling stars (Flash 4, 1 fps). An analog clock, signal bars, and battery indicator sit in the lower area below the shell's calendar, driven by `fscommand2` time, signal, and battery queries.
- `sora.swf`: sky, sun/moon, and hills that change by time of day (night, dawn 5–6, day 7–16, dusk 17–18), at 2 fps with a 7-segment clock and Japanese date (`Shift_JIS` device text rendered with Noto Sans CJK JP).
- `hoshino.swf`: character bust under a twilight sky at 24 fps (`hoshino.py`), animated with precomputed sine-based `PlaceObject2` transforms (breathing, blinking, head sway, and hair trails). Built as layered rigid characters without outlines or sky gradients so the CPU partial-redraw renderer updates only the changed parts.
- `haguruma.swf`: clockwork skeleton dial at 24 fps (`haguruma.py`) with meshing brass wheels, steel pinions, a 24-hour disc, moon-phase subdial, and battery power-reserve hand. Each wheel quantizes its updates to its rim speed so partial redraw covers only moving parts. For deterministic headless benchmarking, pass `steady=True` to `haguruma.build()`.

### Implementation notes

- The 240×388 stage matches the standby area (480×777 at scale 2.5).
- `swfgen/draw.py` builds `DefineShape3` paths (lines, quadratic curves, circles) with solid and gradient fills. Overlapping shapes must be separate characters so inner paths do not punch holes.
- Only movie clips can be `setProperty` targets, and after `SetTarget`, variables resolve inside the target clip (compute values before switching).

## License

- Generator scripts: [MIT License](LICENSE)
- Generated SWF files (`corpus/*.swf`, `standby/*.swf`): [CC BY 4.0](LICENSE-MOVIES)
