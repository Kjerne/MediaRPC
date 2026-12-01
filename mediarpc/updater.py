"""Update check and one-click update from GitHub Releases (same scheme as F1DockTimers).

* Check: GET https://api.github.com/repos/<repo>/releases (public, no account) and take
  the newest stable release, whether or not GitHub marks it "Latest".
  Once ~30 s after start and then daily, plus "Check for updates" in the tray.
* Install (frozen exe only): download MediaRPC-<ver>.exe from the release, verify its
  SHA-256 against the digest GitHub publishes for the asset, then a small helper
  script waits for this process to exit, swaps the new exe over the running one
  (same path and name, so .env / silage_auth.json next to it and the Start-with-
  Windows entry keep working) and starts it again.
* Running from source: just open the release page.
* 1.x -> 2.x (the C++/Qt rewrite, shipped as an installer, not a single exe):
  download MediaRPC-<ver>-setup.exe (same GitHub SHA-256 check), copy this copy's
  settings to %APPDATA%\\MediaRPC (where the installed 2.x reads them), drop this
  exe's Start-with-Windows entry (the installer adds its own when ticked), run the
  installer visibly and quit. Anything missing or failing opens the release page.
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser

from . import rt
from .version import REPO, USER_AGENT, VERSION

# The release list, not just "Latest": 2.0 is published without the Latest mark at
# first (so 1.0.1 / 1.0.2, which only read Latest, step through 1.0.3), and 1.0.3+
# still has to find it.
API_RELEASES = f"https://api.github.com/repos/{REPO}/releases?per_page=30"
RELEASES_PAGE = f"https://github.com/{REPO}/releases"   # not /latest: 2.0 may not carry that mark
CHECK_EVERY_S = 24 * 3600
FIRST_CHECK_S = 30
MAX_DOWNLOAD = 200 * 1024 * 1024
# Release files may only come from GitHub's own hosts.
DOWNLOAD_HOSTS = ("github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com")

latest = None          # parsed release dict when a newer version exists
installing = False
_lock = threading.Lock()


def parse_version(text):
    """"v1.0.3" / "1.0.3" -> (1, 0, 3); None for anything else (e.g. pre-release tags)."""
    m = re.fullmatch(r"[vV]?(\d{1,4})\.(\d{1,4})\.(\d{1,4})", str(text or "").strip())
    return tuple(int(g) for g in m.groups()) if m else None


def is_newer(remote, local=VERSION):
    r, l = parse_version(remote), parse_version(local)
    return bool(r and l and r > l)


def pick_asset(release):
    """The MediaRPC-<ver>.exe asset of a release, with url, size and sha256."""
    ver = parse_version(release.get("tag_name"))
    if ver is None:
        return None
    # The file must carry the release's own version, otherwise the "new" app would
    # report an older version and the update would be offered forever.
    expected = "MediaRPC-" + ".".join(str(n) for n in ver) + ".exe"
    for a in release.get("assets") or []:
        if not isinstance(a, dict) or a.get("name") != expected:
            continue
        digest = str(a.get("digest") or "")
        sha = digest[7:].lower() if digest.startswith("sha256:") else ""
        url = str(a.get("browser_download_url") or "")
        if not re.fullmatch(r"[0-9a-f]{64}", sha) or not url.startswith("https://github.com/"):
            return None
        return {"name": expected, "url": url, "size": int(a.get("size") or 0), "sha256": sha}
    return None


def is_major_upgrade(remote, local=VERSION):
    """True for 1.x -> 2.x and later: the C++ rewrite ships as an installer."""
    r, l = parse_version(remote), parse_version(local)
    return bool(r and l and r[0] >= 2 and r[0] > l[0])


def pick_setup(release):
    """The MediaRPC-<ver>-setup.exe asset of a 2.x release, like pick_asset."""
    ver = parse_version(release.get("tag_name"))
    if ver is None:
        return None
    expected = "MediaRPC-" + ".".join(str(n) for n in ver) + "-setup.exe"
    for a in release.get("assets") or []:
        if not isinstance(a, dict) or a.get("name") != expected:
            continue
        digest = str(a.get("digest") or "")
        sha = digest[7:].lower() if digest.startswith("sha256:") else ""
        url = str(a.get("browser_download_url") or "")
        if not re.fullmatch(r"[0-9a-f]{64}", sha) or not url.startswith("https://github.com/"):
            return None
        return {"name": expected, "url": url, "size": int(a.get("size") or 0), "sha256": sha}
    return None


def newest_release(releases, local=VERSION):
    """The newest stable release newer than `local` from a /releases list, or None.
    Drafts, pre-releases and tags that aren't plain x.y.z are skipped."""
    best, best_ver = None, None
    for rel in releases if isinstance(releases, list) else []:
        if not isinstance(rel, dict) or rel.get("draft") or rel.get("prerelease"):
            continue
        ver = parse_version(rel.get("tag_name"))
        if ver is None or not is_newer(rel.get("tag_name"), local):
            continue
        if best_ver is None or ver > best_ver:
            best, best_ver = rel, ver
    return best


def _headers():
    return {"User-Agent": USER_AGENT, "Accept": "application/vnd.github+json",
            "X-GitHub-Api-Version": "2022-11-28"}


def check(manual=False):
    """Query GitHub. Sets `latest` and notifies; manual=True also reports 'up to date'."""
    global latest
    from . import tray
    try:
        r = rt.http.get(API_RELEASES, headers=_headers(), timeout=15)
    except Exception as e:
        rt.log(f"[Update] check failed: {e}")
        if manual:
            tray.notify("Couldn't reach GitHub to check for updates.")
        return
    if r.status_code != 200:
        rt.log(f"[Update] check HTTP {r.status_code}")
        if manual:
            tray.notify("No release published yet." if r.status_code == 404
                        else f"Couldn't reach GitHub ({r.status_code}).")
        return
    try:
        data = newest_release(r.json()) or {}
    except ValueError:
        data = {}
    tag = str(data.get("tag_name") or "")
    if not data or not is_newer(tag):
        latest = None
        if manual:
            tray.notify(f"You're up to date (v{VERSION}).")
        return
    ver = ".".join(str(n) for n in parse_version(tag))
    page = str(data.get("html_url") or "")
    latest = {"version": ver, "raw": data,
              "url": page if page.startswith(f"https://github.com/{REPO}/") else RELEASES_PAGE}
    rt.log(f"[Update] v{ver} available (running v{VERSION})")
    tray.refresh_menu()
    if is_major_upgrade(tag):
        tray.notify(f"MediaRPC {ver} is here: a rewritten app that is faster and lighter, with a Now Playing "
                    "panel. Use \"Install update\" in the tray menu; your settings carry over.")
    else:
        tray.notify(f"MediaRPC v{ver} is available. Use \"Install update\" in the tray menu.")


def check_loop():
    """Background thread: first check shortly after start, then daily."""
    if not rt.UPDATE_CHECK_ENABLED:
        return
    time.sleep(FIRST_CHECK_S)
    while rt.running:
        check(manual=False)
        for _ in range(CHECK_EVERY_S // 10):
            if not rt.running:
                return
            time.sleep(10)


def _pick(release):
    """(asset, is_setup) for this release: the 2.x installer or the 1.x exe."""
    if is_major_upgrade(release.get("tag_name")):
        return pick_setup(release), True
    return pick_asset(release), False


def can_install():
    return getattr(sys, "frozen", False) and latest is not None and _pick(latest["raw"])[0] is not None


def _download(asset):
    """Download and SHA-256-check an asset into %TEMP%\\MediaRPC-update. Path, or None
    after telling the user (and opening the release page where that helps)."""
    from . import tray
    if asset["size"] > MAX_DOWNLOAD:
        tray.notify("The update download is unexpectedly large; not installing.")
        return None
    tray.notify(f"Downloading MediaRPC v{latest['version']}...")
    folder = os.path.join(tempfile.gettempdir(), "MediaRPC-update")
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, asset["name"])
    h = hashlib.sha256()
    size = 0
    with rt.http.get(asset["url"], headers={"User-Agent": USER_AGENT}, stream=True, timeout=60) as r:
        host = (r.url.split("/")[2] if "://" in r.url else "").lower()
        if r.status_code != 200 or not any(host == d or host.endswith("." + d) for d in DOWNLOAD_HOSTS):
            tray.notify("The update download failed; opening the release page.")
            webbrowser.open(latest["url"])
            return None
        with open(target, "wb") as f:
            for chunk in r.iter_content(1 << 20):
                size += len(chunk)
                if size > MAX_DOWNLOAD:
                    raise IOError("download too large")
                h.update(chunk)
                f.write(chunk)
    if h.hexdigest() != asset["sha256"]:
        os.remove(target)
        tray.notify("The update doesn't match GitHub's published checksum; not installing.")
        return None
    return target


def install():
    """Download, verify and swap in the latest release. Runs on its own thread."""
    global installing
    with _lock:
        if installing or latest is None:
            return
        installing = True
    try:
        asset, is_setup = _pick(latest["raw"])
        if not getattr(sys, "frozen", False) or asset is None:
            webbrowser.open(latest["url"])
            return
        target = _download(asset)
        if not target:
            return
        if is_setup:
            _hand_over_to_setup(target)
        else:
            _swap_and_restart(target)
    except Exception as e:
        rt.log(f"[Update] install failed: {e}")
        tray.notify("Update failed; opening the release page.")
        webbrowser.open(latest["url"])
    finally:
        installing = False


def carry_settings_to_appdata():
    """Copy this copy's settings to %APPDATA%\\MediaRPC, where the installed 2.x reads
    them. A different file already there is kept as <name>.pre-2.0.bak. Returns the
    copied names."""
    from . import config
    src = config.settings_dir()
    dst = config.APPDATA_DIR
    if os.path.normcase(os.path.abspath(src)) == os.path.normcase(os.path.abspath(dst)):
        return []   # already there
    os.makedirs(dst, exist_ok=True)
    copied = []
    for name in config.CARRY_FILES:
        s, d = os.path.join(src, name), os.path.join(dst, name)
        if not os.path.isfile(s):
            continue
        if os.path.isfile(d):
            with open(s, "rb") as a, open(d, "rb") as b:
                if a.read() == b.read():
                    continue
            bak = d + ".pre-2.0.bak"
            if os.path.exists(bak):
                os.remove(bak)
            os.replace(d, bak)
        shutil.copy2(s, d)
        copied.append(name)
    return copied


def _drop_own_autostart():
    """Remove the Start-with-Windows value if it points at THIS exe, so the old app
    doesn't start next to 2.x when the installer's "Start with Windows" is unticked
    (the installer writes the same value name again when it is ticked)."""
    try:
        import winreg
        key = r"Software\Microsoft\Windows\CurrentVersion\Run"
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key, 0, winreg.KEY_READ | winreg.KEY_SET_VALUE) as k:
            cmd, _ = winreg.QueryValueEx(k, "MediaRPC")
            m = re.match(r'\s*"([^"]+)"|\s*(\S+)', str(cmd))
            exe = (m.group(1) or m.group(2)) if m else ""
            if os.path.normcase(os.path.abspath(exe)) == os.path.normcase(os.path.abspath(sys.executable)):
                winreg.DeleteValue(k, "MediaRPC")
                return True
    except OSError:
        pass
    return False


def _hand_over_to_setup(setup_exe):
    """1.x -> 2.x: carry settings, drop our autostart, start the installer, quit."""
    from . import tray
    copied = carry_settings_to_appdata()
    rt.log(f"[Update] 2.x installer: carried {', '.join(copied) or 'nothing (already in AppData)'}")
    if _drop_own_autostart():
        rt.log("[Update] removed the 1.x Start-with-Windows entry (the installer adds its own)")
    # Visible install (no /SILENT): the user sees the new app being installed and picks
    # its options. Start it detached so it outlives us, then quit to free the port.
    flags = getattr(subprocess, "DETACHED_PROCESS", 0) | getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0)
    subprocess.Popen([setup_exe], creationflags=flags, close_fds=True, cwd=os.path.dirname(setup_exe))
    rt.log(f"[Update] started the MediaRPC {latest['version']} installer; quitting 1.x")
    tray.notify(f"Installing MediaRPC {latest['version']}. This version closes now; "
                "you can delete the old MediaRPC.exe afterwards.")
    time.sleep(1.5)   # let the notification show
    tray.quit_app(rt.icon_ref, None)


def _swap_and_restart(new_exe):
    """Hand over to a helper script that replaces this exe once we've exited."""
    from . import tray
    old = sys.executable
    # One-file builds run as bootloader (parent) + Python (child); both hold the exe.
    pids = {os.getpid(), os.getppid()}
    waits = "\n".join(
        f':w{p}\ntasklist /FI "PID eq {p}" 2>nul | find "{p}" >nul && (timeout /t 1 /nobreak >nul & goto w{p})'
        for p in pids)
    script = os.path.join(os.path.dirname(new_exe), "apply-update.cmd")
    with open(script, "w", encoding="utf-8") as f:
        f.write(f"""@echo off
{waits}
set n=0
:mv
move /y "{new_exe}" "{old}" >nul 2>&1 && goto run
set /a n+=1
if %n% lss 30 (timeout /t 1 /nobreak >nul & goto mv)
:run
start "" "{old}"
del "%~f0"
""")
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0) | getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0)
    subprocess.Popen(["cmd", "/c", script], creationflags=flags, close_fds=True)
    rt.log(f"[Update] installing v{latest['version']}; restarting")
    tray.quit_app(rt.icon_ref, None)
