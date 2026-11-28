<!--
SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
SPDX-License-Identifier: GPL-3.0-or-later
-->

# ZENCHII 0.2.0

ZENCHII is one Windows x64 desktop application for Nintendo Switch and Nintendo Switch 2 games. The same executable detects the console generation from game metadata; there is no second emulator process or separately branded product.

## Downloads

Download `Zenchii-0.2.0-windows-x86_64.zip` and `Zenchii-0.2.0-windows-x86_64.zip.sha256` from the [v0.2.0 release](https://github.com/zenchii-dev/Zenchii/releases/tag/v0.2.0). Verify the checksum before extracting.

ZENCHII is built on open-source emulator work and is distributed under GPL-3.0-or-later. It is an independent project and is not affiliated with, endorsed by, or sponsored by Nintendo.

## What this release includes

- A single `Zenchii.exe` executable for both console generations.
- A local game library with directory scanning, search, game details, and play time.
- Directories and configuration pages backed by the existing emulator functionality.
- ZENCHII visual identity, About dialog, and release notes.
- Verified and transactional in-app updates with automatic rollback after a failed startup.
- Interface fixes for fullscreen gameplay and dialog visibility.
- User-data compatibility with existing profiles; the first-run import is copy-first and non-destructive.

Switch 2 support is experimental. Compatibility varies by game, firmware, drivers, and hardware. Automated tests do not prove that a game boots or renders correctly.

## Requirements and content

- Windows x64 with a Vulkan-capable GPU and current graphics drivers.
- Games, keys, firmware, and system files are not included. Supply only files you are lawfully permitted to use.
- A portable `user/` folder beside the executable takes priority. Otherwise the existing profile under `%APPDATA%\lichii` is used unchanged. Do not rename or delete that folder; ZENCHII reads and preserves it.

Extract the complete release archive before launching `Zenchii.exe`. Do not run the executable from inside the ZIP file.

## Existing saves and settings

ZENCHII does not move, merge, or delete existing user data. On first non-portable launch, the import wizard can copy a detected emulator profile into ZENCHII while keeping the original. Existing ZENCHII data is retained in backup directories. If an import is interrupted, the next launch offers recovery. Choose **Keep Old Data** when you want the source profile left untouched.

## Privacy and network features

The in-app updater is included, but automatic updates are not active in this build. When enabled for a signed release, it verifies release metadata and archives before installation. Community compatibility reporting is disabled in this build. Artwork lookup, mods, and multiplayer use their existing opt-in settings only. No games, keys, firmware, logs, or crash dumps are included in the release package.

Before posting any log, bug bundle, trace, or crash dump, review it for personal information and game data.

## Building

Use CMake, Ninja, MSVC x64, and Qt 6.8.3. A clean release configuration includes the updater and disables compatibility reporting:

```text
cmake -S . -B build/release-0.2.0 -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DENABLE_QT=ON -DENABLE_QT_TRANSLATION=OFF -DENABLE_UPDATE_CHECKER=ON ^
  -DZENCHII_COMPATIBILITY_REPORTING=OFF -DBUILD_TESTING=ON -DLICHII_TESTS=ON ^
  -DDYNARMIC_TESTS=OFF -DENABLE_DEBUG_TOOLS=OFF -DLICHII_CMD=OFF ^
  -DLICHII_ROOM=OFF -DLICHII_ROOM_STANDALONE=OFF -DLICHII_USE_BUNDLED_QT=OFF ^
  -DLICHII_BUILD_TAG=v0.2.0 -DLICHII_BUILD_PLATFORM=windows-x86_64 ^
  -DQt6_DIR=<Qt>/lib/cmake/Qt6 -DCMAKE_PREFIX_PATH=<Qt> ^
  -DLICHII_USE_BUNDLED_SDL3=ON -DVulkanHeaders_FORCE_BUNDLED=ON ^
  -DVulkanUtilityLibraries_FORCE_BUNDLED=ON -DUSE_DISCORD_PRESENCE=OFF ^
  -DUSE_CCACHE=OFF -DENABLE_WERROR=OFF
cmake --build build/release-0.2.0 --parallel 2
ctest --test-dir build/release-0.2.0 --output-on-failure
```

The GUI target is `zenchii`; the Windows executable is `Zenchii.exe`. Inherited identifiers in source paths and user-data directory names are retained for compatibility and are not product names.

## License and notices

ZENCHII is GPL-3.0-or-later. Inherited GPL-2.0-or-later components and other third-party obligations remain in force. See [LICENSE.txt](LICENSE.txt), [LICENSES/](LICENSES/), [.reuse/dep5](.reuse/dep5), and per-file SPDX headers. A readable summary is in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

---

### ☕ Support Zenchii

Enjoying the project? You can support Zenchii's development on Ko-fi. Every bit of support means a lot! ❤️

[**Support Zenchii on Ko-fi ☕**](https://ko-fi.com/zenchii)
