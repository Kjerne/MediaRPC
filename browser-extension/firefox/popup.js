// Toolbar popup: edits settings in storage (the background page reacts via
// storage.onChanged) and shows live status fetched from the background page.

const REFRESH_MS = 2000;

const HIDDEN_REASONS = {
  "paused": "Hidden: presence paused",
  "service-off": "Hidden: service turned off",
  "browsing-off": "Hidden: browsing is off",
  "auto-cleared": "Hidden: paused too long"
};

let settings = mergeSettings(null);

const $ = (id) => document.getElementById(id);

function serviceLabel(id) {
  const s = SERVICES.find((x) => x.id === id);
  return s ? s.label : id;
}

function buildServiceRows() {
  const box = $("services");
  for (const svc of SERVICES) {
    const row = document.createElement("label");
    row.className = "row";
    const name = document.createElement("span");
    name.className = "row-title";
    name.textContent = svc.label;
    const input = document.createElement("input");
    input.type = "checkbox";
    input.className = "switch";
    input.id = `svc-${svc.id}`;
    input.addEventListener("change", () => {
      update({ services: { ...settings.services, [svc.id]: input.checked } });
    });
    row.append(name, input);
    box.append(row);
  }
}

function renderSettings() {
  $("enabled").checked = !settings.paused;
  for (const svc of SERVICES) {
    $(`svc-${svc.id}`).checked = settings.services[svc.id] !== false;
  }
  $("showBrowsing").checked = Boolean(settings.showBrowsing);
  $("autoClear").value = String(settings.autoClearPausedMin || 0);
  // Don't clobber a field the user is typing in.
  if (document.activeElement !== $("bridgePort")) {
    $("bridgePort").value = settings.bridgePort;
  }
  if (document.activeElement !== $("siloHosts")) {
    $("siloHosts").value = settings.siloHosts.join(", ");
  }
}

// ---------------------------------------------------------------------------
// Discord-style status chip
// ---------------------------------------------------------------------------

// Pure mapping from the app's /status answer to what the chip shows.
//   app:  { reachable: bool, data: parsed /status JSON or null }
//   opts: { extPaused: bool, tabService: "netflix" | "disney" | "tv2" | "silo" | "" }
// Returns { kind, label, line, user, tooltip }. kind is one of
// "down" | "discord-off" | "online" | "live" | "held" | "legacy" | "legacy-paused".
// Apps without the 2.x fields (Python 1.x) get the old Connected / Paused chip.
function presenceView(app, opts) {
  const o = opts || {};
  const data = app && app.data && typeof app.data === "object" ? app.data : null;
  const info = data && data.app && typeof data.app === "object" ? data.app : null;
  const tooltip = info
    ? `${info.name || "MediaRPC"} ${info.version || ""}${info.build ? ` (${info.build})` : ""}`.replace(/\s+/g, " ").trim()
    : "";
  if (!app || !app.reachable) {
    return { kind: "down", label: "App not running", line: "", user: null, tooltip: "MediaRPC is not answering" };
  }
  const dc = data && data.discord && typeof data.discord === "object" ? data.discord : null;
  if (!dc) {
    return o.extPaused
      ? { kind: "legacy-paused", label: "Paused", line: "", user: null, tooltip }
      : { kind: "legacy", label: "Connected", line: "", user: null, tooltip };
  }
  const user = dc.user && typeof dc.user === "object" && dc.user.name ? dc.user : null;
  const shown = data.shown && typeof data.shown === "object" ? data.shown : null;
  const statusLine = typeof dc.statusLine === "string" ? dc.statusLine : "";
  const view = (kind, label, line) => ({ kind, label, line, user, tooltip });

  if (!dc.connected || dc.state === "offline") {
    return view("discord-off", "Discord offline", statusLine || "Discord not connected");
  }
  if (dc.state === "held") {
    if (shown && shown.hidden) {
      return view("held", "Held", `Hidden from Discord (${shown.service || "this source"})`);
    }
    return view("held", "Held", "Presence paused in MediaRPC");
  }
  if (dc.state === "live") {
    const thisTab = Boolean(shown && shown.source === "browser" && o.tabService &&
      String(shown.serviceKey || "").toLowerCase() === o.tabService);
    let line = statusLine;
    if (shown && shown.details) {
      line = `${shown.paused ? "Paused: " : "Watching "}${shown.details}`;
    }
    return view("live", thisTab ? "Live: this tab" : "Live", line || "Watching");
  }
  return view("online", "Connected", o.extPaused ? "Online (extension paused)" : "Online, nothing shown");
}

const CHIP_CLASS = {
  "down": "dc-dnd",
  "discord-off": "dc-idle",
  "online": "dc-online",
  "live": "dc-live",
  "held": "dc-held",
  "legacy": "ok",
  "legacy-paused": "paused"
};

// Only Discord's CDN is loaded as an avatar; anything else shows the initial.
function safeAvatar(url) {
  return typeof url === "string" && /^https:\/\/cdn\.discordapp\.com\//.test(url) ? url : "";
}

function renderPresence(view) {
  const pill = $("app-status");
  pill.className = `pill ${CHIP_CLASS[view.kind] || ""}`;
  $("app-status-text").textContent = view.label;
  pill.title = [view.line, view.tooltip].filter(Boolean).join("\n");

  const box = $("presence");
  // The Discord row appears only when a 2.x app answered.
  const modern = !["down", "legacy", "legacy-paused"].includes(view.kind);
  box.hidden = !modern;
  if (!modern) return;
  box.className = `presence ${CHIP_CLASS[view.kind] || ""}`;
  box.title = view.tooltip;
  const name = view.user ? String(view.user.name) : "Discord";
  $("presence-name").textContent = name;
  $("presence-line").textContent = view.line;
  $("avatar-letter").textContent = name.charAt(0).toUpperCase();

  const img = $("avatar");
  const url = view.user ? safeAvatar(view.user.avatar) : "";
  if (!url) {
    img.hidden = true;
    img.removeAttribute("src");
    $("avatar-letter").hidden = false;
  } else if (img.getAttribute("src") !== url) {
    img.hidden = true;
    $("avatar-letter").hidden = false;
    img.src = url; // load / error listeners (see init) swap image and letter
  }
}

// Which of our services the active tab is on, for "Live: this tab".
async function detectTabService() {
  try {
    const [tab] = await browser.tabs.query({ active: true, currentWindow: true });
    const host = new URL(tab.url).hostname.toLowerCase();
    if (host === "www.netflix.com") return "netflix";
    if (host === "www.disneyplus.com") return "disney";
    if (host === "play.tv2.dk") return "tv2";
    if (host.startsWith("silo.") || settings.siloHosts.includes(host)) return "silo";
  } catch (_) {
    // No usable tab URL (about: pages etc.).
  }
  return "";
}

const STATUS_TIMEOUT_MS = 1500;

// The popup asks the app directly so it gets the full /status body; the
// background page only reports reachable / not reachable.
async function fetchAppStatus() {
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), STATUS_TIMEOUT_MS);
  try {
    const r = await fetch(`${bridgeBase(settings)}/status`, { signal: ctrl.signal, cache: "no-store" });
    if (!r.ok) return { reachable: false, data: null };
    let data = null;
    try {
      data = await r.json();
    } catch (_) {
      // Non-JSON body: the app still counts as running.
    }
    return { reachable: true, data };
  } catch (_) {
    return { reachable: false, data: null };
  } finally {
    clearTimeout(timer);
  }
}

let tabService = "";

function renderStatus(status, app) {
  renderPresence(presenceView(app, { extPaused: settings.paused, tabService }));

  const cur = status.current;
  const title = $("now-title");
  const sub = $("now-sub");
  sub.className = "now-sub";
  if (!cur) {
    title.textContent = "Nothing playing";
    sub.textContent = "";
    return;
  }
  const svc = serviceLabel(cur.service);
  if (cur.mode === "browsing") {
    title.textContent = `Browsing ${svc}`;
    sub.textContent = "";
  } else {
    title.textContent = cur.title || svc;
    sub.textContent = [cur.subtitle, svc, cur.paused ? "Paused" : ""].filter(Boolean).join(" · ");
  }
  if (cur.hidden) {
    sub.className = "now-sub hidden-reason";
    sub.textContent = HIDDEN_REASONS[cur.hidden] || "Hidden";
  }
}

async function refresh() {
  try {
    const [status, app] = await Promise.all([
      browser.runtime.sendMessage({ type: "get-status" }),
      fetchAppStatus()
    ]);
    if (status) {
      settings = mergeSettings(status.settings);
      renderSettings();
      renderStatus(status, app);
    }
  } catch (_) {
    // Background page restarting - next refresh will catch up.
  }
}

async function update(patch) {
  settings = mergeSettings({ ...settings, ...patch });
  renderSettings();
  await saveSettings(settings);
  refresh();
}

// "https://Media.Example.com:8443/watch" -> "media.example.com"
function normalizeHost(value) {
  let v = String(value || "").trim().toLowerCase();
  if (!v) return "";
  v = v.replace(/^[a-z]+:\/\//, "");
  v = v.split("/")[0];
  v = v.replace(/:\d+$/, "");
  return v;
}

function wireInputs() {
  $("enabled").addEventListener("change", (e) => update({ paused: !e.target.checked }));
  $("showBrowsing").addEventListener("change", (e) => update({ showBrowsing: e.target.checked }));
  $("autoClear").addEventListener("change", (e) => update({ autoClearPausedMin: Number(e.target.value) || 0 }));

  $("bridgePort").addEventListener("change", (e) => {
    const port = Math.trunc(Number(e.target.value));
    if (port >= 1 && port <= 65535) {
      update({ bridgePort: port });
    } else {
      e.target.value = settings.bridgePort;
    }
  });

  $("siloHosts").addEventListener("change", (e) => {
    const hosts = [...new Set(e.target.value.split(",").map(normalizeHost).filter(Boolean))];
    update({ siloHosts: hosts });
  });
}

function init() {
  buildServiceRows();
  wireInputs();
  $("avatar").addEventListener("load", () => {
    $("avatar").hidden = false;
    $("avatar-letter").hidden = true;
  });
  $("avatar").addEventListener("error", () => {
    $("avatar").hidden = true;
    $("avatar-letter").hidden = false;
  });
  $("version").textContent = `v${browser.runtime.getManifest().version}`;
  loadSettings().then(async (s) => {
    settings = s;
    renderSettings();
    tabService = await detectTabService();
  });
  refresh();
  // The popup document is destroyed when it closes, so this only polls while open.
  setInterval(refresh, REFRESH_MS);
}

if (typeof module === "object" && module.exports) {
  module.exports = { presenceView, safeAvatar }; // Node unit checks
} else {
  init();
}
