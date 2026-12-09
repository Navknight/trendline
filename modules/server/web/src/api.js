// The private token arrives in the URL fragment and is kept only for this tab.
const m = /token=([0-9a-f]+)/i.exec(location.hash || '');
if (m) {
  sessionStorage.setItem('tl_token', m[1]);
  history.replaceState(null, '', location.pathname);
}
export const TOKEN = sessionStorage.getItem('tl_token') || '';

export function api(method, path, body) {
  const opt = { method, headers: { Authorization: 'Bearer ' + TOKEN } };
  if (body !== undefined) {
    opt.headers['Content-Type'] = 'application/json';
    opt.body = JSON.stringify(body);
  }
  return fetch(path, opt).then((r) =>
    r.json().catch(() => ({})).then((data) => ({ ok: r.ok, status: r.status, data })));
}

// ---- formatting (Indian digit grouping) ----
export function inr(n, sign) {
  const r = Math.round(n);
  const s = r < 0 ? '-' : sign && r > 0 ? '+' : '';
  return s + '₹' + Math.abs(r).toLocaleString('en-IN');
}
export const price = (n) => '₹' + Number(n).toLocaleString('en-IN', { minimumFractionDigits: 2, maximumFractionDigits: 2 });
export function mmss(sec) {
  sec = Math.max(0, Math.ceil(sec));
  return String(Math.floor(sec / 60)).padStart(2, '0') + ':' + String(sec % 60).padStart(2, '0');
}
export const clockTime = (t) => new Date(t * 1000).toLocaleTimeString('en-IN', { hour12: false });
export const pnlClass = (n) => (n > 0 ? 'gain' : n < 0 ? 'loss' : '');
export const minutes = (sec) => (sec % 60 === 0 ? sec / 60 + ' min' : (sec / 60).toFixed(1) + ' min');

export function decisionWhat(e) {
  return `${e.side} ${e.qty} ${e.symbol} @ ${price(e.limit_price)}`;
}
export function decisionText(e) {
  const what = decisionWhat(e);
  if (e.allowed === 'true') return (e.broker_error ? 'Broker rejected: ' + e.broker_error + ' - ' : 'Sent: ') + what;
  return 'Blocked: ' + what + ' - ' + e.reason;
}
