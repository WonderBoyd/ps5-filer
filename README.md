# PS5Filer

A native **PlayStation 5** (and Linux desktop) graphical dual-pane file browser with a built-in multi-client FTP server, written in C11 using **SDL2** and **FreeType2**.

Targets the [`ps5-payload-dev/sdk`](https://github.com/ps5-payload-dev/sdk) + [PacBrew](https://github.com/ps5-payload-dev/pacbrew-repo) ecosystem for jailbroken PS5 consoles, and runs natively on Linux for fast local development and testing.

## Status

Work in progress — building out the filesystem core, FTP server, dual-pane SDL2 UI, and PS5 cross-compilation CI.

## Quick Build (Linux)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

## Quick Build (PS5)

With `ps5-payload-sdk` + PacBrew installed in `/opt/ps5-payload-sdk`:

```bash
/opt/ps5-payload-sdk/bin/prospero-cmake -B build-ps5 -DCMAKE_BUILD_TYPE=Release
cmake --build build-ps5 -j
PS5_HOST=<your-ps5-ip> ./scripts/deploy_ps5.sh
```

## License

PS5Filer is licensed under **GPL-3.0**. Bundled Liberation fonts are licensed under the **SIL Open Font License 1.1** (see `THIRD_PARTY_LICENSES.txt`).
