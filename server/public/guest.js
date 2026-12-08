// obsMix Call guest page. The guest's camera and microphone go to obsMix over WebRTC; obsMix's
// return feed (an Output and a mix without the guest's own voice) plays here. obsMix makes the
// offer (H.264 + Opus only) and controls this page through a data channel: microphone, camera,
// devices, size, frame rate, bitrate, audio processing, locking the guest's own controls, tally,
// chat, hang up.
// ?test=1: no camera or microphone - a picture with the clock coded in blocks along the top (obsMix
// reads it to measure the delay) and a 440 Hz tone; joins by itself and reports what it receives.
// ?relay=1: only through the TURN relay (to test it).
'use strict';

const params = new URLSearchParams(location.search);
const room = location.pathname.split('/').filter(Boolean)[1];
const test = params.get('test') === '1';
const flat = test && params.get('flat') === '1'; // test picture: green and still, but for the clock
const relayOnly = params.get('relay') === '1';
const $ = (id) => document.getElementById(id);

// --- Texts (Portuguese or English, from the browser) -------------------------------------

const T = {
  en: {
    name: 'Your name', join: 'Join', askDevices: 'Camera and microphone are asked for when you join.',
    noDevices: 'The camera or microphone could not be opened: ', incomplete: 'This link is not complete.',
    connecting: 'Connecting...', waitingStudio: 'Waiting for the studio...', connectingStudio: 'Connecting to the studio...',
    connected: 'Connected', full: 'This call is full.', cannotJoin: 'Could not join.', network: 'Could not reach the studio (network).',
    reconnecting: 'Reconnecting...', lost: 'Connection lost, trying again...', ended: 'The studio ended the call.',
    left: 'You left the call.', camera: 'Camera', microphone: 'Microphone', send: 'Send', showMe: 'Show my picture',
    studioSoon: 'The studio picture appears here', rejoin: 'Join again',
    waitingPicture: 'Connected - waiting for the studio picture...', camOff: 'Camera off',
    settings: 'Settings', chat: 'Chat', close: 'Close', newMessage: 'New message',
    notOpen: 'The studio has not opened this call. If it takes long, ask the studio for the link again.',
  },
  pt: {
    name: 'Seu nome', join: 'Entrar', askDevices: 'A câmera e o microfone são pedidos quando você entrar.',
    noDevices: 'Não foi possível abrir a câmera ou o microfone: ', incomplete: 'Este link está incompleto.',
    connecting: 'Conectando...', waitingStudio: 'Aguardando o estúdio...', connectingStudio: 'Conectando ao estúdio...',
    connected: 'Conectado', full: 'Esta chamada está cheia.', cannotJoin: 'Não foi possível entrar.', network: 'Não foi possível alcançar o estúdio (rede).',
    reconnecting: 'Reconectando...', lost: 'Conexão perdida, tentando de novo...', ended: 'O estúdio encerrou a chamada.',
    left: 'Você saiu da chamada.', camera: 'Câmera', microphone: 'Microfone', send: 'Enviar', showMe: 'Mostrar minha imagem',
    studioSoon: 'A imagem do estúdio aparece aqui', rejoin: 'Entrar de novo',
    waitingPicture: 'Conectado - aguardando a imagem do estúdio...', camOff: 'Câmera desabilitada',
    settings: 'Configurações', chat: 'Chat', close: 'Fechar', newMessage: 'Nova mensagem',
    notOpen: 'O estúdio não abriu esta chamada. Se demorar, peça o link de novo ao estúdio.',
  },
};
const lang = (navigator.language || 'en').toLowerCase().startsWith('pt') ? 'pt' : 'en';
const t = (k) => T[lang][k] || T.en[k] || k;
document.documentElement.lang = lang === 'pt' ? 'pt-BR' : 'en';
document.querySelectorAll('[data-t]').forEach((e) => { e.textContent = t(e.dataset.t); });

// Own flat icons (white).
const ICON = {
  mic: '<svg viewBox="0 0 24 24"><rect x="9" y="2" width="6" height="12" rx="3"/><path d="M5 11a7 7 0 0 0 14 0" stroke="#fff" stroke-width="2" fill="none"/><rect x="11" y="18" width="2" height="4"/></svg>',
  cam: '<svg viewBox="0 0 24 24"><rect x="2" y="6" width="14" height="12" rx="2"/><path d="M17 10l5-3v10l-5-3z"/></svg>',
  slash: '<path d="M3 3l18 18" stroke="#fff" stroke-width="2.4"/>',
  gear: '<svg viewBox="0 0 24 24"><path d="M4 7h10M18 7h2M4 17h4M12 17h8" stroke="#fff" stroke-width="2" fill="none"/><circle cx="16" cy="7" r="2.5"/><circle cx="10" cy="17" r="2.5"/></svg>',
  chat: '<svg viewBox="0 0 24 24"><path d="M3 4h18v12H9l-5 4v-4H3z"/></svg>',
  leave: '<svg viewBox="0 0 24 24"><path d="M2 14c5-5 15-5 20 0l-3 3-3-2v-2.5c-2.5-.8-5.5-.8-8 0V15l-3 2z"/></svg>',
  // a screen with a small picture in its corner (the guest's own picture)
  // four corners: the call on the whole screen, and back
  full: '<svg viewBox="0 0 24 24"><path d="M3 9V3h6M15 3h6v6M21 15v6h-6M9 21H3v-6" stroke="#fff" stroke-width="2.4" fill="none"/></svg>',
  unfull: '<svg viewBox="0 0 24 24"><path d="M9 3v6H3M21 9h-6V3M15 21v-6h6M3 15h6v6" stroke="#fff" stroke-width="2.4" fill="none"/></svg>',
  self: '<svg viewBox="0 0 24 24"><rect x="2" y="4" width="20" height="16" rx="2" stroke="#fff" stroke-width="2" fill="none"/><rect x="12" y="11" width="7" height="6" rx="1"/></svg>',
};
const withSlash = (svg) => svg.replace('</svg>', ICON.slash + '</svg>');

// --- State -------------------------------------------------------------------------------

let ws = null;
let pc = null;
let control = null;
let stream = null; // what goes to obsMix (camera + microphone tracks)
let myName = '';
let joined = false;
let ice = [{ urls: 'stun:stun.l.google.com:19302' }]; // replaced by the server's ('welcome')
let config = {
  mic: true, cam: true, micId: '', camId: '', height: 720, fps: 30, kbps: 0, agc: false, ns: false, ec: true, locked: false,
  selfView: true, selfCorner: 3, // the guest's own picture: shown, bottom right (0 top left, 1 top right, 2 bottom left)
};
let devices = { mics: [], cams: [] };

// The connection status, in the bar and - until the studio picture arrives - where it will be.
function status(text) {
  $('status').textContent = text;
  $('lobbyStatus').textContent = text;
  $('studioStatus').textContent = text === t('connected') ? t('waitingPicture') : text;
}

// --- Media -------------------------------------------------------------------------------

// 16:9 like the program: phone cameras give 4:3 (their sensor) unless asked to crop - the browser
// crops and scales (resizeMode). A phone held upright stays upright.
function videoConstraints() {
  const height = config.height || 720;
  return {
    deviceId: config.camId ? { exact: config.camId } : undefined,
    width: { ideal: Math.round((height * 16) / 9) }, height: { ideal: height }, frameRate: { ideal: config.fps || 30 },
    aspectRatio: { ideal: 16 / 9 }, resizeMode: { ideal: 'crop-and-scale' },
  };
}

// A camera that still opened 4:3 (it ignored "ideal"): asked again, this time insisting on 16:9.
async function forceWide(track) {
  if (!track || test) return;
  const s = track.getSettings();
  if (!s.width || !s.height || s.height > s.width) return; // upright phone: leave it
  if (Math.abs(s.width / s.height - 16 / 9) < 0.03) return;
  const height = config.height || 720;
  await track.applyConstraints({
    width: { ideal: Math.round((height * 16) / 9) }, height: { ideal: height }, frameRate: { ideal: config.fps || 30 },
    aspectRatio: { exact: 16 / 9 }, resizeMode: 'crop-and-scale',
  }).catch(() => {});
}

// The webcam's own picture controls, set from obsMix (Call Manager > Guest Camera) so the picture does not
// drift in colour, brightness or focus. A mode key ('manual' / 'continuous') unlocks its value key.
const CAMERA_KEYS = ['whiteBalanceMode', 'colorTemperature', 'exposureMode', 'exposureTime', 'exposureCompensation',
  'focusMode', 'focusDistance', 'brightness', 'contrast', 'saturation', 'sharpness', 'zoom'];

function cameraCaps(track) {
  const caps = track && track.getCapabilities ? track.getCapabilities() : {};
  const out = {};
  for (const k of CAMERA_KEYS) {
    const c = caps[k];
    if (Array.isArray(c) && c.length) out[k] = { modes: c };
    else if (c && typeof c.min === 'number' && typeof c.max === 'number' && c.max > c.min) out[k] = { min: c.min, max: c.max, step: c.step || 0 };
  }
  return out;
}

function cameraNow(track) {
  const s = track ? track.getSettings() : {};
  const out = {};
  for (const k of CAMERA_KEYS) if (s[k] !== undefined) out[k] = s[k];
  return out;
}

// obsMix's values, those this camera has; modes first (a manual value needs its manual mode). Values
// obsMix does not set go back to automatic.
async function applyCamera(track) {
  if (!track || test || !track.applyConstraints) return;
  const caps = cameraCaps(track);
  const wanted = config.camera || {};
  const modes = {};
  const values = {};
  for (const k of Object.keys(caps)) {
    if (caps[k].modes) {
      if (wanted[k] !== undefined && caps[k].modes.includes(wanted[k])) modes[k] = wanted[k];
      else if (caps[k].modes.includes('continuous')) modes[k] = 'continuous';
    } else if (typeof wanted[k] === 'number') {
      values[k] = Math.min(caps[k].max, Math.max(caps[k].min, wanted[k]));
    }
  }
  if (Object.keys(modes).length) await track.applyConstraints({ advanced: [modes] }).catch(() => {});
  if (Object.keys(values).length) await track.applyConstraints({ advanced: [{ ...modes, ...values }] }).catch(() => {});
}

// Chrome reports a camera's picture controls a moment after it opens (a new camera, or the first one):
// applied and reported again a few times, while the track is still the one on.
function cameraSettle(track) {
  if (!track || test) return;
  for (const ms of [400, 1200, 3000]) {
    setTimeout(async () => {
      if (!stream || stream.getVideoTracks()[0] !== track) return; // replaced meanwhile
      await applyCamera(track);
      sendState();
    }, ms);
  }
}

function audioConstraints() {
  // No automatic gain unless obsMix asks: it pumps the level on air.
  return {
    deviceId: config.micId ? { exact: config.micId } : undefined,
    autoGainControl: !!config.agc, echoCancellation: config.ec !== false, noiseSuppression: !!config.ns, channelCount: 1,
  };
}

// The test picture: 32 blocks along the top hold Date.now() (ms, low 32 bits), white = 1.
let testTone = null;
let pulseTimer = null;
// Test only: the tone as a 200 ms beep at the start of each second of Date.now() (obsMix compares
// when the beeps and the picture's clock reach it: lip sync), or steady again.
function testPulses(on) {
  if (!testTone) return;
  const { audio, level } = testTone;
  clearInterval(pulseTimer);
  pulseTimer = null;
  level.gain.cancelScheduledValues(0);
  level.gain.setValueAtTime(on ? 0 : 0.25, audio.currentTime);
  if (!on) return;
  let last = 0;
  const schedule = () => {
    const wall = Date.now();
    const next = Math.ceil(wall / 1000) * 1000;
    if (next === last || next - wall < 40) return;
    last = next;
    const at = audio.currentTime + (next - wall) / 1000;
    level.gain.setValueAtTime(0.25, at);
    level.gain.setValueAtTime(0, at + 0.2);
  };
  schedule();
  pulseTimer = setInterval(schedule, 100);
}

function testStream() {
  const canvas = document.createElement('canvas');
  canvas.width = 1280;
  canvas.height = 720;
  const g = canvas.getContext('2d');
  let frame = 0;
  const draw = () => {
    const now = Date.now() >>> 0;
    g.fillStyle = flat ? '#00B140' : '#404850'; // flat: a still green screen (few bits to send)
    g.fillRect(0, 0, 1280, 720);
    for (let i = 0; i < 32; i++) {
      g.fillStyle = (now >>> (31 - i)) & 1 ? '#FFFFFF' : '#000000';
      g.fillRect(i * 40, 0, 40, 40);
    }
    if (flat) return;
    g.fillStyle = '#FFFFFF';
    g.font = 'bold 72px system-ui, sans-serif';
    g.fillText(`obsMix call test  ${frame++}`, 60, 400);
  };
  draw();
  setInterval(draw, 1000 / 30);
  const video = canvas.captureStream(30);
  const audio = new AudioContext({ sampleRate: 48000 });
  const tone = audio.createOscillator();
  const level = audio.createGain();
  tone.frequency.value = 440;
  level.gain.value = 0.25;
  const out = audio.createMediaStreamDestination();
  tone.connect(level).connect(out);
  tone.start();
  testTone = { audio, level };
  devices = { mics: [{ id: 'test', label: 'Test tone' }], cams: [{ id: 'test', label: 'Test picture' }] };
  return new MediaStream([...video.getVideoTracks(), ...out.stream.getAudioTracks()]);
}

async function listDevices() {
  if (test) return;
  try {
    const all = await navigator.mediaDevices.enumerateDevices();
    devices = {
      mics: all.filter((d) => d.kind === 'audioinput').map((d) => ({ id: d.deviceId, label: d.label || 'Microphone' })),
      cams: all.filter((d) => d.kind === 'videoinput').map((d) => ({ id: d.deviceId, label: d.label || 'Camera' })),
    };
  } catch { /* keep the old list */ }
  fillSelect($('camSelect'), devices.cams, currentId('video'));
  fillSelect($('micSelect'), devices.mics, currentId('audio'));
}

function fillSelect(select, list, selected) {
  select.replaceChildren(...list.map((d) => new Option(d.label, d.id, false, d.id === selected)));
}

function currentId(kind) {
  const track = stream && stream.getTracks().find((x) => x.kind === kind);
  return (track && track.getSettings().deviceId) || '';
}

function senderFor(kind) {
  if (!pc) return null;
  const tr = pc.getTransceivers().find((x) => x.mid === kind);
  return tr ? tr.sender : null;
}

// A new camera or microphone track (device, size, processing changed): replaced in the call
// without a new connection.
async function reopen(kind) {
  if (test) return;
  const old = stream.getTracks().find((x) => x.kind === kind);
  if (old) old.stop(); // some cameras open only once
  let track;
  const ask = (c) => navigator.mediaDevices.getUserMedia(kind === 'video' ? { video: c } : { audio: c });
  const wanted = kind === 'video' ? videoConstraints() : audioConstraints();
  try {
    track = (await ask(wanted)).getTracks()[0];
  } catch (err) {
    // A device kept from an earlier call that is not here (now): the default one instead.
    try {
      if (!wanted.deviceId) throw err;
      track = (await ask({ ...wanted, deviceId: undefined })).getTracks()[0];
    } catch (err2) {
      status(t('noDevices') + err2.message);
      return;
    }
  }
  track.enabled = kind === 'video' ? config.cam : config.mic;
  if (kind === 'video') { await forceWide(track); await applyCamera(track); }
  if (old) stream.removeTrack(old);
  stream.addTrack(track);
  const sender = senderFor(kind);
  if (sender) await sender.replaceTrack(track);
  if (kind === 'video') { $('selfVideo').srcObject = stream; cameraSettle(track); }
  fillSelect(kind === 'video' ? $('camSelect') : $('micSelect'), kind === 'video' ? devices.cams : devices.mics, currentId(kind));
}

// obsMix cannot read our picture any more (keyframes did not help): stop sending it for a moment and
// start again, which gives the browser a fresh encoder state. Nothing changes on this page (own
// picture, the studio's return and the sound go on).
async function restartVideo() {
  const sender = senderFor('video');
  if (!sender) return;
  const p = sender.getParameters();
  if (!p.encodings || !p.encodings.length) return;
  p.encodings[0].active = false;
  await sender.setParameters(p).catch(() => {});
  setTimeout(async () => {
    const q = sender.getParameters();
    if (!q.encodings || !q.encodings.length) return;
    q.encodings[0].active = true;
    await sender.setParameters(q).catch(() => {});
  }, 300);
}

async function applyBitrate() {
  const sender = senderFor('video');
  if (!sender) return;
  const p = sender.getParameters();
  if (!p.encodings || !p.encodings.length) p.encodings = [{}];
  p.encodings[0].maxBitrate = config.kbps > 0 ? config.kbps * 1000 : 4000000; // auto: up to 4 Mbps, the browser adapts below
  p.degradationPreference = 'maintain-framerate';
  await sender.setParameters(p).catch(() => {});
}

// obsMix's settings (it has the last word).
async function applyConfig(next) {
  const old = config;
  config = { ...config, ...next };
  document.body.classList.toggle('locked', !!config.locked);
  if (config.locked) { $('settings').hidden = true; }
  if (!test) {
    if (old.camId !== config.camId || old.height !== config.height || old.fps !== config.fps) await reopen('video');
    if (old.micId !== config.micId || old.agc !== config.agc || old.ns !== config.ns || old.ec !== config.ec) await reopen('audio');
    if (JSON.stringify(old.camera || {}) !== JSON.stringify(config.camera || {})) {
      await applyCamera(stream && stream.getVideoTracks()[0]);
      setTimeout(sendState, 600); // a mode turned manual froze where the automatic was: obsMix shows that value
    }
  }
  setMic(config.mic, false);
  setCam(config.cam, false);
  applySelf(false);
  await applyBitrate();
  sendState();
}

// The guest's own picture: shown or not, and in which corner (obsMix decides; the guest can move it
// with a tap and hide it in the settings unless obsMix locked their controls).
function applySelf(report = true) {
  $('self').hidden = !config.selfView;
  $('self').className = `corner-${config.selfCorner & 3}`;
  $('selfButton').innerHTML = config.selfView ? ICON.self : withSlash(ICON.self);
  $('selfButton').classList.toggle('off', !config.selfView);
  if (report) sendState();
}

function setMic(on, report = true) {
  stream.getAudioTracks().forEach((x) => { x.enabled = on; });
  $('mic').innerHTML = on ? ICON.mic : withSlash(ICON.mic);
  $('mic').classList.toggle('off', !on);
  if (report) sendState();
}

function setCam(on, report = true) {
  stream.getVideoTracks().forEach((x) => { x.enabled = on; });
  $('cam').innerHTML = on ? ICON.cam : withSlash(ICON.cam);
  $('cam').classList.toggle('off', !on);
  $('camOff').hidden = on; // the guest sees that their camera is off (also when the studio turned it off)
  if (report) sendState();
}

// --- Control channel ---------------------------------------------------------------------

function sendControl(m) {
  if (control && control.readyState === 'open') control.send(JSON.stringify(m));
}

function sendState() {
  const v = stream && stream.getVideoTracks()[0];
  const a = stream && stream.getAudioTracks()[0];
  const vs = v ? v.getSettings() : {};
  sendControl({
    t: 'state',
    mic: !!(a && a.enabled), cam: !!(v && v.enabled),
    micId: test ? 'test' : currentId('audio'), camId: test ? 'test' : currentId('video'),
    mics: devices.mics, cams: devices.cams,
    width: vs.width || 0, height: vs.height || 0, fps: Math.round(vs.frameRate || 0),
    agc: !!config.agc, ns: !!config.ns, ec: config.ec !== false,
    selfView: !!config.selfView, selfCorner: config.selfCorner & 3,
    camCaps: test ? {} : cameraCaps(v), camNow: test ? {} : cameraNow(v),
  });
}

function onControl(m) {
  if (m.t === 'config') applyConfig(m);
  else if (m.t === 'tally') $('tally').className = m.state === 'program' ? 'program' : m.state === 'preview' ? 'preview' : '';
  else if (m.t === 'chat' && test && m.text === 'selftest:guest-mute') setMic(false); // the test guest mutes itself
  else if (m.t === 'chat' && test && m.text === 'selftest:pulse') testPulses(true);
  else if (m.t === 'chat' && test && m.text === 'selftest:tone') testPulses(false);
  else if (m.t === 'chat') addChat(`${m.from || 'Studio'}: ${m.text}`, false);
  else if (m.t === 'hangup') end(t('ended'));
  else if (m.t === 'restartVideo') restartVideo();
}

function addChat(text, mine) {
  const line = document.createElement('div');
  line.textContent = text;
  if (mine) line.className = 'me';
  $('chatLog').append(line);
  $('chatLog').scrollTop = $('chatLog').scrollHeight;
  if (!mine && $('chat').hidden) notifyMessage(text);
}

// A message from the studio while the chat is closed: a count on the chat button, the message itself above the
// bar for a few seconds (a tap opens the chat), a short vibration on phones and the count in the tab's title.
// No sound: the guest's speakers would put it into their microphone, on air.
let unread = 0;
let noticeTimer = 0;
function notifyMessage(text) {
  unread++;
  $('chatBadge').textContent = unread > 9 ? '9+' : String(unread);
  $('chatBadge').hidden = false;
  $('chatNotice').textContent = text;
  $('chatNotice').hidden = false;
  clearTimeout(noticeTimer);
  noticeTimer = setTimeout(() => { $('chatNotice').hidden = true; }, 8000);
  if (navigator.vibrate) navigator.vibrate([120, 80, 120]);
  document.title = `(${unread}) ${t('newMessage')} - obsMix Call`;
}

function readMessages() {
  unread = 0;
  $('chatBadge').hidden = true;
  $('chatNotice').hidden = true;
  document.title = 'obsMix Call';
}

// --- Test page: what arrives from obsMix --------------------------------------------------

let reportTimer = null;
let reportedFrames = 0;
function startReport(remote) {
  if (!test || reportTimer) return;
  const ctx = new AudioContext({ sampleRate: 48000 });
  const analyser = ctx.createAnalyser();
  analyser.fftSize = 8192;
  ctx.createMediaStreamSource(remote).connect(analyser);
  const bins = new Float32Array(analyser.frequencyBinCount);
  const hz = (i) => (i * ctx.sampleRate) / analyser.fftSize;
  const video = $('studio');
  const count = () => { reportedFrames++; video.requestVideoFrameCallback(count); };
  if (video.requestVideoFrameCallback) video.requestVideoFrameCallback(count);
  reportTimer = setInterval(async () => {
    let audioPackets = 0, resent = 0;
    if (pc) {
      const stats = await pc.getStats().catch(() => null);
      if (stats) {
        stats.forEach((s) => {
          if (s.type === 'inbound-rtp' && s.kind === 'audio') audioPackets += s.packetsReceived || 0;
          if (s.type === 'outbound-rtp' && s.kind === 'video') resent += s.retransmittedPacketsSent || 0;
        });
      }
    }
    analyser.getFloatFrequencyData(bins);
    let tone = -200, rest = -200;
    for (let i = 1; i < bins.length; i++) {
      const f = hz(i);
      if (Math.abs(f - 440) < 15) tone = Math.max(tone, bins[i]);
      else if (f > 100 && f < 8000) rest = Math.max(rest, bins[i]);
    }
    sendControl({
      t: 'report', videoFrames: reportedFrames, width: video.videoWidth, height: video.videoHeight,
      audioPackets, resent, tone440Db: tone, otherDb: rest, tally: $('tally').className || 'off',
    });
  }, 1000);
}

// --- Signaling ---------------------------------------------------------------------------

function signal(data) {
  if (ws && ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ type: 'signal', data }));
}

function connect() {
  ws = new WebSocket(location.origin.replace(/^http/, 'ws') + '/ws');
  ws.onopen = () => ws.send(JSON.stringify({ type: 'guest', room, name: myName }));
  ws.onmessage = (e) => {
    const m = JSON.parse(e.data);
    if (m.type === 'welcome') {
      if (Array.isArray(m.iceServers) && m.iceServers.length) ice = m.iceServers;
      status(m.host ? t('connectingStudio') : t('waitingStudio'));
    } else if (m.type === 'host-left') { closePeer(); status(t('waitingStudio')); }
    else if (m.type === 'error' && m.error === 'room closed') roomClosed = true; // obsMix has not opened it (yet)
    else if (m.type === 'error') status(m.error === 'room full' ? t('full') : t('cannotJoin'));
    else if (m.type === 'signal') {
      // One at a time, in order: an answer still being made must not miss the candidates after it.
      signalChain = signalChain.then(() => onSignal(m.data)).catch((err) => status('Error: ' + err.message));
    }
  };
  ws.onclose = () => {
    closePeer();
    if (roomClosed) {
      roomClosed = false;
      status(t('notOpen')); // an old link, or the studio has not opened it yet: keeps trying
      setTimeout(connect, 3000); // until the studio opens the call
    } else if (joined) {
      status(t('lost'));
      setTimeout(connect, 2000);
    }
  };
}
let roomClosed = false;

let signalChain = Promise.resolve();
let remoteCandidates = []; // obsMix's candidates that came before its offer was applied
let localCandidates = null; // ours, held until the answer has gone (then null: sent at once)

function closePeer() {
  if (pc) pc.close();
  pc = null;
  control = null;
  remoteCandidates = [];
  localCandidates = null;
  $('studioWaiting').hidden = false;
}

async function onSignal(data) {
  if (data.sdp && data.sdp.type === 'offer') {
    closePeer();
    const servers = data.p2pOnly
      ? ice.map((s) => ({ urls: [].concat(s.urls).filter((u) => u.startsWith('stun:')) })).filter((s) => s.urls.length)
      : ice;
    pc = new RTCPeerConnection({ iceServers: servers, iceTransportPolicy: relayOnly ? 'relay' : 'all' });
    localCandidates = [];
    pc.onicecandidate = (e) => {
      if (!e.candidate || !e.candidate.candidate) return;
      const c = { candidate: e.candidate.candidate, mid: e.candidate.sdpMid };
      if (localCandidates) localCandidates.push(c); // obsMix takes candidates only after the answer
      else signal(c);
    };
    pc.onconnectionstatechange = () => {
      const s = pc ? pc.connectionState : 'closed';
      if (s === 'connected') status(t('connected'));
      else if (s === 'failed') status(t('network'));
      else if (s === 'disconnected') status(t('reconnecting'));
    };
    pc.ontrack = (e) => {
      const remote = e.streams[0] || new MediaStream([e.track]);
      if ($('studio').srcObject !== remote) $('studio').srcObject = remote;
      $('studio').play().catch(() => {});
      if (e.track.kind === 'video') e.track.onunmute = () => { $('studioWaiting').hidden = true; };
      if (e.track.kind === 'audio') startReport(remote);
    };
    pc.ondatachannel = (e) => {
      control = e.channel;
      control.onopen = () => sendState();
      control.onmessage = (ev) => { try { onControl(JSON.parse(ev.data)); } catch { /* not ours */ } };
    };
    await pc.setRemoteDescription({ type: 'offer', sdp: data.sdp.sdp });
    for (const c of remoteCandidates) await pc.addIceCandidate({ candidate: c.candidate, sdpMid: c.mid }).catch(() => {});
    remoteCandidates = [];
    for (const tr of pc.getTransceivers()) {
      if (tr.mid === 'video' || tr.mid === 'audio') {
        const track = stream.getTracks().find((x) => x.kind === tr.mid);
        tr.direction = 'sendonly';
        if (track) await tr.sender.replaceTrack(track);
      } else if (tr.mid === 'rvideo' || tr.mid === 'raudio') {
        tr.direction = 'recvonly'; // obsMix's return feed
      }
    }
    // DTLS server on this side: obsMix's TLS library only does the client role.
    const answer = await pc.createAnswer();
    answer.sdp = answer.sdp.replace(/a=setup:active/g, 'a=setup:passive');
    await pc.setLocalDescription(answer);
    signal({ sdp: { type: 'answer', sdp: pc.localDescription.sdp } });
    for (const c of localCandidates || []) signal(c);
    localCandidates = null;
    await applyBitrate();
  } else if (data.candidate) {
    if (!pc || !pc.remoteDescription) remoteCandidates.push(data); // the offer is still being applied
    else await pc.addIceCandidate({ candidate: data.candidate, sdpMid: data.mid }).catch(() => {});
  }
}

// --- Page --------------------------------------------------------------------------------

function end(text) {
  joined = false;
  closePeer();
  if (ws) ws.close();
  if (stream) stream.getTracks().forEach((x) => x.stop());
  $('ended').replaceChildren(document.createTextNode(text));
  const again = document.createElement('button');
  again.textContent = t('rejoin');
  again.style.marginLeft = '16px';
  again.onclick = () => location.reload();
  $('ended').append(again);
  $('ended').hidden = false;
}

async function join() {
  $('go').disabled = true;
  $('name').disabled = true;
  try {
    stream = test ? testStream() : await navigator.mediaDevices.getUserMedia({ video: videoConstraints(), audio: audioConstraints() });
  } catch (err) {
    status(t('noDevices') + err.message);
    $('go').disabled = false;
    $('name').disabled = false;
    return;
  }
  await forceWide(stream.getVideoTracks()[0]);
  cameraSettle(stream.getVideoTracks()[0]);
  myName = $('name').value.trim() || 'Guest';
  joined = true;
  $('lobby').hidden = true;
  $('call').hidden = false;
  $('selfVideo').srcObject = stream;
  setMic(true, false);
  setCam(true, false);
  applySelf(false);
  await listDevices();
  status(t('connecting'));
  connect();
}

if (!room) {
  status(t('incomplete'));
  $('go').disabled = true;
} else {
  $('name').placeholder = t('name');
  $('go').textContent = t('join');
  $('lobbyStatus').textContent = t('askDevices');
  $('camOff').textContent = t('camOff');
  $('settingsButton').innerHTML = ICON.gear;
  $('chatButton').innerHTML = ICON.chat + '<span id="chatBadge" class="badge" hidden></span>';
  $('leave').innerHTML = ICON.leave;
  // Full screen (not on iPhone: Safari only puts a video alone on the whole screen, without the bar).
  const root = document.documentElement;
  const fullNow = () => document.fullscreenElement || document.webkitFullscreenElement;
  const showFull = () => { $('fullButton').innerHTML = fullNow() ? ICON.unfull : ICON.full; };
  if (root.requestFullscreen || root.webkitRequestFullscreen) {
    showFull();
    $('fullButton').onclick = () => {
      if (fullNow()) (document.exitFullscreen || document.webkitExitFullscreen).call(document);
      else Promise.resolve((root.requestFullscreen || root.webkitRequestFullscreen).call(root, { navigationUI: 'hide' })).catch(() => {});
    };
    document.addEventListener('fullscreenchange', showFull);
    document.addEventListener('webkitfullscreenchange', showFull);
    $('stage').addEventListener('dblclick', (e) => { if (e.target.closest('#self')) return; $('fullButton').click(); });
  } else {
    $('fullButton').hidden = true;
  }
  for (const id of ['mic', 'cam', 'selfButton', 'settingsButton']) $(id).classList.add('guestControl');
  $('mic').onclick = () => setMic(!stream.getAudioTracks().some((x) => x.enabled));
  $('cam').onclick = () => setCam(!stream.getVideoTracks().some((x) => x.enabled));
  $('settingsButton').onclick = () => { $('settings').hidden = !$('settings').hidden; $('chat').hidden = true; };
  $('chatButton').onclick = () => { $('chat').hidden = !$('chat').hidden; $('settings').hidden = true; readMessages(); };
  $('chatNotice').onclick = () => { $('chat').hidden = false; $('settings').hidden = true; readMessages(); };
  $('settingsClose').onclick = () => { $('settings').hidden = true; };
  $('chatClose').onclick = () => { $('chat').hidden = true; };
  $('leave').onclick = () => end(t('left'));
  $('self').onclick = () => {
    if (config.locked) return;
    config.selfCorner = ((config.selfCorner & 3) + 1) % 4;
    applySelf();
  };
  $('selfButton').onclick = () => {
    config.selfView = !config.selfView;
    applySelf();
  };
  $('camSelect').onchange = async () => { config.camId = $('camSelect').value; await reopen('video'); sendState(); };
  $('micSelect').onchange = async () => { config.micId = $('micSelect').value; await reopen('audio'); sendState(); };
  $('chatForm').addEventListener('submit', (e) => {
    e.preventDefault();
    const text = $('chatText').value.trim();
    if (!text) return;
    sendControl({ t: 'chat', text });
    addChat(`${myName}: ${text}`, true);
    $('chatText').value = '';
  });
  if (navigator.mediaDevices) navigator.mediaDevices.addEventListener('devicechange', () => listDevices().then(sendState));
  $('join').addEventListener('submit', (e) => { e.preventDefault(); join(); });
  $('name').value = params.get('name') || localStorage.getItem('obsmix-call-name') || '';
  $('name').addEventListener('change', () => localStorage.setItem('obsmix-call-name', $('name').value.trim()));
  if (test) {
    $('name').value = params.get('name') || 'Test';
    join();
  } else if (navigator.mediaDevices) {
    // A preview before joining (the devices are asked again with the chosen settings on Join).
    navigator.mediaDevices.getUserMedia({ video: true, audio: false })
      .then((s) => {
        $('preview').srcObject = s;
        $('join').addEventListener('submit', () => s.getTracks().forEach((x) => x.stop()), { once: true });
      })
      .catch(() => {});
  }
}
