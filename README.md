# nano-cmake

A streamlined, standalone fork of **GNU nano** built with **CMake**—completely stripped of Autotools and Gnulib dependencies for fast compilation on modern Linux systems.

## Features
- **Fast builds:** Compiles in ~1–2 seconds with CMake + Ninja/Make instead of running `autogen.sh` and `configure`.
- **Termbox2 backend:** Uses the vendored termbox2 implementation without an ncurses dependency.
- **Curses-style interface:** Retains nano's existing drawing/input calls behind an in-tree adapter implemented with termbox2; this is not a second ncurses backend.
- **LSP / `clangd` ready:** Automatically exports `compile_commands.json` out of the box.
- **Configurable via CMake options:** Toggle features (mouse, color, line numbers, tiny mode, custom rcfile name, etc.) with `-D` flags or `ccmake`.

## Dependencies
- C compiler (GCC or Clang)
- CMake (>= 3.16)
- `zlib` development headers (e.g. `zlib1g-dev`)
- Lua 5.5.1 is built statically from the vendored sources when `ENABLE_LUA=ON`; no system Lua headers or library are required
- *(Optional)* Bundled libmagic 5.48 is built statically with `-DENABLE_LIBMAGIC=ON`; its compiled magic database is installed under `share/misc`

## Build & Install

```bash
cmake -B build -DCMAKE_INSTALL_PREFIX=~/.local
cmake --build build -j\$(nproc)
cmake --install build
```

### Example Build Options
```bash
# Minimal build with a custom config file name
cmake -B build -DNANO_TINY=ON -DRCFILE_NAME=".my-nanorc"

# Enable libmagic file type detection
cmake -B build -DENABLE_LIBMAGIC=ON
```

## License
This project is a derivative work based on [GNU nano](https://nano-editor.org) and is licensed under the **GNU General Public License v3.0 or later (GPLv3+)**. See the `COPYING` file for the full license text.
