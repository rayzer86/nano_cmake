# nano-cmake

A streamlined, standalone fork of **GNU nano** built with **CMake**—completely stripped of Autotools and Gnulib dependencies for fast compilation on modern Linux systems.

## Features
- **Fast builds:** Compiles in ~1–2 seconds with CMake + Ninja/Make instead of running `autogen.sh` and `configure`.
- **Zero Gnulib overhead:** Uses native `glibc` and `ncursesw` headers directly via a lightweight compatibility header (`cmake_deps/gnulib_compat.h`).
- **LSP / `clangd` ready:** Automatically exports `compile_commands.json` out of the box.
- **Configurable via CMake options:** Toggle features (mouse, color, line numbers, tiny mode, custom rcfile name, etc.) with `-D` flags or `ccmake`.

## Dependencies
- C compiler (GCC or Clang)
- CMake (>= 3.16)
- `ncursesw` development headers (e.g. `libncurses-dev` on Debian/Ubuntu)
- `zlib` development headers (e.g. `zlib1g-dev`)
- *(Optional)* `libmagic` (`libmagic-dev`) if building with `-DENABLE_LIBMAGIC=ON`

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
