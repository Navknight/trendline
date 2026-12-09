import { clockTime, decisionWhat, inr, pnlClass, price } from './api.js';
import Msg from './Msg.jsx';
import Ticket from './Ticket.jsx';

// Where the day's P&L sits between the protective floor and the peak.
function Rail({ s }) {
  const lo = Math.min(s.floor, s.day_pnl, 0);
  let hi = Math.max(s.peak, s.day_pnl, 0);
  if (hi - lo < 1) hi = lo + 1;
  const at = (v) => 8 + (84 * (v - lo)) / (hi - lo);
  const z = at(0), n = at(s.day_pnl);
  const left = (v) => ({ left: at(v) + '%' });
  const hidePeak = Math.abs(s.peak) < 1 || Math.abs(at(s.peak) - z) < 6;
  const hideZero = Math.abs(z - at(s.floor)) < 6;
  return (
    <div className="rail-wrap">
      <div className="rail" role="img" aria-label="P&L position between protective floor and day peak">
        <div className="rail-danger" style={{ width: at(s.floor) + '%' }} />
        <div className={'rail-fill' + (s.day_pnl < 0 ? ' neg' : '')} style={{ left: Math.min(z, n) + '%', width: Math.abs(n - z) + '%' }} />
        <div className="mk mk-floor" style={left(s.floor)}><i /><span className="mk-l"><b>Floor</b> <em>{inr(s.floor, true)}</em></span></div>
        {!hideZero && <div className="mk mk-zero" style={left(0)}><i /><span className="mk-l"><b>0</b></span></div>}
        {!hidePeak && <div className="mk mk-peak" style={left(s.peak)}><i /><span className="mk-l"><b>Peak</b> <em>{inr(s.peak, true)}</em></span></div>}
        <div className="mk mk-now" style={left(s.day_pnl)}><i /><span className="mk-l"><b>Now</b> <em>{inr(s.day_pnl, true)}</em></span></div>
      </div>
    </div>
  );
}

function RailPanel({ s }) {
  const note = s.floor_armed
    ? `Profit protected. New trades pause at ${inr(s.floor, true)}, ${inr(s.day_pnl - s.floor)} below you.`
    : `Max loss today ${inr(-s.floor)}. The floor rises to lock in profit once you are well ahead.`;
  return (
    <section className={'panel rail-panel' + (s.status !== 'ok' ? ' guard' : '')} aria-label="Day P&L and guard">
      <div className="pnl-block">
        <div className="k">Day P&amp;L</div>
        <div className={'pnl ' + pnlClass(s.day_pnl)} aria-live="polite">{inr(s.day_pnl, true)}</div>
        <div className="rail-note">{note}</div>
      </div>
      <Rail s={s} />
      <dl className="stats">
        <div><dt>Trades</dt><dd>{s.trades_today}<span className="dim"> / {s.max_trades}</span></dd></div>
        <div><dt>Overrides</dt><dd>{s.overrides_used}</dd></div>
        <div><dt>Open orders</dt><dd>{s.open_orders}</dd></div>
      </dl>
    </section>
  );
}

function Positions({ s, flatten, msg }) {
  const total = s.positions.reduce((a, p) => a + p.pnl, 0);
  return (
    <section className="panel" aria-labelledby="h-pos">
      <div className="ph">
        <h2 id="h-pos">Positions</h2>
        <div className="ph-r">
          <span className={'tot ' + pnlClass(total)}>{s.positions.length ? inr(total, true) : ''}</span>
          <button className="btn danger sm" onClick={flatten} disabled={!s.positions.length && !s.open_orders}>Flatten all</button>
        </div>
      </div>
      {s.positions.length === 0 ? <div className="empty">No open positions.</div> : (
        <div className="tw">
          <table className="tbl">
            <thead><tr><th scope="col">Contract</th><th scope="col" className="r">Qty</th><th scope="col" className="r">Avg</th><th scope="col" className="r">LTP</th><th scope="col" className="r">P&amp;L</th></tr></thead>
            <tbody>
              {s.positions.map((p) => (
                <tr key={p.symbol}>
                  <td>{p.symbol}<span className={p.net_qty < 0 ? 'tag' : 'tag long'}>{p.net_qty < 0 ? 'SHORT' : 'LONG'}</span></td>
                  <td className="r">{p.net_qty}</td>
                  <td className="r">{price(p.avg_price)}</td>
                  <td className="r">{price(p.last_price)}</td>
                  <td className={'r ' + pnlClass(p.pnl)}>{inr(p.pnl, true)}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}
      <Msg m={msg} />
    </section>
  );
}

function Tape({ decisions }) {
  return (
    <section className="panel" aria-labelledby="h-dec">
      <div className="ph"><h2 id="h-dec">Order tape</h2><span className="dim sm-t">Every order and what the guard decided</span></div>
      <ul className="tape">
        {decisions.length === 0 && <li className="none">No orders yet today.</li>}
        {decisions.map((e, i) => {
          const ok = e.allowed === 'true';
          const kind = ok ? (e.broker_error ? 'rejected' : 'sent') : 'blocked';
          const extra = ok ? (e.broker_error ? ' - ' + e.broker_error : '') : ' - ' + e.reason;
          return (
            <li key={e.time + '-' + i}>
              <span className="t">{clockTime(e.time)}</span>
              <span className={'st ' + kind}>{kind.toUpperCase()}</span>
              <span className="why">{decisionWhat(e) + extra}</span>
            </li>
          );
        })}
      </ul>
    </section>
  );
}

export default function Dashboard({ s, flatten, flattenMsg, refresh }) {
  return (
    <>
      <RailPanel s={s} />
      <div className="cols">
        <div className="stack">
          <Positions s={s} flatten={flatten} msg={flattenMsg} />
          <Tape decisions={s.recent_decisions} />
        </div>
        <Ticket refresh={refresh} />
      </div>
    </>
  );
}
