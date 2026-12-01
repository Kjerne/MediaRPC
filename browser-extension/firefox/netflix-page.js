// Chrome / Edge only (manifest "world": "MAIN"): runs in Netflix's own page context.
// Content scripts there live in an isolated world and cannot see window.netflix
// (Firefox reaches it through wrappedJSObject instead, so Firefox never loads this).
// Once a second it resolves the playing episode to {season, episode} and leaves the
// answer on <html data-mrpc-se="5|21">, which netflix.js reads. Empty = not a show.
(function () {
  const ATTR = "data-mrpc-se";
  let lastId = null;
  let lastValue = "";

  function resolve() {
    try {
      const vp = window.netflix.appContext.state.playerApp.getState().videoPlayer;
      const vm = vp.videoMetadata;
      const key = Object.keys(vm)[0];
      if (!key) return "";
      const video = vm[key]._metadataObject.video;
      if (video.type !== "show") return "";
      const curId = video.currentEpisode;
      if (curId === lastId) return lastValue;
      let value = "";
      for (const s of video.seasons || []) {
        const idx = (s.episodes || []).findIndex((e) => e.id === curId);
        if (idx >= 0) {
          value = `${s.seq}|${idx + 1}`;
          break;
        }
      }
      lastId = curId;
      lastValue = value;
      return value;
    } catch (_) {
      return ""; // no player on this page, or Netflix internals moved
    }
  }

  setInterval(() => {
    const value = resolve();
    const root = document.documentElement;
    if (root.getAttribute(ATTR) !== value) root.setAttribute(ATTR, value);
  }, 1000);
})();
