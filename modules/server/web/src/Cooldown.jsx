import { useEffect, useRef, useState } from 'react';
import { api, inr, minutes, mmss } from './api.js';
import Msg from './Msg.jsx';

// Full-screen pause shown while the guard has locked new trades.
export default function Cooldown({ snap, flatten, refresh }) {
  const { s, at } = snap;
  const l = s.lock, o = s.override;
  const [dismissed, setDismissed] = useState(false);
  const [reason, setReason] = useState('');
  const [msg, setMsg] = useState(null);
  const [, tick] = useState(0);
  const title = useRef(null);

  useEffect(() => { setDismissed(false); }, [l.locked]);
  useEffect(() => { const id = setInterval(() => tick((n) => n + 1), 500); return () => clearInterval(id); }, []);
  const visible = l.locked && !dismissed;
  useEffect(() => { if (visible && title.current) title.current.focus(); }, [visible]);
  if (!visible) return null;

  const left = (sec) => sec - (Date.now() - at) / 1000;
  const rem = left(l.remaining);
  const requested = o.requested;
  const ready = o.ready || (requested && left(o.ready_in) <= 0);

  function request() {
    if (!reason.trim()) return setMsg({ ok: false, text: 'Please type your reason first. It is saved in your journal.' });
    api('POST', '/api/override/request', { reason: reason.trim() }).then((r) => {
      if (r.ok) { setMsg({ ok: true, text: 'Override requested.' }); refresh(); } else setMsg({ ok: false, text: r.data.error || 'Could not request.' });
    });
  }

  return (
    <div className="overlay" role="dialog" aria-modal="true" aria-labelledby="cd-title">
      <div className="cd-inner">
        <div className="cd-tag">Guard active</div>
        <h1 id="cd-title" tabIndex={-1} ref={title}>New trades are paused</h1>
        {l.kind === 'profit_protection' ? (
          <>
            <p className="cd-peak">Peak {inr(l.peak_at_lock, true)}, now {inr(l.pnl_at_lock, true)}</p>
            <p className="cd-why">You gave back {inr(l.peak_at_lock - l.pnl_at_lock)} of your best point today. Protecting what is left.</p>
          </>
        ) : (
          <>
            <p className="cd-peak">Today: {inr(l.pnl_at_lock, true)}</p>
            <p className="cd-why">Your daily loss limit was reached. Protecting your capital for tomorrow.</p>
          </>
        )}
        <div className="cd-clock">{mmss(rem)}</div>
        <div className="bar" aria-hidden="true"><div style={{ width: Math.min(100, Math.max(0, 100 * (1 - rem / l.total))) + '%' }} /></div>
        <p className="cd-calm">Closing positions is always allowed. Step away from the screen for a few minutes.</p>
        <div className="cd-actions">
          <button className="btn danger" onClick={() => flatten(setMsg)}>Flatten all</button>
          <button className="btn" onClick={() => setDismissed(true)}>View dashboard</button>
        </div>
        <details className="override">
          <summary>Request an override</summary>
          {!requested && (
            <div>
              <p>Adds a waiting period first. Your reason is saved to the journal.</p>
              <label htmlFor="cd-reason">Reason (required)</label>
              <textarea id="cd-reason" rows={3} maxLength={500} value={reason} onChange={(e) => setReason(e.target.value)} />
              <button className="btn" onClick={request}>Request override (wait {minutes(o.wait_seconds)})</button>
            </div>
          )}
          {requested && !ready && <p>Override requested. Trading unlocks in <strong>{mmss(left(o.ready_in))}</strong>.</p>}
          {ready && (
            <div>
              <p><strong>Wait is over.</strong> Your next order will be allowed. Make sure it follows your plan.</p>
              <button className="btn primary" onClick={() => setDismissed(true)}>Back to trading</button>
            </div>
          )}
          <Msg m={msg} />
        </details>
      </div>
    </div>
  );
}
