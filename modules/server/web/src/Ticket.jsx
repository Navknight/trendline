import { useEffect, useRef, useState } from 'react';
import { api, inr, price } from './api.js';
import Msg from './Msg.jsx';

export default function Ticket({ refresh }) {
  const [insts, setInsts] = useState([]);
  const [maxLots, setMaxLots] = useState(50);
  const [tok, setTok] = useState('');
  const [side, setSide] = useState('BUY');
  const [lots, setLots] = useState('1');
  const [px, setPx] = useState('');
  const [msg, setMsg] = useState(null);
  const edited = useRef(false);

  useEffect(() => {
    const load = () => api('GET', '/api/instruments').then((r) => {
      if (!r.ok) return;
      setInsts(r.data.instruments);
      setMaxLots(r.data.max_lots);
      setTok((t) => t || String(r.data.instruments[0] ? r.data.instruments[0].token : ''));
    });
    load();
    const id = setInterval(() => { if (!document.hidden) load(); }, 2000);
    return () => clearInterval(id);
  }, []);

  const inst = insts.find((i) => String(i.token) === tok);
  const ltp = inst ? inst.ltp : 0;
  useEffect(() => { if (!edited.current && ltp > 0) setPx(ltp.toFixed(2)); }, [ltp, tok]);

  const nLots = Number(lots), nPx = Number(px);
  const units = inst ? nLots * inst.lot_size : 0;

  function submit(ev) {
    ev.preventDefault();
    if (!inst) return setMsg({ ok: false, text: 'Please choose a contract.' });
    if (!(nLots >= 1) || nLots !== Math.floor(nLots) || nLots > maxLots) return setMsg({ ok: false, text: `Lots must be a whole number from 1 to ${maxLots}.` });
    if (!(nPx > 0)) return setMsg({ ok: false, text: 'Please enter a limit price above zero.' });
    if (!window.confirm(`${side} ${nLots} lot(s) of ${inst.symbol} at ${price(nPx)}?`)) return;
    api('POST', '/api/order', { token: inst.token, side, lots: nLots, limit_price: nPx }).then((r) => {
      if (!r.ok) setMsg({ ok: false, text: r.data.error || 'Order not sent.' });
      else if (!r.data.allowed) setMsg({ ok: false, text: 'Not sent: ' + r.data.reason });
      else if (r.data.broker_error) setMsg({ ok: false, text: 'Your broker said no: ' + r.data.broker_error });
      else setMsg({ ok: true, text: 'Order sent.' });
      edited.current = false;
      refresh();
    });
  }

  return (
    <section className="panel ticket-panel" aria-labelledby="h-tk">
      <div className="ph"><h2 id="h-tk">Order</h2><span className="ltp">{ltp > 0 ? 'LTP ' + price(ltp) : 'Waiting for price'}</span></div>
      <form onSubmit={submit} autoComplete="off">
        <label htmlFor="t-contract">Contract</label>
        <select id="t-contract" value={tok} onChange={(e) => { edited.current = false; setTok(e.target.value); }}>
          {insts.map((i) => <option key={i.token} value={i.token}>{i.symbol}</option>)}
        </select>

        <fieldset className="side">
          <legend>Side</legend>
          <input type="radio" name="side" id="side-buy" checked={side === 'BUY'} onChange={() => setSide('BUY')} /><label htmlFor="side-buy" className="seg buy">Buy</label>
          <input type="radio" name="side" id="side-sell" checked={side === 'SELL'} onChange={() => setSide('SELL')} /><label htmlFor="side-sell" className="seg sell">Sell</label>
        </fieldset>

        <div className="two">
          <div>
            <label htmlFor="t-lots">Lots</label>
            <input id="t-lots" type="number" min="1" max={maxLots} step="1" inputMode="numeric" value={lots} onChange={(e) => setLots(e.target.value)} />
          </div>
          <div>
            <label htmlFor="t-price">Limit price</label>
            <input id="t-price" type="number" min="0.05" step="0.05" inputMode="decimal" value={px} onChange={(e) => { edited.current = true; setPx(e.target.value); }} />
          </div>
        </div>
        <div className="hint">{inst ? `1 lot = ${inst.lot_size} units` : ''}</div>
        <div className="est"><span>Order value</span><b>{nLots > 0 && nPx > 0 && inst ? `${inr(units * nPx)} (${units} units)` : '-'}</b></div>
        <button type="submit" className={'btn primary wide' + (side === 'SELL' ? ' sell' : '')}>{inst ? `${side === 'SELL' ? 'Sell' : 'Buy'} ${inst.symbol}` : 'Send order'}</button>
        <Msg m={msg} />
      </form>
    </section>
  );
}
