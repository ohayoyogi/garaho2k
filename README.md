Bananui is a minimal graphical user interface library for Linux feature phones.
It uses cairo as the rendering backend and displays windows using Wayland.

Bananui supports keypad navigation out of the box and has its own layout
engine, which still needs some optimization but already works well enough.

For old versions of bananui, see <https://git.abscue.de/bananian/wbananui>.

## Building

Use the Meson build system to build bananui:

```
meson setup _build
ninja -C _build
ninja -C _build install
```

## Testing

You can use [phoc](https://gitlab.gnome.org/World/Phosh/phoc) as a wayland
compositor for testing apps.

```
phoc -E _build/examples/bananui-uitest
phoc -E _build/examples/bananui-menutest
```

## Examples

 - [uitest](./examples/uitest.c): General demo app
 - [menu](./examples/menu.c): Typical menu-based settings-like app (uses the bMenu API and GApplication)

## API warning
This library is still unreleased. The API is unstable and may break.
It will only become stable once the first release comes out. This may take a while.

## Documentation
The (WIP) documentation is available at <https://obp.abscue.de/bananui/bananui>.

## Contributing
Contributions are welcome. For a list of contributors, see <https://git.abscue.de/obp/bananui/bananui/-/graphs/main>.
