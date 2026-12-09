'use strict';
(function () {
  // ---- token: arrives in the URL fragment, kept only for this tab ----
  var m = /token=([0-9a-f]+)/i.exec(location.hash || '');
  if (m) { sessionStorage.setItem('tl_token', m[1]); history.replaceState(null, '', location.pathname); }
  var TOKEN = sessionStorage.getItem('tl_token') || '';

  var $ = function (id) { return document.getElementById(id); };
  function h(tag, cls, text) { var e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; }

  // ---- formatting (Indian digit grouping) ----
  function inr(n, sign) {
    var r = Math.round(n), s = r < 0 ? '-' : (sign && r > 0 ? '+' : '');
    return s + '₹' + Math.abs(r).toLocaleString('en-IN');
  }
  function price(n) { return '₹' + Number(n).toLocaleString('en-IN', { minimumFractionDigits: 2, maximumFractionDigits: 2 }); }
  function mmss(sec) { sec = Math.max(0, Math.ceil(sec)); return String(Math.floor(sec / 60)).padStart(2, '0') + ':' + String(sec % 60).padStart(2, '0'); }
  function clockTime(t) { return new Date(t * 1000).toLocaleTimeString('en-IN', { hour12: false }); }
  function pnlClass(n) { return n > 0 ? 'gain' : n < 0 ? 'loss' : ''; }
  function minutes(sec) { return sec % 60 === 0 ? (sec / 60) + ' min' : (sec / 60).toFixed(1) + ' min'; }

  // ---- API ----
  function api(method, path, body) {
    var opt = { method: method, headers: { 'Authorization': 'Bearer ' + TOKEN } };
    if (body !== undefined) { opt.headers['Content-Type'] = 'application/json'; opt.body = JSON.stringify(body); }
    return fetch(path, opt).then(function (r) {
      return r.json().catch(function () { return {}; }).then(function (j) { return { ok: r.ok, status: r.status, data: j }; });
    });
  }
  function msg(el, text, ok) { el.textContent = text; el.className = 'msg ' + (ok ? 'ok' : 'bad'); }

  // ---- views ----
  var view = 'dashboard';
  function show(v) {
    view = v;
    ['dashboard', 'journal', 'settings'].forEach(function (n) { $('view-' + n).hidden = n !== v; });
    document.querySelectorAll('.tab').forEach(function (b) {
      if (b.dataset.view === v) b.setAttribute('aria-current', 'page'); else b.removeAttribute('aria-current');
    });
    if (v === 'journal') loadJournal();
    if (v === 'settings') loadSettings();
    $('main').focus();
  }
  document.querySelectorAll('.tab').forEach(function (b) { b.addEventListener('click', function () { show(b.dataset.view); }); });

  // ---- state rendering ----
  var S = null, recvAt = 0, dismissed = false, wasLocked = false;
  var CHIP = { ok: 'All good', protecting: 'Protecting your profit', locked: 'Cooldown - trading paused', trade_limit: 'Daily trade limit reached' };

  function render(s) {
    S = s; recvAt = Date.now();
    $('demo-badge').hidden = !s.demo;
    var d = $('day-pnl'); d.textContent = inr(s.day_pnl, true); d.className = 'big ' + pnlClass(s.day_pnl);
    $('peak').textContent = inr(s.peak, true);
    $('floor').textContent = inr(s.floor, true);
    var chip = $('chip'); chip.textContent = CHIP[s.status] || s.status; chip.className = 'chip ' + s.status;
    $('floor-note').textContent = s.floor_armed
      ? 'Your profit is protected: if it falls to ' + inr(s.floor, true) + ', new trades pause. Cushion left: ' + inr(s.day_pnl - s.floor) + '.'
      : 'The floor is the most you will lose today (' + inr(-s.floor) + '). It rises to protect profit once you are well ahead.';
    $('trades').textContent = s.trades_today; $('max-trades').textContent = s.max_trades;
    $('overrides').textContent = s.overrides_used; $('open-orders').textContent = s.open_orders;

    var tb = $('positions').querySelector('tbody'); tb.replaceChildren();
    s.positions.forEach(function (p) {
      var tr = h('tr');
      tr.appendChild(h('td', '', p.symbol + (p.net_qty < 0 ? ' (sold)' : '')));
      tr.appendChild(h('td', 'r', String(p.net_qty)));
      tr.appendChild(h('td', 'r', price(p.avg_price)));
      tr.appendChild(h('td', 'r', price(p.last_price)));
      tr.appendChild(h('td', 'r ' + pnlClass(p.pnl), inr(p.pnl, true)));
      tb.appendChild(tr);
    });
    $('positions').hidden = !s.positions.length; $('positions-empty').hidden = s.positions.length > 0;
    $('flatten').disabled = !s.positions.length && !s.open_orders;

    var ul = $('decisions'); ul.replaceChildren();
    if (!s.recent_decisions.length) ul.appendChild(h('li', 'note', 'Nothing yet.'));
    s.recent_decisions.forEach(function (e) { ul.appendChild(decisionLi(e)); });

    if (s.lock.locked && !wasLocked) dismissed = false;
    if (!s.lock.locked) dismissed = false;
    wasLocked = s.lock.locked;
    renderOverlay();
  }

  function decisionText(e) {
    var what = e.side + ' ' + e.qty + ' ' + e.symbol + ' at ' + price(e.limit_price);
    if (e.allowed === 'true') return (e.broker_error ? 'Broker said no: ' + e.broker_error + ' - ' : 'Sent: ') + what;
    return 'Blocked: ' + what + ' - ' + e.reason;
  }
  function decisionLi(e) {
    var li = h('li');
    li.appendChild(h('span', 't', clockTime(e.time)));
    li.appendChild(h('span', e.allowed === 'true' ? '' : 'blocked', decisionText(e)));
    return li;
  }

  // ---- cooldown overlay ----
  function localRemaining(sec) { return sec - (Date.now() - recvAt) / 1000; }
  function renderOverlay() {
    var s = S, ov = $('cooldown');
    var show = s && s.lock.locked && !dismissed;
    if (show && ov.hidden) { ov.hidden = false; $('cd-title').focus && $('cd-title').setAttribute('tabindex', '-1'); $('cd-title').focus(); }
    if (!show) { ov.hidden = true; return; }
    var l = s.lock;
    if (l.kind === 'profit_protection') {
      $('cd-peak').textContent = 'Peak ' + inr(l.peak_at_lock, true) + ', now ' + inr(l.pnl_at_lock, true);
      $('cd-why').textContent = 'You gave back ' + inr(l.peak_at_lock - l.pnl_at_lock) + ' of your best point today. Protecting what is left.';
    } else {
      $('cd-peak').textContent = 'Today: ' + inr(l.pnl_at_lock, true);
      $('cd-why').textContent = 'Your daily loss limit was reached. Protecting your capital for tomorrow.';
    }
    $('cd-wait').textContent = minutes(s.override.wait_seconds);
    tickOverlay();
  }
  function tickOverlay() {
    if (!S || !S.lock.locked) return;
    var rem = localRemaining(S.lock.remaining);
    $('cd-clock').textContent = mmss(rem);
    $('cd-bar').style.width = Math.min(100, Math.max(0, 100 * (1 - rem / S.lock.total))) + '%';
    var o = S.override, req = o.requested, ready = o.ready || (req && localRemaining(o.ready_in) <= 0);
    $('cd-form').hidden = req; $('cd-waiting').hidden = !req || ready; $('cd-ready').hidden = !ready;
    if (req && !ready) $('cd-ovr-clock').textContent = mmss(localRemaining(o.ready_in));
  }
  setInterval(tickOverlay, 500);

  $('cd-watch').addEventListener('click', function () { dismissed = true; renderOverlay(); });
  $('cd-continue').addEventListener('click', function () { dismissed = true; renderOverlay(); });
  $('cd-flatten').addEventListener('click', function () { doFlatten($('cd-msg')); });
  $('cd-request').addEventListener('click', function () {
    var reason = $('cd-reason').value.trim();
    if (!reason) { msg($('cd-msg'), 'Please type your reason first - it is saved in your journal.', false); $('cd-reason').focus(); return; }
    api('POST', '/api/override/request', { reason: reason }).then(function (r) {
      if (r.ok) { msg($('cd-msg'), 'Override requested.', true); refresh(); } else msg($('cd-msg'), r.data.error || 'Could not request.', false);
    });
  });

  // ---- flatten ----
  function doFlatten(out) {
    if (!window.confirm('Close ALL open positions now?')) return;
    api('POST', '/api/flatten', {}).then(function (r) {
      if (!r.ok) return msg(out, r.data.error || 'Something went wrong.', false);
      var d = r.data;
      if (d.failed) msg(out, d.closed + ' closed, but ' + d.failed + ' could not be closed. Please check your broker.', false);
      else msg(out, d.closed ? 'All ' + d.closed + ' position(s) closed.' : 'Nothing was open.', true);
      refresh();
    });
  }
  $('flatten').addEventListener('click', function () { doFlatten($('flatten-msg')); });

  // ---- order ticket ----
  var instruments = [], maxLots = 50, priceEdited = false;
  function selInst() { var t = Number($('t-contract').value); return instruments.filter(function (i) { return i.token === t; })[0]; }
  function loadInstruments() {
    return api('GET', '/api/instruments').then(function (r) {
      if (!r.ok) return;
      instruments = r.data.instruments; maxLots = r.data.max_lots;
      var sel = $('t-contract'), cur = sel.value;
      if (!sel.options.length) instruments.forEach(function (i) { var o = h('option', '', i.symbol); o.value = i.token; sel.appendChild(o); });
      if (cur) sel.value = cur;
      $('t-lots').max = maxLots;
      ticketInfo();
    });
  }
  function ticketInfo() {
    var i = selInst(); if (!i) return;
    $('t-lotsize').textContent = '(1 lot = ' + i.lot_size + ' units)';
    $('t-ltp').textContent = i.ltp > 0 ? 'Current price: ' + price(i.ltp) : 'Waiting for a price...';
    if (!priceEdited && i.ltp > 0) $('t-price').value = i.ltp.toFixed(2);
    var lots = Number($('t-lots').value), px = Number($('t-price').value);
    $('t-total').textContent = (lots > 0 && px > 0) ? lots + ' lot(s) = ' + (lots * i.lot_size) + ' units, about ' + inr(lots * i.lot_size * px) : '';
  }
  $('t-contract').addEventListener('change', function () { priceEdited = false; ticketInfo(); });
  $('t-lots').addEventListener('input', ticketInfo);
  $('t-price').addEventListener('input', function () { priceEdited = true; ticketInfo(); });
  $('ticket').addEventListener('submit', function (ev) {
    ev.preventDefault();
    var i = selInst(), lots = Number($('t-lots').value), px = Number($('t-price').value);
    var side = document.querySelector('input[name=side]:checked').value, out = $('t-msg');
    if (!i) return msg(out, 'Please choose a contract.', false);
    if (!(lots >= 1) || lots !== Math.floor(lots) || lots > maxLots) return msg(out, 'Lots must be a whole number from 1 to ' + maxLots + '.', false);
    if (!(px > 0)) return msg(out, 'Please enter a limit price above zero.', false);
    if (!window.confirm(side + ' ' + lots + ' lot(s) of ' + i.symbol + ' at ' + price(px) + '?')) return;
    api('POST', '/api/order', { token: i.token, side: side, lots: lots, limit_price: px }).then(function (r) {
      if (!r.ok) return msg(out, r.data.error || 'Order not sent.', false);
      var d = r.data;
      if (!d.allowed) msg(out, 'Not sent: ' + d.reason, false);
      else if (d.broker_error) msg(out, 'Your broker said no: ' + d.broker_error, false);
      else msg(out, 'Order sent.', true);
      priceEdited = false; refresh();
    });
  });
  setInterval(function () { if (view === 'dashboard' && !document.hidden) loadInstruments(); }, 2000);

  // ---- journal ----
  function jText(e) {
    if (e.kind === 'decision') return decisionText(e);
    if (e.kind === 'fill') return 'Filled: ' + e.side + ' ' + e.qty + ' ' + e.symbol + ' at ' + price(e.price) + (e.realised ? ' (booked ' + inr(e.realised, true) + ')' : '');
    if (e.kind === 'override_requested') return 'Override requested. Reason: "' + e.reason + '"';
    if (e.kind === 'cancel') return 'Order cancelled';
    return e.kind;
  }
  function tile(label, value, cls) {
    var t = h('div', 'tile'); t.appendChild(h('div', 'label', label)); t.appendChild(h('div', 'mid ' + (cls || ''), value)); return t;
  }
  function loadJournal() {
    api('GET', '/api/journal').then(function (r) {
      if (!r.ok) return;
      var s = r.data.summary, tiles = $('j-tiles'); tiles.replaceChildren();
      tiles.appendChild(tile('Best point today', inr(s.peak, true), pnlClass(s.peak)));
      tiles.appendChild(tile('Where you are now', inr(s.close, true), pnlClass(s.close)));
      tiles.appendChild(tile('Money left on the table', inr(s.money_left_on_table), s.money_left_on_table > 0 ? 'loss' : ''));
      tiles.appendChild(tile('Trades taken', String(s.trades)));
      tiles.appendChild(tile('Orders blocked', String(s.blocks)));
      tiles.appendChild(tile('Overrides used', s.overrides_used + ' of ' + s.override_requests + ' asked'));
      $('j-left').textContent = s.money_left_on_table > 0
        ? 'You were up ' + inr(s.peak) + ' at your best and are at ' + inr(s.close, true) + ' now: ' + inr(s.money_left_on_table) + ' given back.'
        : 'You are at your best point of the day. Nicely done.';
      var ov = $('j-overrides'); ov.replaceChildren();
      if (!r.data.overrides.length) ov.appendChild(h('li', 'note', 'No overrides today.'));
      r.data.overrides.forEach(function (o) { var li = h('li'); li.appendChild(h('span', 't', clockTime(o.time))); li.appendChild(h('span', '', '"' + o.reason + '"')); ov.appendChild(li); });
      var tl = $('j-timeline'); tl.replaceChildren();
      if (!r.data.timeline.length) tl.appendChild(h('li', 'note', 'Nothing has happened yet today.'));
      r.data.timeline.forEach(function (e) {
        var li = h('li'); li.appendChild(h('span', 't', clockTime(e.time)));
        li.appendChild(h('span', e.kind === 'decision' && e.allowed !== 'true' ? 'blocked' : '', jText(e))); tl.appendChild(li);
      });
    });
  }

  // ---- settings ----
  // key, label, hint, unit conversion
  var FIELDS = [
    { k: 'profit_lock_trigger', label: 'Start protecting profit once I am up', hint: 'When your day profit first reaches this, the protective floor switches on.', unit: 'Rs.', f: 1 },
    { k: 'max_giveback_fraction', label: 'Most profit I will give back', hint: 'Example: 30% means if your best point was Rs.10,000, trading pauses when you fall to Rs.7,000.', unit: '%', f: 100 },
    { k: 'max_daily_loss', label: 'Most I will lose in a day', hint: 'If your loss for the day reaches this, new trades pause.', unit: 'Rs.', f: 1 },
    { k: 'max_trades_per_day', label: 'Most trades in a day', hint: 'Over-trading is costly. New entries stop after this many.', unit: 'trades', f: 1 },
    { k: 'cooldown_seconds', label: 'Cooldown length', hint: 'How long new trades stay paused after a limit is hit.', unit: 'minutes', f: 1 / 60 },
    { k: 'reentry_after_loss_seconds', label: 'Wait after a losing trade', hint: 'A short breather before the next entry, to avoid revenge trading.', unit: 'minutes', f: 1 / 60 },
    { k: 'override_wait_seconds', label: 'Override waiting time', hint: 'If you ask to trade during a cooldown, you wait this long first.', unit: 'minutes', f: 1 / 60 }
  ];
  var bounds = {};
  function loadSettings() {
    api('GET', '/api/config').then(function (r) {
      if (!r.ok) return;
      bounds = r.data.bounds;
      var form = $('settings'); form.replaceChildren();
      FIELDS.forEach(function (f) {
        var b = bounds[f.k], w = h('div', 'setting');
        var lab = h('label', '', f.label); lab.htmlFor = 's-' + f.k; lab.title = f.hint; w.appendChild(lab);
        var u = h('div', 'unit'), inp = h('input'); inp.id = 's-' + f.k; inp.type = 'number'; inp.inputMode = 'decimal';
        inp.min = b.min * f.f; inp.max = b.max * f.f; inp.step = b.step * f.f;
        inp.value = +(r.data.config[f.k] * f.f).toFixed(2); inp.title = f.hint;
        inp.setAttribute('aria-describedby', 'h-' + f.k + ' e-' + f.k);
        u.appendChild(inp); u.appendChild(h('span', '', f.unit)); w.appendChild(u);
        var hint = h('div', 'note', f.hint + ' (allowed: ' + +(b.min * f.f).toFixed(2) + ' to ' + +(b.max * f.f).toFixed(2) + ')'); hint.id = 'h-' + f.k; w.appendChild(hint);
        var er = h('div', 'field-err'); er.id = 'e-' + f.k; w.appendChild(er);
        form.appendChild(w);
      });
      var save = h('button', 'btn primary huge', 'Save settings'); save.type = 'submit'; form.appendChild(save);
      if (r.data.pending) msg($('s-msg'), 'Saved, but not active yet: changes made after trading has started take effect at the next start (this stops settings being loosened mid-cooldown).', false);
      else $('s-msg').textContent = '';
    });
  }
  $('settings').addEventListener('submit', function (ev) {
    ev.preventDefault();
    var body = {}, bad = false;
    FIELDS.forEach(function (f) {
      var inp = $('s-' + f.k), er = $('e-' + f.k), v = Number(inp.value), b = bounds[f.k];
      var raw = v / f.f, err = '';
      if (inp.value === '' || !isFinite(v)) err = 'Please enter a number.';
      else if (raw < b.min - 1e-9 || raw > b.max + 1e-9) err = 'Please enter a value between ' + +(b.min * f.f).toFixed(2) + ' and ' + +(b.max * f.f).toFixed(2) + '.';
      else if (['max_trades_per_day', 'cooldown_seconds', 'reentry_after_loss_seconds', 'override_wait_seconds'].indexOf(f.k) >= 0 && Math.abs(raw - Math.round(raw)) > 1e-6) err = 'Please use a whole number of seconds (try steps of 0.5 minute).';
      er.textContent = err; if (err) { inp.setAttribute('aria-invalid', 'true'); if (!bad) inp.focus(); bad = true; } else inp.removeAttribute('aria-invalid');
      body[f.k] = f.f === 1 ? raw : Math.round(raw * 1e6) / 1e6;
    });
    if (bad) return msg($('s-msg'), 'Please fix the highlighted settings.', false);
    api('PUT', '/api/config', body).then(function (r) {
      if (!r.ok) return msg($('s-msg'), r.data.error || 'Could not save.', false);
      msg($('s-msg'), r.data.pending ? 'Saved. Because trading has already started today, it will take effect at the next start.' : 'Saved and active.', true);
    });
  });

  // ---- connection: WebSocket with polling fallback ----
  var ws = null, poll = null;
  function refresh() { return api('GET', '/api/state').then(function (r) { if (r.ok) render(r.data); else if (r.status === 401) authFailed(); }); }
  function authFailed() { $('no-token').hidden = false; $('conn').textContent = 'Not connected'; }
  function connect() {
    var proto = location.protocol === 'https:' ? 'wss://' : 'ws://';
    ws = new WebSocket(proto + location.host + '/ws?token=' + encodeURIComponent(TOKEN));
    ws.onopen = function () { $('conn').textContent = 'Live'; if (poll) { clearInterval(poll); poll = null; } };
    ws.onmessage = function (e) { try { render(JSON.parse(e.data)); } catch (x) { /* ignore */ } };
    ws.onclose = function () {
      $('conn').textContent = 'Reconnecting...';
      if (!poll) poll = setInterval(refresh, 3000);
      setTimeout(connect, 2000);
    };
  }

  if (!TOKEN) { authFailed(); return; }
  refresh().then(loadInstruments);
  connect();
})();
