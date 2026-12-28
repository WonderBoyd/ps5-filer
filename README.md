# PS5Filer

A native **PlayStation 5** (and Linux desktop) graphical dual-pane file browser with a built-in multi-client FTP server, written in C11 using **SDL2** and **FreeType2**.

Targets the [`ps5-payload-dev/sdk`](https://github.com/ps5-payload-dev/sdk) + [PacBrew](https://github.com/ps5-payload-dev/pacbrew-repo) ecosystem for jailbroken PS5 consoles, and compiles natively on Linux for fast local testing and UI iteration.

## Features

- **Dual-pane file browser** rendered at 1920×1080 (scales cleanly to resizable desktop windows)
  - Multi-selection, recursive copy/move (cross-filesystem safe with `EXDEV` fallback), delete with confirmation, rename, and new folder creation
  - Self-copy/move protection and `/` root deletion safety guard
  - Directories-first sorting by **Name**, **Size**, or **Modified Date**
  - Optional hidden file toggle and live `statvfs` disk free/total bars
  - Embedded **Liberation Sans** & **Liberation Mono** fonts rendered via FreeType2 (zero external font files required on PS5)
- **Built-in multi-client FTP server** (default port `2121`, runs in background threads)
  - Anonymous login (accepts any username/password)
  - Supports `PASV`, `PORT`, `LIST`, `NLST`, `MLSD`, `SIZE`, `REST`, `RETR`, `STOR`, `APPE`, `DELE`, `MKD`, `RMD`, `RNFR`/`RNTO`, `SITE CHMOD`, `SYST`, `FEAT`, `PWD`, `CWD`, `CDUP`, `TYPE`, `NOOP`, `QUIT`
  - Live client counter, TX/RX byte totals, scrolling activity log, and Start/Stop/Restart controls
  - Automatic refresh of both panes whenever FTP uploads/modifications occur
- **Built-in Text / Hex+ASCII file viewer** (up to 64 KB preview, auto-detects binary files)
- **On-Screen Keyboard (OSK)** navigable via DualSense D-Pad / Left Stick (plus direct desktop keyboard typing)
- **Storage Quick-Jump bookmarks** (`/`, `/data`, `/data/homebrew`, `/mnt/usb0`, `/mnt/usb1`, `/mnt/ext0`, `/user`, `/system_ex` on PS5)
- **PS5 native integration**: elevates `ucred` authid for device/system access, shows detected PS5 firmware version, sends native toast notification with FTP IP/port on startup, and packages cleanly for `websrv`

## Controls

| DualSense | Desktop Keyboard | Action |
|---|---|---|
| D-Pad / Left Stick | Arrow Keys | Navigate (hold to repeat) |
| L2 / R2 | Page Up / Page Down | Jump page |
| Cross (`X`) | Enter | Open directory / view file / confirm |
| Circle (`O`) | Esc / Backspace | Parent directory / close modal |
| Square (`[]`) | Space | Mark/unmark item (or toggle Hex/Text in viewer, FTP in panel) |
| Triangle (`/\`) | `M` | Open Actions menu |
| L1 / R1 | Tab | Switch active pane (or Shift in OSK) |
| Options | `P` / `O` | Storage Quick-Jump & FTP Server panel |
| — | `F` | Quick toggle FTP server ON/OFF |
| — | `Q` | Quit |

## Deploying to a Jailbroken PS5

Download the latest build artifacts from **GitHub Actions** (`ps5filer-elf` or `PS5Filer-websrv.zip`), or build from source.

### Option 1: Launch via `elfldr` (port 9021)

```bash
PS5_HOST=<your-ps5-ip> ./scripts/deploy_ps5.sh build-ps5/ps5filer.elf
```

Or directly with `nc` / `socat`:

```bash
nc -q 0 <your-ps5-ip> 9021 < ps5filer.elf
```

### Option 2: Install in `ps5-payload-websrv`

Unzip `PS5Filer-websrv.zip` to `/data/homebrew/` on your PS5 so the layout is:

```
/data/homebrew/PS5Filer/
  eboot.elf
  homebrew.js
  sce_sys/icon0.png
```

## Building from Source

### Linux Desktop

Requires `cmake`, `pkg-config`, `libsdl2-dev` (or `sdl2`), `libfreetype-dev` (or `freetype2`), and `python3`.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/ps5filer --root /tmp --ftp-port 2121
```

Optional CLI flags:
- `--root <dir>` — starting directory (and virtual jail root for the FTP server)
- `--ftp-port <port>` — FTP listen port (default `2121`, `0` for OS-assigned ephemeral port)
- `--no-ftp` — start with the FTP server stopped
- `--screenshot <out.bmp> --screenshot-scene <main|menu|ftp|osk|viewer>` — render a single frame headlessly and exit

### PlayStation 5 (`prospero-clang` + PacBrew)

With [`ps5-payload-dev/pacbrew-repo`](https://github.com/ps5-payload-dev/pacbrew-repo) installed under `/opt/ps5-payload-sdk` (and `clang-18` / `lld-18`):

```bash
/opt/ps5-payload-sdk/bin/prospero-cmake -B build-ps5 -DCMAKE_BUILD_TYPE=Release
cmake --build build-ps5 -j
```

## Architecture

- `src/platform/` — OS abstraction (network IP lookup, FW label, notifications, bookmarks, authid elevation)
- `src/fs/` — Path normalization, directory listing/sorting, `statvfs`, recursive copy/move/delete, preview reader
- `src/ftp/` — Multi-client POSIX socket FTP server with thread-safe stats and ring-buffer activity log
- `src/ui/` — FreeType2 font atlas, DualSense/keyboard input handler, app state machine, and SDL2 renderer
- `scripts/` — Build-time font embedding, PNG icon generator, and PS5 deployment script
- `tests/` — Unit tests (`test_fs_ops`) and live loopback TCP FTP integration tests (`test_ftp_server`)

## License

PS5Filer is licensed under **GPL-3.0**. Bundled Liberation Sans and Liberation Mono fonts are licensed under the **SIL Open Font License 1.1** (see `THIRD_PARTY_LICENSES.txt`).
