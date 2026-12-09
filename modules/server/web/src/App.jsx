import { useEffect, useRef, useState } from 'react';
import { api } from './api.js';
import { useLive } from './useLive.js';
import Dashboard from './Dashboard.jsx';
import Journal from './Journal.jsx';
import Settings from './Settings.jsx';
import Cooldown from './Cooldown.jsx';

const CHIP = { ok: 'Guard: clear', protecting: 'Guard: protecting profit', locked: 'Guard: trading paused', trade_limit: 'Guard: trade limit hit' };
const TABS = [['dashboard', 'Trade'], ['journal', 'Journal'], ['settings', 'Guard rules']];

function Clock() {
  const [t, setT] = useState(() => new Date());
  useEffect(() => { const id = setInterval(() => setT(new Date()), 1000); return () => clearInterval(id); }, []);
  return <div className="clk" aria-hidden="true">{t.toLocaleTimeString('en-IN', { hour12: false })}</div>;
}

export default function App() {
  const { snap, conn, authed, refresh } = useLive();
  const [view, setView] = useState('dashboard');
  const [flattenMsg, setFlattenMsg] = useState(null);
  const main = useRef(null);
  useEffect(() => { if (main.current) main.current.focus(); }, [view]);

  // Shared by the dashboard button and the cooldown screen.
  function flatten(report = setFlattenMsg) {
    if (!window.confirm('Flatten all open positions now?')) return;
    api('POST', '/api/flatten', {}).then((r) => {
      if (!r.ok) return report({ ok: false, text: r.data.error || 'Something went wrong.' });
      const d = r.data;
      if (d.failed) report({ ok: false, text: `${d.closed} closed, but ${d.failed} could not be closed. Please check your broker.` });
      else report({ ok: true, text: d.closed ? `All ${d.closed} position(s) closed.` : 'Nothing was open.' });
      refresh();
    });
  }

  const s = snap && snap.s;
  return (
    <>
      <a className="skip" href="#main">Skip to content</a>
      <header className="top">
        <div className="brand"><span className="mark" aria-hidden="true" />Trendline {s && s.demo && <span className="badge">Simulated prices</span>}</div>
        <nav aria-label="Main">
          {TABS.map(([id, label]) => (
            <button key={id} className="tab" aria-current={view === id ? 'page' : undefined} onClick={() => setView(id)}>{label}</button>
          ))}
        </nav>
        <div className="top-r">
          <div className={'chip ' + (s ? s.status : '')} role="status">{s ? CHIP[s.status] || s.status : '-'}</div>
          <Clock />
          <div className={'conn' + (conn === 'Live' ? ' live' : '')} role="status">{conn}</div>
        </div>
      </header>

      <main id="main" tabIndex={-1} ref={main}>
        {!authed && (
          <div className="panel notice">
            <h1>Open Trendline from its link</h1>
            <p>This page needs the private link Trendline printed at startup. Find the line beginning with <code>http://127.0.0.1</code> in the window where you started it, and open that link.</p>
          </div>
        )}
        {authed && view === 'dashboard' && s && <Dashboard s={s} flatten={() => flatten()} flattenMsg={flattenMsg} refresh={refresh} />}
        {authed && view === 'journal' && <Journal />}
        {authed && view === 'settings' && <Settings />}
      </main>

      {snap && <Cooldown snap={snap} flatten={flatten} refresh={refresh} />}
    </>
  );
}
