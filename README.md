# PS5Filer (v0.3.0)

A native **PlayStation 5** (and Linux desktop) graphical dual-pane file browser with a built-in multi-client FTP server, **TorBox v1 cloud downloader**, sequential background transfer queue, safe **libarchive** extraction, **PNG/JPEG image viewer**, **SHA-256** hashing, and a token-authenticated **LAN control API (`:8131`)** for seamless integration with **`ps5-init`**.

## What's New in v0.3.0

- **10-Foot TV UI Overhaul**: larger TV-readable typography with bundled **Liberation Sans Bold**, optically centered text, luminous focus-ring cards, 12 spacious rows per pane, focused item inspector strip in the footer, framed progress bars, safe-zone clamping across every modal (`0/16/24/32/48/64 px` overscan), and a categorized 2-column **Actions & Tools** menu grid.
- **Authentic PS5 DualSense Glyphs**: 4×4 supersampled anti-aliased SDF textures for `×` (Cross), `○` (Circle), `□` (Square), `△` (Triangle), arched `L1`/`R1` bumpers, tapered `L2`/`R2` triggers, oval `Options` (`≡`), and segmented PlayStation D-Pad (`All`, `L/R`, `U/D`), replacing ASCII hints across the footer and every modal.
- **Distinct `L1` / `R1` Navigation**: `L1` selects the left pane / column and previous TorBox tab; `R1` selects the right pane / column and next TorBox tab (`[` / `]` on desktop keyboard, `Tab` toggles).

## What's New in v0.2.0

- **TorBox v1 HTTPS Integration**: browse **Torrents / Usenet / WebDL**, pick individual files or full `.zip` bundles, add `.torrent` files directly from PS5, and download straight to the active pane with HTTP Range `.part` resume and disk-space pre-checks. Uses a build-time embedded Mozilla TLS CA bundle (`CURLOPT_CAINFO_BLOB`).
- **Sequential Background Transfer Queue**: Copy, Move, Delete, Extract Archive, SHA-256, and TorBox downloads execute strictly sequentially on a worker thread with live MB/s, ETA, progress bar HUD in the footer, and cancel support.
- **Safe Archive Extraction (`libarchive`)**: supports `.zip`, `.7z`, `.rar`, `.tar`, `.tar.gz`/`.tgz`, `.tar.bz2`, `.tar.xz`, `.tar.zst` with zip-slip path-traversal and symlink/hardlink rejection. Auto-extracts TorBox archives by default and removes the archive only after clean verified extraction (configurable).
- **TV UI Polish & Themes**: **Midnight Blue**, **OLED Pure Black**, and **Classic Gray** themes; configurable TV overscan safe-zone (`0/16/24/32/48 px`); color-coded file-type badges (`DIR`, `LNK`, `ELF`, `PKG`, `ARC`, `IMG`, `TOR`, `TXT`, `BIN`); quick pane filter; File Properties & background SHA-256 modal; built-in **PNG/JPEG** image viewer (Fit / 100% zoom + pan).
- **Persistent Config & Token-Auth LAN Control API (`:8131`)**: stores settings in `/data/ps5filer/config.json` (`0600`). `ps5-init` automatically provisions a Bearer token, syncs your TorBox API key and defaults over FTP, launches PS5Filer on `:9021` if needed, queues TorBox downloads remotely, and displays live transfer progress on your phone/browser.
- **Automatic FTP Port Fallback**: binds to port `2121`, automatically falling back to `2122` when `nexHEN-PS5.elf` already holds port `2121`.

## LAN Control API (`:8131`)

| Endpoint | Auth | Purpose |
|---|---|---|
| `GET /api/ping` | None | Liveness check (`service`, `version`, `configured`, `ftp_running`, `ftp_port`) |
| `GET /api/status` | Bearer | System info, IP, FTP state, queue counts, disk free/total |
| `GET /api/queue` | Bearer | Active/queued/recent jobs with bytes, speed, and ETA |
| `POST /api/queue/torbox` | Bearer | Queue a TorBox download (`kind`, `item_id`, `file_id`, `zip_link`, `filename`, `dest_dir`, `auto_extract`, `delete_after_extract`) |
| `POST /api/queue/cancel` | Bearer | Cancel a specific job (`job_id`) or active job |
| `POST /api/config/reload` | Bearer | Reload `/data/ps5filer/config.json` live |

## Controls

| DualSense | Desktop Keyboard | Action |
|---|---|---|
| D-Pad / Left Stick | Arrow Keys | Navigate (hold to repeat) / Pan zoomed image |
| L2 / R2 | Page Up / Page Down | Jump page |
| Cross (`×`) | Enter | Open dir / view file (Image, Text, or Hex) / confirm |
| Circle (`○`) | Esc / Backspace | Parent dir / close modal |
| Square (`□`) | Space | Select item / Hex-Text toggle / Fit-100% image / Zip download in TorBox / Cancel job |
| Triangle (`△`) | `M` | Actions & Tools menu / Refresh TorBox / Clear finished jobs |
| L1 / R1 | `[` / `]` (or Tab) | Left / Right pane or column / TorBox tab / OSK Shift |
| Options (`≡`) | `P` / `O` | FTP Server & Storage Quick-Jump |
| — | `F` | Quick toggle FTP server ON/OFF |
| — | `Q` | Quit |

## Building from Source

### Linux Desktop

```bash
sudo apt install cmake pkg-config libsdl2-dev libfreetype-dev libcurl4-openssl-dev libjson-c-dev libarchive-dev libpng-dev libjpeg-dev python3
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

### PlayStation 5 (`prospero-clang` + PacBrew)

```bash
/opt/ps5-payload-sdk/bin/prospero-cmake -B build-ps5 -DCMAKE_BUILD_TYPE=Release
cmake --build build-ps5 -j
```

## Deploying to PS5

- **Recommended (`ps5-init`)**: `ps5-init` downloads and SHA-256 verifies the latest `ps5filer.elf` release, syncs `/data/ps5filer/config.json`, backs up to `/data/nexHEN/payloads/`, and launches on demand over `:9021`.
- **Direct (`elfldr`)**: `PS5_HOST=<your-ps5-ip> ./scripts/deploy_ps5.sh build-ps5/ps5filer.elf`
- **`ps5-payload-websrv`**: extract `PS5Filer-websrv.zip` to `/data/homebrew/PS5Filer/`.

## License

PS5Filer is licensed under **GPL-3.0**. Bundled Liberation fonts are licensed under **SIL OFL 1.1**, and the bundled TLS CA certificate store is licensed under **MPL-2.0** (see `THIRD_PARTY_LICENSES.txt`).
