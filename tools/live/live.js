// Live play, added to the page only when tools/live/serve.py serves it.
//
// Every half second: a new build on disk reloads the page, with the world
// handed to the server first and taken back after the reload; console lines
// sent with send.py run through the game's own console and their reply goes
// back. Nothing is kept in the browser: the world crosses the reload through
// the local server.
(() => {
  let boot = null, restored = false, leaving = false;
  const done = new Set();
  const M = () => window.Module;
  // The page's own flag (shell.html), set once the runtime is up. Module.calledRun
  // is not kept on Module in the optimised build.
  // eslint-disable-next-line no-undef
  const up = () => { try { return !!M() && ready === true; } catch (e) { return false; } };
  const has = (f) => up() && typeof M()[f] === 'function';
  const get = async (p) => {
    const r = await fetch(p, { cache: 'no-store' });
    return r.status === 200 ? r.text() : null;
  };
  const post = (p, body) => fetch(p, { method: 'POST', body });
  const withStr = (s, f) => {
    const p = M().stringToNewUTF8(s);
    try { return f(p); } finally { M()._free(p); }
  };
  const snapshot = () => (has('_dw_snapshot') ? M().UTF8ToString(M()._dw_snapshot()) : '');

  // A reload by hand (F5) carries the world too.
  window.addEventListener('pagehide', () => {
    if (!leaving && up()) navigator.sendBeacon('/state', snapshot());
  });

  async function tick() {
    if (leaving) return;
    const v = await get('/version');
    if (boot === null) boot = v;
    else if (v && v !== boot) {
      leaving = true;
      if (up()) await post('/state', snapshot());
      location.reload();
      return;
    }
    if (!up()) return;
    if (!restored) {
      restored = true;
      const s = await get('/state');
      if (s && has('_dw_restore')) withStr(s, (p) => M()._dw_restore(p));
    }
    const list = JSON.parse((await get('/cmd')) || '[]');
    for (const c of list) {
      if (done.has(c.id)) continue;
      done.add(c.id);
      const out = has('_dw_exec')
        ? withStr(c.text, (p) => M().UTF8ToString(M()._dw_exec(p)))
        : 'FAIL this build has no live hooks';
      await post('/result?id=' + c.id, out);
    }
  }

  let busy = false;
  setInterval(async () => {
    if (busy) return;
    busy = true;
    try { await tick(); } catch (e) { /* server gone: keep playing */ }
    busy = false;
  }, 500);
})();
