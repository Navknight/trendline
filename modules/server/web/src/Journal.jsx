import { useEffect, useState } from 'react';
import { api, clockTime, decisionText, inr, pnlClass, price } from './api.js';

function jText(e) {
  if (e.kind === 'decision') return decisionText(e);
  if (e.kind === 'fill') return `Filled: ${e.side} ${e.qty} ${e.symbol} at ${price(e.price)}` + (e.realised ? ` (booked ${inr(e.realised, true)})` : '');
  if (e.kind === 'override_requested') return `Override requested. Reason: "${e.reason}"`;
  if (e.kind === 'cancel') return 'Order cancelled';
  return e.kind;
}

const Tile = ({ label, value, cls }) => (
  <div className="tile"><div className="k">{label}</div><div className={'v ' + (cls || '')}>{value}</div></div>
);

export default function Journal() {
  const [j, setJ] = useState(null);
  useEffect(() => { api('GET', '/api/journal').then((r) => { if (r.ok) setJ(r.data); }); }, []);
  if (!j) return null;
  const s = j.summary;
  return (
    <>
      <section className="panel">
        <div className="ph"><h2>Today</h2></div>
        <div className="tiles">
          <Tile label="Peak today" value={inr(s.peak, true)} cls={pnlClass(s.peak)} />
          <Tile label="Now" value={inr(s.close, true)} cls={pnlClass(s.close)} />
          <Tile label="Given back" value={inr(s.money_left_on_table)} cls={s.money_left_on_table > 0 ? 'loss' : ''} />
          <Tile label="Trades" value={String(s.trades)} />
          <Tile label="Blocked" value={String(s.blocks)} />
          <Tile label="Overrides used" value={`${s.overrides_used} of ${s.override_requests} asked`} />
        </div>
        <p className="verdict">
          {s.money_left_on_table > 0
            ? `You were up ${inr(s.peak)} at the peak and are at ${inr(s.close, true)} now: ${inr(s.money_left_on_table)} given back.`
            : 'You are at your peak for the day.'}
        </p>
      </section>
      <div className="cols even">
        <section className="panel">
          <div className="ph"><h2>Overrides and your reasons</h2></div>
          <ul className="tape">
            {j.overrides.length === 0 && <li className="none">No overrides today.</li>}
            {j.overrides.map((o, i) => (
              <li className="one" key={i}><span className="t">{clockTime(o.time)}</span><span className="why">"{o.reason}"</span></li>
            ))}
          </ul>
        </section>
        <section className="panel">
          <div className="ph"><h2>Timeline</h2></div>
          <ul className="tape">
            {j.timeline.length === 0 && <li className="none">Nothing has happened yet today.</li>}
            {j.timeline.map((e, i) => (
              <li className="one" key={i}>
                <span className="t">{clockTime(e.time)}</span>
                <span className={e.kind === 'decision' && e.allowed !== 'true' ? 'st blocked' : 'why'}>{jText(e)}</span>
              </li>
            ))}
          </ul>
        </section>
      </div>
    </>
  );
}
