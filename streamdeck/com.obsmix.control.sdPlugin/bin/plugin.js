// obsMix plugin for the Elgato Stream Deck (docs/27). No dependencies: Node's own http/crypto.
//
// Two actions:
// - obsMix Shortcut (as the program of reference does): the key only tells obsMix it was pressed
//   (/api/streamdeck?press=<device>:<column>,<row>); what it does is set in obsMix (Shortcuts > Add >
//   Stream Deck > Find). obsMix also says what each key shows: title and tally.
// - obsMix Function: the key runs an obsMix function through its control API (the same Function=,
//   Input=, Value= as http://<host>:<port>/api/?Function=...). A key with an input shows a tally: red
//   while the input is on air (Output or an Overlay), green while it is in Preview.
//
// - obsMix Controller: the key presses a widget of the obsMix Controller page (docs/44) through the
//   Controller's own small server (http://<host>:8098/deck); title and tally come from the widget.
//
// Settings of a Function key: { function, input, value, host, port, tally }; of a Shortcut key:
// { host, port }; of a Controller key: { host, port, widget, action }.

'use strict';

const http = require('http');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');

// --- log (next to the plugin, for debugging) ----------------------------------------------------

const logFile = path.join(__dirname, '..', 'obsmix-plugin.log');
function log(...parts) {
	const line = `${new Date().toISOString()} ${parts.join(' ')}\n`;
	try {
		fs.appendFileSync(logFile, line);
	} catch (e) {}
}

// --- arguments from the Stream Deck app ---------------------------------------------------------

const args = {};
for (let i = 2; i < process.argv.length - 1; i++)
	if (process.argv[i].startsWith('-'))
		args[process.argv[i].slice(1)] = process.argv[i + 1];

// --- a minimal WebSocket client (the Stream Deck app is the server, on 127.0.0.1) ---------------

function connect(port, onOpen, onMessage) {
	const key = crypto.randomBytes(16).toString('base64');
	const req = http.request({
		host: '127.0.0.1',
		port,
		path: '/',
		headers: { Connection: 'Upgrade', Upgrade: 'websocket', 'Sec-WebSocket-Version': '13', 'Sec-WebSocket-Key': key },
	});
	req.on('upgrade', (res, socket) => {
		let buffer = Buffer.alloc(0);
		let fragments = [];
		const send = (text) => {
			const payload = Buffer.from(text, 'utf8');
			const mask = crypto.randomBytes(4);
			let header;
			if (payload.length < 126) {
				header = Buffer.from([0x81, 0x80 | payload.length]);
			} else if (payload.length < 65536) {
				header = Buffer.alloc(4);
				header[0] = 0x81;
				header[1] = 0x80 | 126;
				header.writeUInt16BE(payload.length, 2);
			} else {
				header = Buffer.alloc(10);
				header[0] = 0x81;
				header[1] = 0x80 | 127;
				header.writeBigUInt64BE(BigInt(payload.length), 2);
			}
			const masked = Buffer.alloc(payload.length);
			for (let i = 0; i < payload.length; i++)
				masked[i] = payload[i] ^ mask[i % 4];
			socket.write(Buffer.concat([header, mask, masked]));
		};
		socket.on('data', (chunk) => {
			buffer = Buffer.concat([buffer, chunk]);
			for (;;) {
				if (buffer.length < 2)
					return;
				const fin = (buffer[0] & 0x80) !== 0;
				const opcode = buffer[0] & 0x0f;
				let length = buffer[1] & 0x7f;
				let offset = 2;
				if (length === 126) {
					if (buffer.length < 4)
						return;
					length = buffer.readUInt16BE(2);
					offset = 4;
				} else if (length === 127) {
					if (buffer.length < 10)
						return;
					length = Number(buffer.readBigUInt64BE(2));
					offset = 10;
				}
				const masked = (buffer[1] & 0x80) !== 0;
				const maskKey = masked ? buffer.slice(offset, offset + 4) : null;
				if (masked)
					offset += 4;
				if (buffer.length < offset + length)
					return;
				let data = buffer.slice(offset, offset + length);
				if (maskKey)
					data = Buffer.from(data.map((b, i) => b ^ maskKey[i % 4]));
				buffer = buffer.slice(offset + length);
				if (opcode === 0x8) { // close
					log('stream deck closed the connection');
					process.exit(0);
				} else if (opcode === 0x9) { // ping -> pong
					socket.write(Buffer.concat([Buffer.from([0x8a, 0x80 | data.length]), Buffer.alloc(4), data]));
				} else if (opcode === 0x1 || opcode === 0x0) {
					fragments.push(data);
					if (fin) {
						const text = Buffer.concat(fragments).toString('utf8');
						fragments = [];
						onMessage(text);
					}
				}
			}
		});
		socket.on('close', () => {
			log('socket closed');
			process.exit(0);
		});
		onOpen(send);
	});
	req.on('error', (e) => {
		log('connect error', e.message);
		process.exit(1);
	});
	req.end();
}

// --- obsMix API ---------------------------------------------------------------------------------

function apiBase(settings) {
	const host = (settings.host || '127.0.0.1').trim();
	// A Shortcut key set in the obsMix Controller talks to it (its /api/streamdeck, port 8098).
	const port = parseInt(settings.port, 10) || (settings.target === 'controller' ? 8098 : 8088);
	return `http://${host}:${port}/api/`;
}

// Spaces as %20: obsMix keeps a + as it is (SetText takes +=10), so "Key 3" arrived as "Key+3".
function query(params) {
	return params.toString().replace(/\+/g, '%20');
}

async function runFunction(settings) {
	const params = new URLSearchParams({ Function: settings.function || '' });
	if (settings.input)
		params.set('Input', settings.input);
	if (settings.value)
		params.set('Value', settings.value);
	const url = `${apiBase(settings)}?${query(params)}`;
	try {
		const res = await fetch(url, { signal: AbortSignal.timeout(2000) });
		const text = await res.text();
		log('run', url, res.status, text.trim());
		return res.ok;
	} catch (e) {
		log('run failed', url, e.message);
		return false;
	}
}

// The state XML: inputs (key, number, title), active, preview, overlays. Hidden=1: the Hidden Inputs too,
// numbered H1, H2... (also in active, preview and overlays).
async function readState(base) {
	try {
		const res = await fetch(`${base}?Hidden=1`, { signal: AbortSignal.timeout(1500) });
		if (!res.ok)
			return null;
		const xml = await res.text();
		const inputs = [];
		for (const m of xml.matchAll(/<input\s+([^>]*?)\/?>/g)) {
			const attr = (name) => {
				const a = m[1].match(new RegExp(`\\b${name}="([^"]*)"`));
				return a ? a[1].replace(/&quot;/g, '"').replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>') : '';
			};
			inputs.push({ key: attr('key'), number: attr('number'), title: attr('title') });
		}
		const tag = (name) => {
			const m = xml.match(new RegExp(`<${name}>([^<]*)</${name}>`));
			return m ? m[1] : '';
		};
		const overlays = [...xml.matchAll(/<overlay number="\d+">(H?\d+)<\/overlay>/g)].map((m) => m[1]);
		return { inputs, active: tag('active'), preview: tag('preview'), overlays };
	} catch (e) {
		return null;
	}
}

// --- keys ---------------------------------------------------------------------------------------

const ShortcutAction = 'com.obsmix.control.shortcut';
const ControllerAction = 'com.obsmix.control.controller';
const keys = new Map(); // context -> { settings, shown, shortcut, id, label, title }
const devices = new Map(); // device id -> { name, columns }
let send = null;

// A Shortcut key's name in obsMix: its device and place, and what the operator reads ("Key 5 (Stream Deck)").
function deckKey(device, coordinates) {
	const c = coordinates || { column: 0, row: 0 };
	const d = devices.get(device) || { name: 'Stream Deck', columns: 5 };
	return {
		id: `${device}:${c.column},${c.row}`,
		label: `Key ${c.row * d.columns + c.column + 1} (${d.name})`,
	};
}

function setTitle(context, title) {
	const key = keys.get(context);
	if (!key || key.title === title)
		return;
	key.title = title;
	sendJson({ event: 'setTitle', context, payload: { title, target: 0 } });
}

// What obsMix says each Shortcut key shows.
function showDeck(base, state) {
	for (const [context, key] of keys) {
		if (!key.shortcut || apiBase(key.settings) !== base)
			continue;
		const k = state && state.keys ? state.keys[key.id] : null;
		setTitle(context, k ? k.title : '');
		// "Key shows: the input's live picture": obsMix sends a JPEG with the tally as its border.
		if (k && k.picture) {
			if (key.pictureId !== k.pictureId) {
				key.pictureId = k.pictureId;
				key.shown = 'picture';
				sendJson({ event: 'setImage', context, payload: { image: 'data:image/jpeg;base64,' + k.picture, target: 0 } });
			}
			continue;
		}
		key.pictureId = null;
		// A key obsMix has nothing for yet shows the obsMix logo (as the program of reference shows its own).
		setTally(context, !k ? 'logo' : k.tally ? k.tally : 'idle');
	}
}

async function readDeck(base, press, label, released) {
	const params = new URLSearchParams();
	if (press) {
		params.set(released ? 'release' : 'press', press);
		params.set('label', label);
	}
	try {
		const res = await fetch(`${base}streamdeck?${query(params)}`, { signal: AbortSignal.timeout(1500) });
		return res.ok ? await res.json() : null;
	} catch (e) {
		return null;
	}
}

// --- obsMix Controller ---------------------------------------------------------------------------

function deckBase(settings) {
	const host = (settings.host || '127.0.0.1').trim();
	const port = parseInt(settings.port, 10) || 8098;
	return `http://${host}:${port}/deck`;
}

// press: a widget chosen on the key; or key / label: a key with no widget chosen, which the Controller links to a
// widget itself (its Properties > Stream Deck key > Find, as obsMix's Shortcuts do).
async function readController(base, press, action, key, label) {
	const params = new URLSearchParams();
	if (press) {
		params.set('press', press);
		if (action)
			params.set('action', action);
	} else if (key) {
		params.set('key', key);
		params.set('label', label || '');
	}
	try {
		const res = await fetch(`${base}?${query(params)}`, { signal: AbortSignal.timeout(1500) });
		return res.ok ? await res.json() : null;
	} catch (e) {
		return null;
	}
}

// Each Controller key: its widget's name (and the action, when it is not the widget's first) and tally.
function showController(base, state) {
	for (const [context, key] of keys) {
		if (!key.controller || deckBase(key.settings) !== base)
			continue;
		const linked = state && state.keys ? state.keys[key.id] : null;
		const w = state ? state.widgets.find((x) => x.id === (key.settings.widget || linked)) : null;
		if (!w) {
			setTitle(context, '');
			setTally(context, 'logo');
			continue;
		}
		const a = w.actions.find((x) => x.id === key.settings.action);
		setTitle(context, a && w.actions[0].id !== a.id ? `${w.name}\n${a.name}` : w.name);
		setTally(context, w.tally || 'idle');
	}
}

function sendJson(obj) {
	if (send)
		send(JSON.stringify(obj));
}

// Plain coloured keys (the operator's own title is drawn on top by the Stream Deck app), as PNG:
// what every Stream Deck version draws; "logo": a Shortcut key obsMix has nothing for.
const Images = {};
for (const state of ['idle', 'program', 'preview', 'logo']) {
	try {
		const file = state === 'logo' ? 'key@2x.png' : `tally-${state}@2x.png`;
		Images[state] = 'data:image/png;base64,' + fs.readFileSync(path.join(__dirname, '..', 'imgs', file)).toString('base64');
	} catch (e) {
		log('missing image', state, e.message);
	}
}

function setTally(context, state) {
	const key = keys.get(context);
	if (!key || key.shown === state)
		return;
	key.shown = state;
	sendJson({ event: 'setImage', context, payload: { image: Images[state], target: 0 } });
}

// Tally: one read of the state per obsMix (host:port) every 300 ms, while a key needs it.
let polling = false;
async function pollTally() {
	if (polling)
		return; // the last read has not come back yet
	polling = true;
	try {
		await pollOnce();
	} finally {
		polling = false;
	}
}

async function pollOnce() {
	const controllerBases = new Set();
	for (const key of keys.values())
		if (key.controller)
			controllerBases.add(deckBase(key.settings));
	for (const base of controllerBases)
		showController(base, await readController(base));
	const deckBases = new Set();
	for (const key of keys.values())
		if (key.shortcut)
			deckBases.add(apiBase(key.settings));
	for (const base of deckBases)
		showDeck(base, await readDeck(base));
	const byBase = new Map();
	for (const [context, key] of keys) {
		if (key.shortcut || key.controller || !key.settings.input || key.settings.tally === false)
			continue;
		const base = apiBase(key.settings);
		if (!byBase.has(base))
			byBase.set(base, []);
		byBase.get(base).push(context);
	}
	for (const [base, contexts] of byBase) {
		const state = await readState(base);
		for (const context of contexts) {
			const key = keys.get(context);
			if (!key)
				continue;
			if (!state) {
				setTally(context, 'idle');
				continue;
			}
			// The key's input: a number, a key (UUID) or a title, as the API takes it. "Preview" (0) and
			// "Output" (-1) are no input of their own (what is in them changes with every cut): no tally.
			const want = String(key.settings.input).trim();
			let n = '';
			if (want !== '0' && want !== '-1') {
				const input = state.inputs.find((i) => i.number === want.toUpperCase() || i.key.toLowerCase() === want.toLowerCase() || i.title === want);
				n = input ? input.number : '';
			}
			const onAir = n && (state.active === n || state.overlays.includes(n));
			setTally(context, onAir ? 'program' : n && state.preview === n ? 'preview' : 'idle');
		}
	}
}

async function sendWidgets(context, settings) {
	const state = await readController(deckBase(settings));
	sendJson({
		event: 'sendToPropertyInspector',
		context,
		payload: { widgets: state ? state.widgets : [], page: state ? state.page : '', connected: !!state },
	});
}

async function sendInputs(context, settings) {
	if (settings.target === 'controller') {
		// A Shortcut key set in the obsMix Controller: only whether it answers.
		const deck = await readController(deckBase(settings));
		sendJson({ event: 'sendToPropertyInspector', context, payload: { inputs: [], connected: !!deck } });
		return;
	}
	const state = await readState(apiBase(settings));
	sendJson({
		event: 'sendToPropertyInspector',
		context,
		payload: { inputs: state ? state.inputs : [], connected: !!state },
	});
}

function onMessage(text) {
	let msg;
	try {
		msg = JSON.parse(text);
	} catch (e) {
		return;
	}
	const { event, context, payload } = msg;
	switch (event) {
	case 'deviceDidConnect':
		if (msg.deviceInfo)
			devices.set(msg.device, { name: msg.deviceInfo.name || 'Stream Deck', columns: (msg.deviceInfo.size && msg.deviceInfo.size.columns) || 5 });
		break;
	case 'willAppear': {
		const shortcut = msg.action === ShortcutAction;
		const controller = msg.action === ControllerAction;
		const where = shortcut || controller ? deckKey(msg.device, payload && payload.coordinates) : {};
		keys.set(context, { settings: (payload && payload.settings) || {}, shown: null, shortcut, controller, id: where.id, label: where.label, title: null });
		setTally(context, shortcut || controller ? 'logo' : 'idle'); // until obsMix says what the key shows
		break;
	}
	case 'willDisappear':
		keys.delete(context);
		break;
	case 'didReceiveSettings':
		if (keys.has(context)) {
			keys.get(context).settings = (payload && payload.settings) || {};
			keys.get(context).shown = null;
		}
		break;
	case 'keyUp': {
		// Let go: obsMix runs the key's "Released" shortcuts (Shortcuts > When).
		const key = keys.get(context);
		if (key && key.shortcut) {
			const base = apiBase(key.settings);
			readDeck(base, key.id, key.label, true).then((state) => {
				if (state)
					showDeck(base, state);
			});
		}
		break;
	}
	case 'keyDown': {
		const key = keys.get(context);
		if (key && key.controller) {
			const base = deckBase(key.settings);
			if (!key.settings.widget) {
				// No widget chosen here: the Controller runs the widget it linked to this key (or links it now, in Find).
				readController(base, '', '', key.id, key.label).then((state) => {
					if (!state)
						sendJson({ event: 'showAlert', context });
					else
						showController(base, state);
				});
				break;
			}
			readController(base, key.settings.widget, key.settings.action).then((state) => {
				if (!state || !state.widgets.find((x) => x.id === key.settings.widget))
					sendJson({ event: 'showAlert', context });
				else
					showController(base, state);
			});
			break;
		}
		if (key && key.shortcut) {
			const base = apiBase(key.settings);
			readDeck(base, key.id, key.label).then((state) => {
				if (!state)
					sendJson({ event: 'showAlert', context });
				else
					showDeck(base, state);
			});
			break;
		}
		const settings = (payload && payload.settings) || {};
		if (!settings.function) {
			sendJson({ event: 'showAlert', context });
			break;
		}
		runFunction(settings).then((ok) => {
			if (!ok)
				sendJson({ event: 'showAlert', context });
		});
		break;
	}
	case 'propertyInspectorDidAppear':
		if (keys.has(context))
			(keys.get(context).controller ? sendWidgets : sendInputs)(context, keys.get(context).settings);
		break;
	case 'didReceiveGlobalSettings':
		break;
	case 'sendToPlugin':
		// The settings page asks for the inputs again (host / port changed, or Refresh).
		if (payload && payload.refresh) {
			const key = keys.get(context);
			const settings = payload.settings || (key || {}).settings || {};
			(key && key.controller ? sendWidgets : sendInputs)(context, settings);
		}
		break;
	default:
		break;
	}
}

// The devices connected when the plugin starts (more come with deviceDidConnect).
try {
	for (const d of JSON.parse(args.info || '{}').devices || [])
		devices.set(d.id, { name: d.name || 'Stream Deck', columns: (d.size && d.size.columns) || 5 });
} catch (e) {}

log('starting', JSON.stringify({ port: args.port, uuid: args.pluginUUID }));
connect(parseInt(args.port, 10), (sender) => {
	send = sender;
	sendJson({ event: args.registerEvent, uuid: args.pluginUUID });
	log('registered');
	setInterval(pollTally, 300);
}, onMessage);
