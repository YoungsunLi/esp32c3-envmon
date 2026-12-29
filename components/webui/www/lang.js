function pageLanguage() {
  const lang = new URLSearchParams(location.search).get('lang');
  if (lang === 'zh' || lang === 'en') return lang;
  try {
    const saved = localStorage.getItem('language');
    if (saved === 'zh' || saved === 'en') return saved;
  } catch { /* 隐私模式下仍可通过网址切换 */ }
  return navigator.language.startsWith('zh') ? 'zh' : 'en';
}

const $ = id => document.getElementById(id);
const english = pageLanguage() === 'en';
const t = (zh, en) => english ? en : zh;
const language = $('language');
language.onclick = () => {
  const next = t('en', 'zh');
  try { localStorage.setItem('language', next); } catch { /* 网址保留选择 */ }
  location.search = '?lang=' + next;
};
if (english) {
  document.documentElement.lang = 'en';
  language.lang = 'zh-CN';
  language.textContent = '简体中文';
  document.querySelectorAll('[data-en]').forEach(el => { el.textContent = el.dataset.en; });
  document.title = document.querySelector('h1').textContent;
  document.querySelectorAll('[data-label]').forEach(el => el.setAttribute('aria-label', el.dataset.label));
  $('newpwd').placeholder = 'Blank if open';
}

let toastTimer;
function toast(msg) {
  const el = $('toast');
  el.textContent = msg;
  el.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove('show'), 2600);
}

// HTTP 接口保留原错误正文，只有网页按当前语言显示。
const errors = [
  ['指定的传感器未连接', 'The selected sensor is not connected.'],
  ['请等 CO₂ 连续测量满 3 分钟且读数稳定后再校准', 'Wait for at least 3 minutes of continuous CO₂ measurement and a stable reading.'],
  ['请指定传感器型号和 400–2000 ppm 的整数参考值', 'Specify the sensor model and a whole number from 400 to 2000 ppm.'],
  ['仅支持 SHT4x，请等温度读数恢复且低于 65 °C 后再试', 'Requires an SHT4x with a valid temperature below 65 °C.'],
  ['正在连接，几秒后再试', 'connecting, retry in a few seconds'],
  ['未保存该网络', 'not a saved network'],
  ['最多保存 5 个网络，请先删除一个', 'at most 5 networks, delete one first'],
  ['网络正在使用，请先切换到其他网络', 'network in use, switch to another first'],
  ['网络名称须为 1–32 字节', 'ssid must be 1~32 bytes'],
  ['密码须为空或 8–63 字节', 'password must be empty or 8~63 bytes'],
  ['上传中断，文件不完整', 'body truncated'],
  ['不支持该时区', 'unknown time zone'],
];
function apiError(text) {
  const pair = errors.find(row => row.includes(text));
  return pair ? t(...pair) : text;
}

async function request(url, body) {
  const post = body !== undefined, ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), post ? 10000 : 2000);
  try {
    const r = await fetch(url, {
      method: post ? 'POST' : 'GET', cache: 'no-store', signal: ctl.signal,
      body: typeof body === 'string' ? body : JSON.stringify(body),
    });
    const text = await r.text();
    if (!r.ok) throw new Error(apiError(text || r.statusText));
    return text;
  } finally {
    clearTimeout(timer);
  }
}
const getJSON = async url => JSON.parse(await request(url));

let syncing = false;
async function readStatus() {
  let s;
  try { s = await getJSON('/api/status'); } catch (e) { return; }
  if (s.time_source != null || syncing) return s;
  syncing = true;
  const time = Math.floor(Date.now() / 1000);
  try {
    await request('/api/time', String(time));
    // 校时前的 UTC 偏移可能属于另一个夏令时区间。
    s = {...s, time, time_source: 'browser', utc_offset_min: undefined};
    return await getJSON('/api/status');
  } catch (e) {
    const msg = s.time_source ? t('已校时，刷新状态失败：', 'Clock set. Could not refresh status: ') : t('校时失败：', 'Clock sync failed: ');
    toast(msg + e.message);
    return s;
  } finally { syncing = false; }
}

// 首次读取已排在读数之后，提前进入设置页也不重复请求。
let loadingSettings = true;
async function readSettings(calibrationOnly) {
  if (!calibrationOnly) loadingSettings = true;
  try {
    return await getJSON('/api/settings');
  } catch (e) {
    if (!calibrationOnly) toast(t('读取设置失败：', 'Could not load settings: ') + e.message);
  } finally {
    if (!calibrationOnly) loadingSettings = false;
  }
}

const calibration = $('co2group').dataset;
function showCalibration(s, model) {
  const c = s.scd30 ?? s.scd4x;
  if (!c || c.model !== model) { delete calibration.model; return; }
  calibration.model = c.model;
  $('asc').setAttribute('aria-checked', c.asc);
  $('alt').max = s.scd30 ? 5000 : 3000;
  $('alt').value = c.altitude_m;
  $('ascDesc').textContent = s.scd30
    ? t('开启后需连续通电 7 天、每天至少 1 小时接触室外空气。', 'Keep powered for 7 days with at least 1 hour of outdoor air each day.')
    : t('默认每周需接触约 400 ppm 的新鲜空气至少 3 分钟，每次连续运行至少 4 小时。修改设置会重启测量。', 'By default, expose to fresh air (about 400 ppm) for at least 3 minutes weekly. Run for at least 4 hours at a time. Changing settings restarts measurement.');
}

function selectOption(key, value) {
  document.querySelectorAll(`[data-${key}]`).forEach(b => b.setAttribute('aria-pressed', b.dataset[key] === value));
}

const resolution = $('height');
let confirmedHeight;
function showHeight(height) {
  confirmedHeight = height;
  resolution.disabled = height == null;
  resolution.value = height;
}

function showScreen(screen) {
  $('bgrRow').hidden = screen.bgr == null;
  for (const key of ['on', 'flip', 'invert', 'bgr']) {
    if (screen[key] != null) $(key).setAttribute('aria-checked', screen[key]);
  }
  for (const key of ['brightness', 'night_brightness']) {
    const value = screen[key];
    $(key).value = value;
    $(key + 'v').textContent = value + '%';
  }
  for (const key of ['night_from', 'night_to']) $(key).value = screen[key];
  showHeight(screen.height);
  selectOption('language', screen.language);
}

function bindScreen(saveSettings, loadSettings) {
  resolution.onchange = async () => {
    resolution.disabled = true;
    const s = await saveSettings({height: Number(resolution.value)}, t('分辨率已保存', 'Resolution saved'));
    showHeight(s ? s.screen.height : confirmedHeight);
  };
  [['on', t('屏幕已点亮', 'Screen on'), t('屏幕已熄灭', 'Screen off')],
   ['flip', t('已旋转 180°', 'Rotated 180°'), t('已转回来', 'Rotation reset')],
   ['invert', t('已反转颜色', 'Colors inverted'), t('已恢复颜色', 'Colors restored')],
   ['bgr', t('已保存 BGR，重启后生效', 'BGR saved. Restart to apply.'), t('已保存 RGB，重启后生效', 'RGB saved. Restart to apply.')]].forEach(([k, onMsg, offMsg]) => {
    $(k).addEventListener('click', async () => {
      const on = $(k).getAttribute('aria-checked') !== 'true';
      const s = await saveSettings({ [k]: on }, on ? onMsg : offMsg);
      if (s) $(k).setAttribute('aria-checked', s.screen[k]);
    });
  });
  ['brightness', 'night_brightness'].forEach((k) => {
    $(k).addEventListener('input', () => { $(k + 'v').textContent = $(k).value + '%'; });
    $(k).addEventListener('change', () => saveSettings({ [k]: Number($(k).value) }, t('亮度已保存', 'Brightness saved')));
  });
  ['night_from', 'night_to'].forEach((k) => $(k).addEventListener('change', async () => {
    const from = $('night_from').valueAsNumber, to = $('night_to').valueAsNumber;
    if (!(from >= 0 && from <= 23 && to >= 0 && to <= 23)) { loadSettings(); return; } // 清空或越界就退回设备上的值
    const s = await saveSettings({ night_from: from, night_to: to }, t('夜间时段已保存', 'Night hours saved'));
    if (s) { $('night_from').value = s.screen.night_from; $('night_to').value = s.screen.night_to; }
  }));
}

const timezone = $('timezone');
const cities = {
  Anchorage: '安克雷奇', Los_Angeles: '洛杉矶', Denver: '丹佛', Chicago: '芝加哥', New_York: '纽约', Toronto: '多伦多',
  Halifax: '哈利法克斯', St_Johns: '圣约翰斯', London: '伦敦', Paris: '巴黎', Berlin: '柏林', Helsinki: '赫尔辛基',
  Kolkata: '加尔各答', Kathmandu: '加德满都', Shanghai: '上海', Singapore: '新加坡', Tokyo: '东京',
  Adelaide: '阿德莱德', Sydney: '悉尼', Auckland: '奥克兰',
};

let zoneList;
function loadTimezones() {
  if (!zoneList) {
    zoneList = getJSON('/api/timezones').then(listTimezones, e => {
      zoneList = null;
      toast(t('读取时区失败：', 'Could not load time zones: ') + e.message);
    });
  }
  return zoneList;
}

function listTimezones(names) {
  const fixed = document.createElement('optgroup'), regional = document.createElement('optgroup');
  fixed.label = t('固定偏移', 'Fixed offset');
  regional.label = t('城市', 'City');
  for (const name of names) {
    const city = name.split('/')[1];
    if (city) regional.append(new Option(t(cities[city], city.replace(/_/g, ' ')), name));
    else fixed.append(new Option(name, name));
  }
  timezone.replaceChildren(regional, fixed);
}

let clock, confirmedZone;
function showTimezone(zone) {
  confirmedZone = zone;
  // OTA 回旧固件后，状态里没有时区，设备固定使用东八区。
  const name = zone ?? 'UTC+08:00';
  timezone.value = name;
  timezone.disabled = !zone || !timezone.options.length;
  return name;
}

function setClock(zone) {
  const name = showTimezone(zone);
  if (clock?.name === name) return false;
  if (name.includes('/')) {
    const city = new Intl.DateTimeFormat('en-GB', {
      timeZone: name, hourCycle: 'h23', year: 'numeric', month: '2-digit', day: '2-digit',
      hour: '2-digit', minute: '2-digit', second: '2-digit',
    });
    clock = {name, city};
  } else {
    const [h, m] = name.slice(4).split(':').map(Number);
    clock = {name, offset: name === 'UTC' ? 0 : (name[3] === '-' ? -1 : 1) * (h * 60 + m)};
  }
  return true;
}

// 设备现时优先用固件的偏移；历史样本和刚切换的时区按各自时间换算。
function localDate(sec, offset) {
  if (offset != null || !clock.city) return new Date((sec + (offset ?? clock.offset) * 60) * 1000);
  const p = {};
  for (const {type, value} of clock.city.formatToParts(sec * 1000)) p[type] = value;
  return new Date(Date.UTC(p.year, p.month - 1, p.day, p.hour, p.minute, p.second));
}
const dateText = date => date.toISOString().slice(0, 19).replace('T', ' ');
const fmtTime = sec => clock ? dateText(localDate(sec)) : '';
const fmtDay = sec => fmtTime(sec).slice(5, 10);
const charts = document.querySelectorAll('.chart');
function drawTimeAxis(points, range) {
  if (!points.length || !clock) return;
  const labels = [];
  for (let i = 0; i <= 4; i++) {
    const sec = points[Math.round(i / 4 * (points.length - 1))].t / 1000;
    const label = range === '1h' || range === '1d' ? fmtTime(sec).slice(11, 16) : fmtDay(sec);
    labels.push(`<span>${label}</span>`);
  }
  const html = labels.join('');
  charts.forEach(chart => {
    chart.classList.remove('hover');
    if (chart._xy) chart.querySelector('.x').innerHTML = html;
  });
}
function utcLabel(minutes) {
  const abs = Math.abs(minutes);
  const hhmm = [Math.floor(abs / 60), abs % 60].map(v => String(v).padStart(2, '0')).join(':');
  return minutes === 0 ? 'UTC' : 'UTC' + (minutes < 0 ? '-' : '+') + hhmm;
}
function fmtUptime(s) {
  const d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
  return (d ? d + t(' 天 ', 'd ') : '') + (d || h ? h + t(' 小时 ', 'h ') : '') + m + t(' 分', 'm');
}

function showStatus(s) {
  const ap = s.name + '-setup';
  const addr = s.ip ? `${s.name}.local · ${s.ip}` : s.ap ? t('热点 ', 'AP ') + ap + ' · 192.168.4.1' : t('未连接', 'Offline');
  $('addr').textContent = $('netaddr').textContent = addr;
  $('apname').textContent = ap;
  $('version').textContent = s.version;
  $('built').textContent = s.built;
  $('partition').textContent = s.partition;
  $('uptime').textContent = fmtUptime(s.uptime_s);
  $('heap').textContent = Math.round(s.free_heap / 1024) + ' KB';
  $('hist').textContent = `${s.history_days} / ${s.history_max_days} ` + t('天', 'days');
  $('ssid').textContent = s.ssid || (s.ap ? t('未连接，热点已开启', 'Offline · Hotspot on') : t('未连接', 'Offline'));
  const signal = s.rssi > -60 ? t('良好', 'Good') : s.rssi > -70 ? t('一般', 'Fair') : t('弱', 'Weak');
  $('rssi').textContent = s.rssi == null ? '—' : `${s.rssi} dBm · ${signal}`;
}

function showDeviceTime(s, date) {
  const el = $('devtime');
  $('nosync').hidden = s.time_source != null;
  if (!s.time_source) { el.textContent = t('未对时', 'Not synced'); return; }
  const source = s.time_source === 'sntp' ? 'SNTP' : t('浏览器校时', 'Browser');
  const offset = utcLabel((date.getTime() / 1000 - s.time) / 60);
  el.textContent = `${dateText(date)} ${offset} · ${source}`;
}

function seasonAt(date) {
  const month = date.getUTCMonth() + 1;
  return month >= 5 && month <= 10 ? 'summer' : 'winter';
}

const esc = s => s.replace(/[&<>"]/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;'}[c]));
function showNetworks(wifi) {
  $('saved').innerHTML = wifi.saved.map((n, i) => {
    const inUse = n.connected || n.ssid === wifi.target;
    const state = n.connected ? t('已连接', 'Connected') : inUse ? t('连接中…', 'Connecting…') :
      n.last ? t('连接记录 ', 'Connected ') + fmtDay(n.last) : t('暂无连接记录', 'No connection record');
    const controls = inUse ? '' : `<button class="btn" data-conn="${i}">${t('连接', 'Connect')}</button><button class="btn" data-del="${i}">${t('删除', 'Delete')}</button>`;
    return `<div class="net"><div><b>${esc(n.ssid)}</b><div class="sub">${state}</div></div><div class="ctl">${controls}</div></div>`;
  }).join('') || `<p class="note">${t('还没有保存的网络。', 'No saved networks.')}</p>`;
}

function connectionResult(ssid, wifi, status, viaAp) {
  const name = status ? status.name : 'envmon';
  const failure = (zh, en) => ({ok: false, message: t(zh, en)});
  if (!wifi) return failure(`设备没有响应。如果它已连上 ${ssid}，请把手机连到该网络后打开 ${name}.local。`,
    `No response. If the device joined ${ssid}, join that network and open ${name}.local.`);
  const current = wifi.saved.find(n => n.connected);
  if (!current) return failure(`连不上 ${ssid}，请连接热点 ${name}-setup 后重试。`,
    `Could not join ${ssid}. Connect to the ${name}-setup hotspot and try again.`);
  if (current.ssid !== ssid) return failure(`连不上 ${ssid}，已退回 ${current.ssid}。`, `Could not join ${ssid}. Reconnected to ${current.ssid}.`);
  const ip = status?.ip ? ' · ' + status.ip : '';
  const next = viaAp ? t(`热点即将关闭，请把手机连回 ${ssid} 后打开 ${name}.local。`,
    ` The hotspot will close shortly. Join ${ssid} and open ${name}.local.`) : '';
  return {ok: true, message: t(`已连接到 ${ssid}${ip}。`, `Connected to ${ssid}${ip}.`) + next};
}
