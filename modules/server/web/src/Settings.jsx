import { useEffect, useState } from 'react';
import { api } from './api.js';
import Msg from './Msg.jsx';

// key, label, hint, display unit, conversion factor (stored value * f = shown value)
const FIELDS = [
  { k: 'profit_lock_trigger', label: 'Start protecting profit once I am up', hint: 'When your day profit first reaches this, the protective floor switches on.', unit: '₹', f: 1 },
  { k: 'max_giveback_fraction', label: 'Most profit I will give back', hint: 'Example: 30% means if your best point was ₹10,000, trading pauses when you fall to ₹7,000.', unit: '%', f: 100 },
  { k: 'max_daily_loss', label: 'Most I will lose in a day', hint: 'If your loss for the day reaches this, new trades pause.', unit: '₹', f: 1 },
  { k: 'max_trades_per_day', label: 'Most trades in a day', hint: 'Over-trading is costly. New entries stop after this many.', unit: 'trades', f: 1 },
  { k: 'cooldown_seconds', label: 'Cooldown length', hint: 'How long new trades stay paused after a limit is hit.', unit: 'minutes', f: 1 / 60 },
  { k: 'reentry_after_loss_seconds', label: 'Wait after a losing trade', hint: 'A short breather before the next entry, to avoid revenge trading.', unit: 'minutes', f: 1 / 60 },
  { k: 'override_wait_seconds', label: 'Override waiting time', hint: 'If you ask to trade during a cooldown, you wait this long first.', unit: 'minutes', f: 1 / 60 },
];
const WHOLE = ['max_trades_per_day', 'cooldown_seconds', 'reentry_after_loss_seconds', 'override_wait_seconds'];
const fix = (n) => +n.toFixed(2);

export default function Settings() {
  const [bounds, setBounds] = useState(null);
  const [vals, setVals] = useState({});
  const [errs, setErrs] = useState({});
  const [msg, setMsg] = useState(null);

  useEffect(() => {
    api('GET', '/api/config').then((r) => {
      if (!r.ok) return;
      setBounds(r.data.bounds);
      const v = {};
      FIELDS.forEach((f) => { v[f.k] = String(fix(r.data.config[f.k] * f.f)); });
      setVals(v);
      if (r.data.pending) setMsg({ ok: false, text: 'Saved, but not active yet: changes made after trading has started take effect at the next start (this stops settings being loosened mid-cooldown).' });
    });
  }, []);

  if (!bounds) return null;

  function save(ev) {
    ev.preventDefault();
    const body = {}, e = {};
    FIELDS.forEach((f) => {
      const b = bounds[f.k], v = Number(vals[f.k]), raw = v / f.f;
      let err = '';
      if (vals[f.k] === '' || !isFinite(v)) err = 'Please enter a number.';
      else if (raw < b.min - 1e-9 || raw > b.max + 1e-9) err = `Please enter a value between ${fix(b.min * f.f)} and ${fix(b.max * f.f)}.`;
      else if (WHOLE.includes(f.k) && Math.abs(raw - Math.round(raw)) > 1e-6) err = 'Please use a whole number of seconds (try steps of 0.5 minute).';
      if (err) e[f.k] = err;
      body[f.k] = f.f === 1 ? raw : Math.round(raw * 1e6) / 1e6;
    });
    setErrs(e);
    const first = FIELDS.find((f) => e[f.k]);
    if (first) { document.getElementById('s-' + first.k).focus(); return setMsg({ ok: false, text: 'Please fix the highlighted settings.' }); }
    api('PUT', '/api/config', body).then((r) => {
      if (!r.ok) return setMsg({ ok: false, text: r.data.error || 'Could not save.' });
      setMsg({ ok: true, text: r.data.pending ? 'Saved. Because trading has already started today, it will take effect at the next start.' : 'Saved and active.' });
    });
  }

  return (
    <section className="panel narrow">
      <div className="ph"><h2>Guard rules</h2></div>
      <p className="lede">Set these while you are calm, not mid-trade. Changes made after trading starts apply from the next start, so rules can't be loosened during a cooldown.</p>
      <form onSubmit={save} noValidate>
        {FIELDS.map((f) => {
          const b = bounds[f.k];
          return (
            <div className="setting" key={f.k}>
              <label htmlFor={'s-' + f.k}>{f.label}</label>
              <div className="unit">
                <input id={'s-' + f.k} type="number" inputMode="decimal" value={vals[f.k] ?? ''}
                  min={b.min * f.f} max={b.max * f.f} step={b.step * f.f}
                  aria-invalid={errs[f.k] ? 'true' : undefined} aria-describedby={`h-${f.k} e-${f.k}`}
                  onChange={(ev) => setVals({ ...vals, [f.k]: ev.target.value })} />
                <span>{f.unit}</span>
              </div>
              <div className="note" id={'h-' + f.k}>{f.hint} Allowed: {fix(b.min * f.f)} to {fix(b.max * f.f)}.</div>
              <div className="field-err" id={'e-' + f.k}>{errs[f.k]}</div>
            </div>
          );
        })}
        <button type="submit" className="btn primary">Save rules</button>
      </form>
      <Msg m={msg} />
    </section>
  );
}
