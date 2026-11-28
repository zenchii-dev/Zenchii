<!--
SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
SPDX-License-Identifier: GPL-3.0-or-later
-->

# ZENCHII User Guide

ZENCHII 0.2.0 is one Windows x64 application for Nintendo Switch and Nintendo Switch 2 games.

## Start

1. Extract the entire release archive to a folder you can write to.
2. Launch `Zenchii.exe`.
3. Open **Library** and choose **Add Game Directory**.
4. Select a folder containing game dumps, NUP packages, or loose game directories that you are lawfully permitted to use.
5. Select a game and start it. The same executable handles both console generations.

Keys and firmware are user-supplied. ZENCHII warns when a game may require firmware, but only you can decide whether your files are permitted.

## Navigation

- **Library** — add folders, scan games, search, view details, and launch titles.
- **Directories** — view configured content and data locations.
- **Configuration** — graphics, audio, input, network, and system settings.
- **Help & Info** — About Zenchii, dependencies, log locations, and bug reporting.

## Data safety

A portable `user/` folder beside `Zenchii.exe` takes priority. Otherwise the existing profile under `%APPDATA%\lichii` is used. ZENCHII does not relocate, merge, or delete it. The first-run import wizard copies by default and keeps the source profile unchanged. Existing destination data is retained in backup directories.

## Known limits

Switch 2 support is experimental. Some games may not boot, render correctly, or run at a stable frame rate. Rendering errors, shader-compile stalls, and crashes remain possible. Compatibility depends on the game dump, firmware, drivers, and host hardware.

## Privacy

The public build includes an updater, but automatic updates are not active in this build. When enabled for a signed release, it verifies updates before installing them. Community compatibility reporting is disabled. Network-backed features such as artwork lookup, mods, and multiplayer are opt-in. Review logs and diagnostic bundles for personal information before sharing them.

## License

GPL-3.0-or-later. See `LICENSE.txt`, `LICENSES/`, `.reuse/dep5`, and `THIRD_PARTY_NOTICES.md` in the release archive. Nintendo trademarks are the property of Nintendo; ZENCHII is not affiliated with Nintendo.
