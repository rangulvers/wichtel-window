#pragma once
// The dashboard served at http://lumpy.local/
const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Lumpy's window</title>
<style>
  body { font: 16px/1.4 system-ui, sans-serif; margin: 16px auto; max-width: 480px; padding: 0 12px; background: #23262d; color: #e8e4dc; }
  h1 { font-size: 20px; } h2 { font-size: 16px; margin: 24px 0 8px; }
  table { border-collapse: collapse; width: 100%; } td { padding: 4px 0; } td:not(:first-child) { text-align: right; padding-left: 12px; }
  input, select, button { font: inherit; } input[type=range] { width: 180px; }
  button { margin: 0 6px 6px 0; padding: 6px 10px; }
  #note { color: #c9b98f; min-height: 1.4em; }
</style>
<h1>Lumpy's window</h1>
<table id="status"></table>
<h2>Lumpy</h2>
<button id="wave">Lumpy waves now</button> <a href="/wave" style="color:#c9b98f">page for the home screen</a>
<p><label><input type="checkbox" id="sick"> Sick today: Lumpy stays in bed (he is well again tomorrow)</label></p>
<p><label><input type="checkbox" id="off"> Lumpy is away: screen off until this is unticked</label></p>
<h2>Note in the window</h2>
<input id="noteText" maxlength="70" placeholder="Danke für den Keks!" style="width:100%;box-sizing:border-box">
<p><canvas id="paper" width="160" height="100" style="background:#f4ecd6"></canvas></p>
<button id="hang">Hang it up</button><button id="down">Take it down</button> <span id="noteState"></span>
<h2>Settings</h2>
<table>
  <tr><td>Brightness when awake</td><td><input type="range" id="brightDay" min="5" max="255"></td></tr>
  <tr><td>Brightness at night</td><td><input type="range" id="brightNight" min="0" max="255"></td></tr>
  <tr><td>Wakes up at</td><td><input type="time" id="wake"></td></tr>
  <tr><td>Goes to bed at</td><td><input type="time" id="sleep"></td></tr>
  <tr><td>Surprise every (minutes)</td><td><input type="number" id="eventMin" min="1" max="120" style="width:4em"> to <input type="number" id="eventMax" min="1" max="240" style="width:4em"></td></tr>
  <tr><td>Motion sensor</td><td><input type="checkbox" id="motion"></td></tr>
  <tr><td>Birthdays (month and day, like 0312,0704)</td><td><input id="birthdays" maxlength="49" style="width:9em"></td></tr>
  <tr><td>Pretend it is (month and day, like 1224; empty = today)</td><td><input id="day" maxlength="4" style="width:4em"></td></tr>
  <tr><td>Weather</td><td><select id="weather"><option value="">from Heppenheim<option>clear<option>cold<option>snow<option>rain<option>wind</select></td></tr>
</table>
<div id="note"></div>
<h2>Play now</h2>
<div id="clips"></div>
<h2>Log</h2>
<table id="today"></table>
<h2>Plays per scene</h2>
<table id="counts"></table>
<p><a href="/log" style="color:#c9b98f">Download the full log (CSV)</a></p>
<script>
const $ = id => document.getElementById(id), hhmm = m => String(m / 60 | 0).padStart(2, 0) + ':' + String(m % 60).padStart(2, 0);
const keys = ['brightDay', 'brightNight', 'wake', 'sleep', 'eventMin', 'eventMax', 'motion', 'weather', 'day', 'birthdays', 'off'];
const scene = path => path.split('/').pop().replace('.mjpeg', ''), mmss = t => (t / 60 | 0) + ':' + String(t % 60).padStart(2, 0);
const note = t => $('note').textContent = t;
let filled, shownWeather, day;
async function state() {
  const s = await (await fetch('/state')).json();
  $('status').innerHTML = [['Time', s.time], ['Time of day', s.part + (s.sick ? ', sick in bed' : '')], ['Weather in Heppenheim', s.auto], ['Playing', s.clip], ['Next surprise', s.next ? scene(s.next) + ' in about ' + mmss(s.nextIn) + ' (then waits for the room loop)' : 'none, Lumpy is asleep'],
    ['WiFi signal', s.rssi + ' dBm'], ['Motion last seen', s.motionAgo < 0 ? 'never' : s.motionAgo + ' s ago']]
    .map(r => `<tr><td>${r[0]}</td><td>${r[1]}</td></tr>`).join('');
  if (!filled) for (const k of keys) {
    const el = $(k), v = s.cfg[k];
    if (el.type === 'checkbox') el.checked = v; else el.value = el.type === 'time' ? hhmm(v) : v;
    el.onchange = async () => {
      const val = el.type === 'checkbox' ? +el.checked : el.type === 'time' ? el.value.split(':')[0] * 60 + +el.value.split(':')[1] : el.value;
      note((await fetch(`/set?${k}=${encodeURIComponent(val)}`)).ok ? 'Saved.' : 'Not saved.');
    };
  }
  day = s.day;
  if (!filled) {
    $('sick').checked = s.cfg.sick !== '' && s.cfg.sick === s.day;
    $('sick').onchange = async () => note((await fetch('/set?sick=' + ($('sick').checked ? day : ''))).ok ? ($('sick').checked ? 'Lumpy goes to bed within 10 seconds.' : 'Lumpy is well again.') : 'Not saved.');
  }
  filled = true;
  $('noteState').textContent = s.note ? 'A note hangs in the window.' : 'No note.';
  if (s.weather + s.part + s.sick !== shownWeather) { shownWeather = s.weather + s.part + s.sick; clips(); }
}
async function clips() {
  const list = await (await fetch('/clips')).json();
  $('clips').innerHTML = '';
  for (const path of list) {
    const b = $('clips').appendChild(document.createElement('button')), p = path.split('/');
    b.textContent = scene(path) + ' (' + p.at(-3) + ')';
    b.onclick = async () => note((await fetch('/play?clip=' + encodeURIComponent(path))).ok ? 'Playing ' + b.textContent + ' next.' : 'Could not play it.');
  }
}
// /log lines: time,what,detail,weather. what = boot | motion | play-timer | play-motion | play-startle | play-dashboard
async function log() {
  const rows = (await (await fetch('/log')).text()).trim().split('\n').map(l => l.split(','));
  const day = new Date(Date.now() - new Date().getTimezoneOffset() * 60000).toISOString().slice(0, 10), today = rows.filter(r => r[0].startsWith(day));
  const n = (list, what) => list.filter(r => r[1].startsWith(what)).length;
  $('today').innerHTML = [['', 'today', 'all time'], ['Scenes played', n(today, 'play'), n(rows, 'play')], ['of these after motion', n(today, 'play-motion'), n(rows, 'play-motion')],
    ['of these startled', n(today, 'play-startle'), n(rows, 'play-startle')], ['Motion detections', n(today, 'motion'), n(rows, 'motion')], ['Restarts', n(today, 'boot'), n(rows, 'boot')]]
    .map(r => `<tr><td>${r[0]}</td><td>${r[1]}</td><td>${r[2]}</td></tr>`).join('');
  const counts = {};
  for (const r of rows) if (r[1].startsWith('play')) counts[scene(r[2])] = (counts[scene(r[2])] || 0) + 1;
  $('counts').innerHTML = Object.entries(counts).sort((a, b) => b[1] - a[1]).map(([k, v]) => `<tr><td>${k}</td><td>${v}</td></tr>`).join('');
}
// The note: a sheet of paper taped to the glass. Sent as a layer file (format in logic.h): flat paper, two strips of tape, then the ink.
const NOTE = {x: 16, y: 28, w: 160, h: 100}, paper = $('paper').getContext('2d', {willReadFrequently: true});
function writeNote() {
  const words = $('noteText').value.trim().split(/\s+/);
  paper.clearRect(0, 0, NOTE.w, NOTE.h);
  paper.fillStyle = '#3a2a20'; paper.textAlign = 'center'; paper.textBaseline = 'middle';
  for (let size = 34; size >= 10; size -= 2) {  // largest writing that fits
    paper.font = `bold ${size}px "Bradley Hand", "Chalkboard SE", "Segoe Print", "Comic Sans MS", sans-serif`;
    const lines = [''];
    for (const w of words) { const t = (lines.at(-1) + ' ' + w).trim(); paper.measureText(t).width <= NOTE.w - 16 || !lines.at(-1) ? lines[lines.length - 1] = t : lines.push(w); }
    if (lines.length * size * 1.15 > NOTE.h - 16 && size > 10) continue;
    if (lines.some(l => paper.measureText(l).width > NOTE.w - 16) && size > 10) continue;
    lines.forEach((l, i) => paper.fillText(l, NOTE.w / 2, NOTE.h / 2 + 4 + (i - (lines.length - 1) / 2) * size * 1.15));
    break;
  }
}
const head = (x, y, w, h, flags, r, g, b) => [x & 255, x >> 8, y & 255, y >> 8, w & 255, w >> 8, h & 255, h >> 8, flags, 15, r, g, b];
$('noteText').oninput = writeNote;
$('hang').onclick = async () => {
  writeNote();
  const px = paper.getImageData(0, 0, NOTE.w, NOTE.h).data, ink = [];
  for (let i = 3; i < px.length; i += 4) ink.push(px[i]);
  const file = new Uint8Array([...head(NOTE.x, NOTE.y, NOTE.w, NOTE.h, 2, 244, 236, 214), ...head(NOTE.x + 14, NOTE.y - 5, 26, 10, 2, 214, 200, 160),
    ...head(NOTE.x + NOTE.w - 40, NOTE.y - 5, 26, 10, 2, 214, 200, 160), ...head(NOTE.x, NOTE.y, NOTE.w, NOTE.h, 0, 58, 42, 32), ...ink]);
  const form = new FormData();
  form.append('f', new Blob([file]), '/sign.lay');
  note((await fetch('/upload', {method: 'POST', body: form})).ok ? 'Lumpy comes in, waves and hangs it up.' : 'Could not send the note.');
};
$('down').onclick = async () => note((await fetch('/delete?path=/sign.lay')).ok ? 'The note is gone within 10 seconds.' : 'There was no note.');
$('wave').onclick = async () => note((await (await fetch('/wave')).text()).includes('waves') ? 'He waves.' : 'Lumpy is asleep.');
log(); setInterval(log, 60000);
state(); setInterval(() => state().catch(() => note('No answer from the window.')), 3000);
</script>
)HTML";
