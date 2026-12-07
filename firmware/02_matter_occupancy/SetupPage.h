// SetupPage.h: the Wi-Fi pairing web page served from the board.
//
// It's a static page; the network list is fetched from /networks as JSON, and
// the chosen network is POSTed to /save. Keeping it static means SSIDs are
// inserted with textContent (no HTML-escaping bugs) and the page can be
// previewed in a desktop browser.
#pragma once

static const char kSetupPageHtml[] = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Presence Sensor: Wi-Fi setup</title>
<style>
  :root { --acc:#1f6feb; --bg:#f6f7f9; --card:#fff; --txt:#1c1e21; --mut:#6b7280; }
  * { box-sizing:border-box; }
  body { margin:0; font:16px/1.4 -apple-system,system-ui,Segoe UI,Roboto,sans-serif; background:var(--bg); color:var(--txt); }
  main { max-width:440px; margin:0 auto; padding:20px 16px 40px; }
  h1 { font-size:22px; margin:4px 0 2px; }
  p.sub { color:var(--mut); margin:0 0 16px; }
  .card { background:var(--card); border-radius:14px; box-shadow:0 1px 3px rgba(0,0,0,.08); overflow:hidden; margin-bottom:16px; }
  .head { display:flex; justify-content:space-between; align-items:center; padding:12px 14px; border-bottom:1px solid #eee; font-weight:600; }
  .head button { border:0; background:none; color:var(--acc); font:inherit; font-weight:600; padding:4px; }
  ul { list-style:none; margin:0; padding:0; }
  li button { width:100%; display:flex; align-items:center; gap:10px; border:0; border-bottom:1px solid #f0f0f0; background:none; padding:13px 14px; font:inherit; color:inherit; text-align:left; }
  li:last-child button { border-bottom:0; }
  li button.sel { background:#eaf2ff; }
  .name { flex:1; overflow:hidden; text-overflow:ellipsis; white-space:nowrap; }
  .lock { width:16px; color:var(--mut); font-size:13px; }
  .bars { display:inline-flex; align-items:flex-end; gap:2px; height:16px; }
  .bars i { width:4px; background:#d0d4da; border-radius:1px; }
  .bars i.on { background:var(--txt); }
  .empty { padding:16px 14px; color:var(--mut); }
  form { padding:14px; }
  label { display:block; font-size:14px; color:var(--mut); margin:10px 0 4px; }
  input[type=text], input[type=password] { width:100%; padding:11px 12px; font:inherit; border:1px solid #d0d4da; border-radius:10px; }
  .show { display:flex; gap:8px; align-items:center; margin-top:8px; font-size:14px; color:var(--mut); }
  .save { width:100%; margin-top:16px; padding:13px; border:0; border-radius:10px; background:var(--acc); color:#fff; font:inherit; font-weight:600; }
  .save:disabled { opacity:.5; }
  .msg { padding:12px 14px; border-radius:10px; margin-top:12px; font-size:14px; }
  .msg.err { background:#fdecec; color:#9b1c1c; }
  .msg.ok  { background:#e7f6ec; color:#185c2e; }
</style>
</head><body><main>
  <h1>Presence Sensor</h1>
  <p class="sub">Connect the sensor to your Wi-Fi (2.4 GHz networks only).</p>

  <div class="card">
    <div class="head"><span>Networks nearby</span><button id="rescan" type="button">Rescan</button></div>
    <ul id="list"><li class="empty">Loading&hellip;</li></ul>
  </div>

  <div class="card">
    <form id="form" autocomplete="off">
      <label for="ssid">Network name</label>
      <input id="ssid" name="ssid" type="text" maxlength="32" required placeholder="Tap a network above">
      <label for="pass">Password</label>
      <input id="pass" name="pass" type="password" maxlength="63" placeholder="Empty for open networks">
      <label class="show"><input id="showpw" type="checkbox"> Show password</label>
      <button class="save" id="save" type="submit">Save &amp; restart</button>
      <div id="msg"></div>
    </form>
  </div>
</main>
<script>
const $ = (id) => document.getElementById(id);

function bars(rssi) {
  const n = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
  const el = document.createElement('span');
  el.className = 'bars';
  el.title = rssi + ' dBm';
  for (let i = 1; i <= 4; i++) {
    const b = document.createElement('i');
    b.style.height = (4 * i) + 'px';
    if (i <= n) b.className = 'on';
    el.appendChild(b);
  }
  return el;
}

function render(nets) {
  const list = $('list');
  list.textContent = '';
  if (!nets.length) {
    const li = document.createElement('li');
    li.className = 'empty';
    li.textContent = 'No networks found. Tap Rescan.';
    list.appendChild(li);
    return;
  }
  nets.sort((a, b) => b.rssi - a.rssi);  // strongest first
  for (const n of nets) {
    const li = document.createElement('li');
    const btn = document.createElement('button');
    btn.type = 'button';
    const name = document.createElement('span');
    name.className = 'name';
    name.textContent = n.ssid;
    const lock = document.createElement('span');
    lock.className = 'lock';
    lock.textContent = n.secure ? '\u{1F512}' : '';
    btn.append(name, lock, bars(n.rssi));
    btn.onclick = () => {
      document.querySelectorAll('#list button').forEach((x) => x.classList.remove('sel'));
      btn.classList.add('sel');
      $('ssid').value = n.ssid;
      $('pass').value = '';
      $('pass').required = n.secure;
      if (n.secure) $('pass').focus();
    };
    li.appendChild(btn);
    list.appendChild(li);
  }
}

async function load(url, opts) {
  try {
    const r = await fetch(url, opts);
    render(await r.json());
  } catch (e) {
    $('list').innerHTML = '<li class="empty">Could not load networks. Tap Rescan.</li>';
  }
}

$('rescan').onclick = async () => {
  $('rescan').disabled = true;
  $('list').innerHTML = '<li class="empty">Scanning&hellip; (your phone may briefly disconnect)</li>';
  await load('/rescan', { method: 'POST' });
  $('rescan').disabled = false;
};

$('showpw').onchange = (e) => { $('pass').type = e.target.checked ? 'text' : 'password'; };

$('form').onsubmit = async (e) => {
  e.preventDefault();
  const msg = $('msg');
  const pass = $('pass').value;
  if (pass.length > 0 && pass.length < 8) {
    msg.className = 'msg err';
    msg.textContent = 'Wi-Fi passwords are at least 8 characters.';
    return;
  }
  $('save').disabled = true;
  try {
    const r = await fetch('/save', { method: 'POST', body: new URLSearchParams(new FormData(e.target)) });
    const t = await r.text();
    msg.className = r.ok ? 'msg ok' : 'msg err';
    msg.textContent = t;
    if (!r.ok) $('save').disabled = false;
  } catch (err) {
    msg.className = 'msg ok';
    msg.textContent = 'Saved. The sensor is restarting; reconnect your phone to your normal Wi-Fi.';
  }
};

load('/networks');
</script>
</body></html>
)HTML";
