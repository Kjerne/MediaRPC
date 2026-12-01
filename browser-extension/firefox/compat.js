// One codebase for Firefox (browser.*) and Chrome / Edge / Brave / Opera (chrome.*).
// Chrome MV3 has no `browser` global, but its chrome.* APIs return promises, so
// aliasing is enough for everything this extension uses. In Firefox this is a no-op.
if (typeof globalThis.browser === "undefined" && typeof globalThis.chrome !== "undefined") {
  globalThis.browser = globalThis.chrome;
}
