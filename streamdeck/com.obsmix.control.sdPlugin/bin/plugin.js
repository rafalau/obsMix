// obsMix plugin for the Elgato Stream Deck (docs/27). No dependencies: Node's own http/crypto.
//
// Each key runs an obsMix function through its control API (the same Function=, Input=, Value= as
// http://<host>:<port>/api/?Function=...). A key with an input shows a tally: red while the
// input is on air (Output or an Overlay), green while it is in Preview.
//
// Settings of a key: { function, input, value, host, port, tally }.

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
	const port = parseInt(settings.port, 10) || 8088;
	return `http://${host}:${port}/api/`;
}

async function runFunction(settings) {
	const params = new URLSearchParams({ Function: settings.function || '' });
	if (settings.input)
		params.set('Input', settings.input);
	if (settings.value)
		params.set('Value', settings.value);
	const url = `${apiBase(settings)}?${params}`;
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

// The state XML: inputs (key, number, title), active, preview, overlays.
async function readState(base) {
	try {
		const res = await fetch(base, { signal: AbortSignal.timeout(1500) });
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
		const overlays = [...xml.matchAll(/<overlay number="\d+">(\d+)<\/overlay>/g)].map((m) => m[1]);
		return { inputs, active: tag('active'), preview: tag('preview'), overlays };
	} catch (e) {
		return null;
	}
}

// --- keys ---------------------------------------------------------------------------------------

const keys = new Map(); // context -> { settings, shown }
let send = null;

function sendJson(obj) {
	if (send)
		send(JSON.stringify(obj));
}

// Plain coloured keys (the operator's own title is drawn on top by the Stream Deck app), as PNG:
// what every Stream Deck version draws.
const Images = {};
for (const state of ['idle', 'program', 'preview']) {
	try {
		Images[state] = 'data:image/png;base64,' +
			fs.readFileSync(path.join(__dirname, '..', 'imgs', `tally-${state}@2x.png`)).toString('base64');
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
	const byBase = new Map();
	for (const [context, key] of keys) {
		if (!key.settings.input || key.settings.tally === false)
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
				const input = state.inputs.find((i) => i.number === want || i.key.toLowerCase() === want.toLowerCase() || i.title === want);
				n = input ? input.number : '';
			}
			const onAir = n && (state.active === n || state.overlays.includes(n));
			setTally(context, onAir ? 'program' : n && state.preview === n ? 'preview' : 'idle');
		}
	}
}

async function sendInputs(context, settings) {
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
	case 'willAppear':
		keys.set(context, { settings: (payload && payload.settings) || {}, shown: null });
		setTally(context, 'idle');
		break;
	case 'willDisappear':
		keys.delete(context);
		break;
	case 'didReceiveSettings':
		if (keys.has(context)) {
			keys.get(context).settings = (payload && payload.settings) || {};
			keys.get(context).shown = null;
		}
		break;
	case 'keyDown': {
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
			sendInputs(context, keys.get(context).settings);
		break;
	case 'sendToPlugin':
		// The settings page asks for the inputs again (host / port changed, or Refresh).
		if (payload && payload.refresh)
			sendInputs(context, payload.settings || (keys.get(context) || {}).settings || {});
		break;
	default:
		break;
	}
}

log('starting', JSON.stringify({ port: args.port, uuid: args.pluginUUID }));
connect(parseInt(args.port, 10), (sender) => {
	send = sender;
	sendJson({ event: args.registerEvent, uuid: args.pluginUUID });
	log('registered');
	setInterval(pollTally, 300);
}, onMessage);
