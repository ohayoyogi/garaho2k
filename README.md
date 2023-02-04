Bananui's user-facing shell, to be used with [phoc](https://gitlab.gnome.org/World/Phosh/phoc)
and intended as a simple keypad-oriented replacement for phosh.

## Building

Use the Meson build system, just like with libbananui:

```
meson setup _build
ninja -C _build
ninja -C _build install
```

## Running

```
phoc -E bananui-shell -S
```

## Contributing
Contributions are welcome. For a list of contributors, see <https://git.abscue.de/obp/bananui/shell/-/graphs/main>.
