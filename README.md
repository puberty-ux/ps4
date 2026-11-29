# Nova Vault (PS4)

**Save, Cheat & File Studio for jailbroken PS4 consoles running GoldHEN.**

Nova Vault is a fork of [Apollo Save Tool](https://github.com/bucanero/apollo-ps4) by Bucanero. It keeps Apollo's save engine and adds game-aware cheats, a full file explorer, network tools and system controls, with a new, cleaner interface.

> Status: **1.0.0, first full build.** It compiles and packages on GitHub; every feature below still needs testing on a real console (see "Needs testing").

## Download

- **Latest release:** [Releases page](https://github.com/puberty-ux/ps4/releases/latest) → `IV0000-NOVA00001_00-NOVAVAULT0000PS4.pkg`
- **Test builds:** every push builds a `.pkg` under the [Actions tab](https://github.com/puberty-ux/ps4/actions) (sign in to GitHub, open a run, download the artifact).

Install the `.pkg` with GoldHEN's Package Installer or any fake-PKG installer. Nova Vault installs next to Apollo; it does not replace it.

## Features

| Section | What it does |
|---|---|
| **Dashboard** | New home screen: sidebar with spring-animated selection, live CPU temperature, PS4 IP, free space and FTP status |
| **Games & Cheats** | Lists installed games with title ID and installed version (patch version wins). Downloads the GoldHEN cheat file for that exact version, turns it on/off, shows the cheat list. Never installs cheats made for another version |
| **Saves** | Apollo's full save engine (resign, unlock, patches, copy, export). Community saves per game; "Install on this PS4" backs up your current save to USB, asks, then installs and resigns |
| **File Explorer** | Copy, cut, paste (with progress), rename, delete, new folder, multi-select, zip, extract zip / 7z / rar, file details, PKG info and install |
| **Network & FTP** | FTP server on port 2122 (off by default, auto-off after 15 idle minutes, asks before first start). FTP client to browse a PC/NAS and download files |
| **Stream** | Step-by-step guides: PS4 screen to PC/phone (GoldHEN Remote Play + chiaki-ng), and PC/NAS media via DLNA |
| **System & Fan** | CPU and SoC temperatures, fan threshold in three modes: factory, auto safety (boosts at 80 C), manual (45-79 C). Never above the factory 79 C |
| **Look** | Dark glass panels, soft shadows, smooth spring animations, new wallpaper, icons and splash; all Apollo screens restyled |

### Needs testing on a console

These use PS4 system calls that can't be tested without hardware:

- Fan threshold (`/dev/icc_fan`) and temperature readings
- PKG install from the File Explorer (`sceAppInstUtil`, uses ShellCore credentials)
- Installed game versions read from `app.db`
- "Install on this PS4" for community saves (backup, then install and resign)
- FTP server with FileZilla / Windows Explorer

### What is and isn't possible

- **Saves by game version:** the Apollo online save database only stores the title ID, not the game version. Nova Vault matches by title ID, shows any version mentioned in the description, and marks the rest "version unknown".
- **Cheats by game version:** GoldHEN cheat files include the version in their name (for example `CUSA00411_01.27.json`), so these are matched exactly.
- **Fan control:** PS4 homebrew can only set the temperature at which the fan speeds up (the threshold). It cannot set fan RPM directly. "Manual" mode is a threshold slider.
- **Streaming the PS4 screen out:** no homebrew captures the screen itself. Nova Vault guides you through GoldHEN's Remote Play enabler plus [chiaki-ng](https://github.com/streetpea/chiaki-ng) on your PC or phone.

## ⚠️ Read before using

Nova Vault always asks before doing anything risky. You should still know:

- **PSN bans:** modified saves, cheats and trophy tools can get your account or console banned if you go online. Stay offline when using them.
- **Saves:** before replacing a save, Nova Vault backs it up to USB (or `/data/fakeusb/` when no USB is connected) and asks you. Community saves may not match your game version and can break your progress.
- **Fan threshold:** a lower threshold means a louder fan and more wear. Setting it above the factory default is blocked. Unplugging the console resets it.
- **FTP and web server:** they expose your PS4's files to your local network without encryption. They are off by default and switch off automatically. Never use them on public Wi-Fi.
- **System files, PKG installs, app database edits:** these can break the home screen or need a database rebuild. Nova Vault backs up `app.db` first.

## Data folders

Same layout as Apollo, except app data lives in `/data/novavault/` instead of `/data/apollo/`. USB layouts (`/mnt/usbX/PS4/APOLLO/`, `/mnt/usbX/PS4/SAVEDATA/<account-id>/`, PS1/PS2/DC folders) are unchanged, so Apollo exports work in Nova Vault. Full details: [upstream README](docs/APOLLO-UPSTREAM-README.md#data-folders).

## Building

The easiest way is to push to GitHub: the workflow in `.github/workflows/build.yml` installs the OpenOrbis toolchain and every library, then builds the `.pkg`.

To release a version: `git tag v1.0.1 && git push --tags`. The release name `Nova Vault v1.0.1` is what the in-app updater looks for, so keep `APOLLO_VERSION` in `include/settings.h` in sync with the tag.

Local builds need the same toolchain and libraries as Apollo; see the [upstream build notes](docs/APOLLO-UPSTREAM-README.md#building).

## Credits

- **[Bucanero](https://github.com/bucanero)** — Apollo Save Tool, apollo-lib, online save database and save patches. Nova Vault is built on his work.
- Apollo's acknowledgements: Dnawrkshp (Artemis), hzh/Team-Alua, Berion (GUI design), flatz, aldostools (Bruteforce Save Data), jimmikaelkael, ShendoXT, Nobody/Wild Light, and all translators.
- **[GoldHEN team](https://github.com/GoldHEN)** and the cheat authors of the GoldHEN Cheat Repository (used from Phase 2, downloaded at runtime).
- **Lapy** — PS4-Xplorer inspired the file explorer's feature set. No PS4-Xplorer code is used (it has no license); the explorer is written from scratch.

## License

Nova Vault is free software under the [GNU General Public License v3.0](LICENSE), the same license as Apollo Save Tool.

Copyright (C) 2020-2026 Damian Parrino (Apollo Save Tool) · Copyright (C) 2026 puberty-ux and contributors (Nova Vault changes).
