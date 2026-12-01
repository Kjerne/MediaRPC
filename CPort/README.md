# MediaRPC C++/Qt port (CPort)

Experimental port of `mediarpc/` (Python) to C++20 + Qt 6.8, same layout as F1DockTimers.
Reads the same `.env` (next to the exe, else `%APPDATA%\MediaRPC\.env`), logs to
`mediarpc-cport.log` in that folder (crashes: `mediarpc-crash.log`). Version starts at 2.0.0 (`src/version.h`).

**Not released. Nothing from here goes to GitHub until it has been tested by hand.**

## Build

```
build.bat Debug              # -> build\MediaRPC.exe (+ Qt DLLs via windeployqt)
build.bat Debug build-emby   # separate build dir for parallel work
```

Needs VS 2022 and Qt 6.8.3 msvc2022_64 (`QT_ROOT_DIR` overrides the path).
Run only one of Python MediaRPC / this port at a time (both bind the bridge port 5678;
set `BRIDGE_PORT` in the environment to test side by side).

## Layout

| Path | What | Python original |
|---|---|---|
| `src/app/` | config (.env), log + live console, crash log, tray, App loop, ProcessWatcher | rt.py, config.py, tray.py, app.py |
| `src/discord/` | Discord IPC pipe, Presence (rate limit, clear, buttons, hide), templates | discord_rpc.py |
| `src/sources/source.h` | Source interface + self-registration | |
| `src/sources/emby/` | Emby sessions + WebSocket feed + browsing | source_emby.py |
| `src/sources/plezy/` | Plezy mpv pipe + Plex/Emby lookup | source_plezy.py |
| `src/sources/silage/` | Silage pairing + Silo sessions (renders via MediaRenderer) | source_silage.py |
| `src/sources/browser/` | extension bridge (HTTP :5678) + MediaRenderer | source_browser.py |
| `src/sources/storeapps/` | Netflix / Disney+ Store apps: SMTC + UI Automation + public title pages | (new) |
| `src/metadata/` | TMDB/OMDB, image re-hosting | metadata.py, images.py |
| `src/update/` | GitHub updater, signed SHA256SUMS, release key | updater.py + F1DockTimers |
| `src/app/nowplaying.*` | what is shown now, for the UI (App fills it each tick) | |
| `src/ui/uimodule.h` | UI module interface + self-registration (`MRPC_REGISTER_UI`) | |
| `src/ui/panel/` | tray popup "Now Playing" panel + taskbar pill | |
| `src/ui/settings/` | settings window (Basic/Advanced, writes .env), first-run, autostart, CLI flags | ui_settings.py, autostart.py, launcher.py |
| `installer/` | Inno Setup script + build script | |
| `ci/windows-build.yml` | release workflow draft (moves to `.github/workflows/` on release) | |

`Github_Build/README-2.0.md` is the public README for when 2.0 replaces 1.x on GitHub (rename it to README.md then).

## Deliberately not ported

- `source_emby.ws_netflix_guard`: Python closed the Emby WebSocket every 3 s while
  Netflix played, which only forced Emby back onto HTTP reconcile; the source
  priority in App already decides what shows, so the port keeps the feed open.

## Adding a source

New folder under `src/sources/<name>/`, a class deriving `mrpc::Source`, and
`MRPC_REGISTER_SOURCE(Class)` in its .cpp. CMake globs `src/`, so no shared file changes.
Priorities (lower wins): EmbyPlaying 10, Plezy 20, Silage 30, Browser 40, StoreApp 45, EmbyBrowsing 50.
