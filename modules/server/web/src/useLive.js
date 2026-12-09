import { useCallback, useEffect, useState } from 'react';
import { api, TOKEN } from './api.js';

// Live state from the WebSocket, with REST polling as a fallback while it is down.
export function useLive() {
  const [snap, setSnap] = useState(null); // { s, at }
  const [conn, setConn] = useState('Connecting');
  const [authed, setAuthed] = useState(!!TOKEN);

  const refresh = useCallback(
    () => api('GET', '/api/state').then((r) => {
      if (r.ok) setSnap({ s: r.data, at: Date.now() });
      else if (r.status === 401) setAuthed(false);
    }),
    [],
  );

  useEffect(() => {
    if (!TOKEN) return undefined;
    let ws, poll, timer, dead = false;
    const connect = () => {
      const proto = location.protocol === 'https:' ? 'wss://' : 'ws://';
      ws = new WebSocket(proto + location.host + '/ws?token=' + encodeURIComponent(TOKEN));
      ws.onopen = () => { setConn('Live'); clearInterval(poll); poll = null; };
      ws.onmessage = (e) => { try { setSnap({ s: JSON.parse(e.data), at: Date.now() }); } catch { /* ignore */ } };
      ws.onclose = () => {
        if (dead) return;
        setConn('Reconnecting');
        if (!poll) poll = setInterval(refresh, 3000);
        timer = setTimeout(connect, 2000);
      };
    };
    refresh();
    connect();
    return () => { dead = true; clearInterval(poll); clearTimeout(timer); if (ws) ws.close(); };
  }, [refresh]);

  return { snap, conn: authed ? conn : 'Not connected', authed, refresh };
}
