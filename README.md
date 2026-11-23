# Flash Lite SWF corpus

Original, deterministic sample SWFs generated using Python 3's standard library. No downloaded content is used.

```sh
python3 make_corpus.py corpus
python3 tools/swfdump.py corpus/fl11_keys.swf
python3 -m unittest
```

See [Flash Lite notes](docs/flashlite-notes.md) for assumptions and compatibility uncertainties. Structural tests do not replace playback on a device.
