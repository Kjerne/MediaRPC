<p align="center">
  <img src="MediaRPC-Banner.png" alt="MediaRPC" width="100%" />
</p>

# MediaRPC

Discord Rich Presence for your media, from one small Windows tray app. Shows what you're
watching with title, episode, live progress bar, poster art, ratings and buttons.

| Source | How it's read |
|---|---|
| **Emby** | Live WebSocket feed of your own session (browsing too). |
| **Plezy** | Straight from Plezy's mpv player; Plex and Emby backends, no server-owner token needed. |
| **Silo app (Silage)** | From your Silo server's sessions, after a one-time sign-in code. |
| **Netflix and Disney+ apps** | The Microsoft Store apps, from Windows media controls and the app window. No extension. |
| **Browser** | Netflix, Disney+, TV 2 Play and Silo in Firefox through the MediaRPC Browser Bridge add-on. |

When several play at once: **Emby → Plezy → Silo app → Browser → Netflix / Disney+ apps → Emby browsing**.

MediaRPC 2.0 is a rewrite in C++ and Qt: it starts in about 0.6 s and uses around 4 MB of
memory while idle (Task Manager).

<p align="center">
  <img src="docs/screenshots/presence.png" alt="Discord presence: National Lampoon's Christmas Vacation (1989), Comedy, 7.2, progress bar, Letterboxd and Serializd buttons" width="420" />
</p>
<p align="center">
  <img src="docs/screenshots/panel.png" alt="Now Playing panel" width="360" />
  <img src="docs/screenshots/settings.png" alt="Settings window" width="460" />
</p>

---

## Features

- **Discord presence** with `Watching <title>`, episode `S1 E2 - Title`, live progress bar,
  play/pause icon, poster and rating.
- **Now Playing panel**: left-click the tray icon. Your Discord avatar with a status dot
  (red Discord closed, green online, accent when your presence is live, grey when held),
  what's showing and its progress. Optional source dots show which sources are running.
- **Taskbar pill** (optional): a small playback strip that docks on the taskbar.
- **Settings window** with **Basic** and **Advanced** modes. Basic: Discord, Sources, Look,
  General. Advanced adds Metadata, Images, Tuning, Panel & pill and Debug.
- **Presence text templates**: write your own two lines with tokens like `{title}`,
  `{year}`, `{episode}`, `{episode_title}`, `{season}`, `{series}`, `{rating}`,
  `{official_rating}`, `{genres}`, `{runtime}`, `{service}`, `{state}`, per source or for
  all. A live preview shows a playing item, a movie or a show.
- **Show on Discord per service**: keep a service in the panel but off Discord.
- **Ratings** from Emby, TMDB and OMDb/IMDb in the order you choose; **posters** re-hosted
  on your Zipline instance or ImgBB, cached so each poster uploads once.
- **Buttons**: Letterboxd, Serializd, Trakt, IMDb / TMDB links, or your own.
- **Light on your PC**: sources that can't show (a higher one is playing, or their app is
  closed) poll slower or pause.
- **Signed updates**: MediaRPC checks GitHub once a day and only installs a release whose
  checksums are signed with the MediaRPC release key.
- **Troubleshooting**: tray menu **Toggle console** (live log), **Debug logging**, and
  **Open settings folder** (log, crash log, settings).

---

## Download and install

1. Download **`MediaRPC-x.y.z-setup.exe`** from the newest 2.x release on the
   [releases page](https://github.com/Kjerne/MediaRPC/releases) and run it.
   It installs for your user only (no admin rights) to
   `%LOCALAPPDATA%\Programs\MediaRPC`. Options: **Start with Windows**, desktop shortcut.
2. The installer isn't code-signed, so SmartScreen may say "Windows protected your PC":
   **More info**, then **Run anyway**.
3. No installer wanted? Take **`MediaRPC-x.y.z-portable.zip`** instead, unzip it anywhere
   and run `MediaRPC.exe`; with a `.env` next to it, everything stays in that folder.
   Portable copies tell you about updates but don't install them themselves.
4. On first start, Settings opens if something required is missing (your Discord
   application ID, and Emby details if you use Emby).

You need a Discord application ID from the
[developer portal](https://discord.com/developers/applications). TMDB and OMDb keys, and
a Zipline instance or ImgBB key, are optional but give posters and ratings.

Settings are stored as `.env` in `%APPDATA%\MediaRPC` (a `.env` next to `MediaRPC.exe`
still wins: portable mode).

### Upgrading from 1.x

- **On 1.0.0 or newer**: click **Install update** in the tray menu. 1.0.0 to 1.0.2 first
  update to 1.0.3; then **Install update** once more downloads the installer, checks it,
  moves your settings to `%APPDATA%\MediaRPC`, closes the old version and opens the
  installer.
- **On an older build** (no **Install update** in the tray menu): quit the old MediaRPC, run the setup, then delete the old
  `MediaRPC.exe`. Settings in `%APPDATA%\MediaRPC` are found automatically; a `.env` kept
  next to the old exe can be brought over with **Settings > General > Import old settings**.

### Checking a download

Each release has `SHA256SUMS.txt`, its signature `SHA256SUMS.txt.sig`, and a GitHub build
attestation:

```
gh attestation verify MediaRPC-x.y.z-setup.exe --repo Kjerne/MediaRPC
```

---

## Setting up the sources

Every source has a card under **Settings > Sources** with an on/off switch, a status dot
and (where it makes sense) a **Test** button.

### Emby

Fill in the server address and sign in from the Emby card. Or, by hand: open the Emby
web client, press `F12` and run this in the console:

```js
({ userId: ApiClient._serverInfo.UserId, token: ApiClient.accessToken() })
```

`token` goes in **Access token**, `userId` in **User ID**.

### Plezy

Plex only shows live sessions to the server owner, so MediaRPC reads Plezy's mpv player.
In **Plezy > Settings > mpv config** add:

```
input-ipc-server=\\.\pipe\plezympv
```

Restart Plezy. Works for Plex and Emby backends (switch each on or off in the Plezy card).

### Silo app (Silage)

Start Silage and play something. The first time, MediaRPC shows a sign-in code: approve
it in your Silo web UI. The server is found from Silage automatically.

### Netflix and Disney+ apps (Microsoft Store)

Nothing to set up. Both Store apps are web apps that Windows reports to its media
controls; MediaRPC reads what's playing from there and from the app window, then looks
the title up on Netflix's or Disney+'s public pages for the show, season and episode.
Turn either one off in the **Netflix and Disney+ apps** card.

### Browser (Firefox add-on)

Install **[MediaRPC Browser Bridge](https://addons.mozilla.org/en-US/firefox/addon/mediarpc-browser-bridge/)**
from Mozilla Add-ons. It sends Netflix, Disney+, TV 2 Play and Silo playback to the app
at `http://127.0.0.1:5678` (`BRIDGE_PORT`; change both sides together, the add-on's under
**Advanced > Bridge port**).

The toolbar popup shows your Discord status, what's being sent, and:

- **Presence**: pause/resume everything (**Alt+Shift+P**). The icon shows `II` while
  paused and `!` when the app isn't reachable.
- **Services**: Netflix, Disney+, TV 2 Play, Silo on/off.
- **Show browsing** and **Clear when paused for** (5 min to 1 hour).
- **Silo** hosts that don't start with `silo.` go under **Advanced > Extra Silo hosts**.

A service shows only when both the add-on and the app allow it.

For a quick test of local changes: `about:debugging#/runtime/this-firefox` >
**Load Temporary Add-on** > `browser-extension/firefox/manifest.json` (removed when Firefox
closes). `browser-extension/build.ps1` builds the upload zip.

---

## Configuration

Everything in Settings is a key in `.env`; see [`.env.example`](.env.example). Some highlights:

- **Sources**: `EMBY_ENABLED`, `PLEZY_ENABLED` (+ `PLEZY_PLEX_ENABLED`, `PLEZY_EMBY_ENABLED`),
  `SILAGE_ENABLED`, `STORE_APPS_ENABLED` (+ `NETFLIX_APP_ENABLED`, `DISNEY_APP_ENABLED`),
  `BRIDGE_ENABLED` (+ `NETFLIX_ENABLED`, `DISNEY_ENABLED`, `TV2_ENABLED`, `SILO_ENABLED`).
- **Discord**: `DISCORD_HIDE=netflix,disney` keeps those services off Discord;
  `TPL_DETAILS` / `TPL_STATE` (and `TPL_<SOURCE>_DETAILS` / `_STATE`) are the templates.
- **Ratings and buttons**: `RATING_ORDER=emby,tmdb,omdb,critic`,
  `RPC_BUTTONS=letterboxd,serializd` (also `trakt`, `imdb`, `tmdb`, `Label|https://url`).
- **Panel**: `PANEL_SOURCE_DOTS`, `PILL_ENABLED`, `PILL_AUTO_DOCK`, `PILL_STYLE`.
- **Other**: `UPDATE_CHECK`, `BROWSING_ENABLED`, `AUTO_PAUSE_WHEN_CLOSED`, `DEBUG`.

---

## Build from source

Needs Windows, Visual Studio 2022 (C++ workload) and Qt 6.8.3 `msvc2022_64`
(`QT_ROOT_DIR` overrides `C:\Qt\6.8.3\msvc2022_64`).

```
cd CPort
build.bat Release build-release     # -> build-release\MediaRPC.exe + Qt DLLs
installer\build-installer.ps1       # -> MediaRPC-x.y.z-setup.exe (Inno Setup 6)
```

### Releasing (maintainers)

1. Bump `MRPC_VERSION_STR` in `CPort/src/version.h` and commit.
2. Push a tag: `git tag v2.0.1 && git push origin v2.0.1`. GitHub Actions builds the
   setup, `SHA256SUMS.txt` and the build attestation, and attaches them to the release.
3. Sign the checksums on your own PC (the key never leaves it):
   `powershell -ExecutionPolicy Bypass -File CPort\tools\sign-release.ps1 -Version 2.0.1 -Upload`.
   Until `SHA256SUMS.txt.sig` is on the release, the in-app updater won't install it.

---

## Credits

Made by **Kjerne**. Licensed under the [MIT License](LICENSE).
