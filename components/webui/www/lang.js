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
];
function apiError(text) {
  const pair = errors.find(row => row.includes(text));
  return pair ? t(...pair) : text;
}

function selectOption(key, value) {
  document.querySelectorAll(`[data-${key}]`).forEach(b => b.setAttribute('aria-pressed', b.dataset[key] === value));
}

// 屏幕、夜间亮度和自动换季均按设备时区，不能跟随浏览器时区。
const deviceDate = ms => new Date(ms + 8 * 3600000);
function seasonAt(ms) {
  const month = deviceDate(ms).getUTCMonth() + 1;
  return month >= 5 && month <= 10 ? 'summer' : 'winter';
}
const fmtTime = sec => deviceDate(sec * 1000).toISOString().slice(0, 19).replace('T', ' ');
const fmtDay = sec => deviceDate(sec * 1000).toISOString().slice(5, 10);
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
  const source = s.time_source === 'sntp' ? 'SNTP' : t('浏览器校时', 'Browser');
  $('devtime').textContent = s.time_source ? `${fmtTime(s.time)} UTC+8 · ${source}` : t('未对时', 'Not synced');
  $('nosync').hidden = s.time_source != null;
  $('uptime').textContent = fmtUptime(s.uptime_s);
  $('heap').textContent = Math.round(s.free_heap / 1024) + ' KB';
  $('hist').textContent = `${s.history_days} / ${s.history_max_days} ` + t('天', 'days');
  $('ssid').textContent = s.ssid || (s.ap ? t('未连接，热点已开启', 'Offline · Hotspot on') : t('未连接', 'Offline'));
  const signal = s.rssi > -60 ? t('良好', 'Good') : s.rssi > -70 ? t('一般', 'Fair') : t('弱', 'Weak');
  $('rssi').textContent = s.rssi == null ? '—' : `${s.rssi} dBm · ${signal}`;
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
