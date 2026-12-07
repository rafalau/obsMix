// The JavaScript side of the scripts (docs/40): what a script can call. Everything that touches obsMix goes
// through ScriptRun::ask, on the interface thread; there is no file, network or system access.

#include "ScriptRun.hpp"

#include "ApiFunctions.hpp"

#include <quickjs.h>

#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QRegularExpression>
#include <QTime>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace {

constexpr size_t MemoryLimit = 64 * 1024 * 1024;
constexpr size_t StackLimit = 1024 * 1024; // the thread has 4 MB (Scripts.cpp)
// A loop without Sleep: past this many calls in a second each one waits, so the interface keeps up.
constexpr int FreeCallsPerSecond = 200;
constexpr int BusyCallWaitMs = 10;
constexpr int MaxLineLength = 2000;
constexpr int MaxTestLines = 50;

qint64 nowMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// What scripts see, over the native __ functions. A function that fails is written to the console with the
// script's line and returns false; the script goes on (an overlay it put on can still be taken off).
const char Prelude[] = R"JS(
(() => {
	const fn = __fn, info = __info, text = __text, xml = __xml, sleep = __sleep, print = __print, test = __test, problem = __problem;
	for (const n of ['__fn', '__info', '__text', '__xml', '__sleep', '__print', '__test', '__problem']) delete globalThis[n];
	const bad = (text) => {
		const m = /script:(\d+)/.exec(new Error().stack);
		problem(text, m ? Number(m[1]) : 0);
	};
	const keys = ['Input', 'Value', 'Duration', 'SelectedName', 'SelectedIndex'];
	const idOf = (i) => (i !== null && typeof i === 'object' && i.Key !== undefined ? i.Key : i);
	const call = (name, params) => {
		const p = {};
		for (const k in params) if (params[k] !== undefined && params[k] !== null) p[k] = String(idOf(params[k]));
		const why = fn(String(name), JSON.stringify(p));
		if (why) bad(name + ': ' + why);
		return !why;
	};
	const named = (o) => o !== null && typeof o === 'object' && o.Key === undefined;
	const apiFunction = (name, ...a) => {
		const p = {};
		if (named(a[0])) {
			for (const k in a[0]) p[keys.find((x) => x.toLowerCase() === k.toLowerCase()) || k] = a[0][k];
		} else keys.forEach((k, i) => { if (a[i] !== undefined && a[i] !== '') p[k] = a[i]; });
		return call(name, p);
	};
	const show = (v) => {
		if (typeof v === 'string') return v;
		if (v instanceof Error) return String(v);
		if (v !== null && typeof v === 'object') { try { return JSON.stringify(v); } catch (e) { return String(v); } }
		return String(v);
	};
	const write = (...a) => print(a.map(show).join(' '), false);

	class InputItem {
		constructor(key) { Object.defineProperty(this, 'Key', { value: key, enumerable: true }); }
		get Info() { return JSON.parse(info(this.Key)) || {}; }
		get Number() { return this.Info.number; }
		get Name() { return this.Info.title; }
		get Type() { return this.Info.type; }
		get State() { return this.Info.state; }
		get Position() { return this.Info.position; }
		get Duration() { return this.Info.duration; }
		Text(field, value) {
			if (value !== undefined) return call('SetText', { Input: this.Key, SelectedName: field || undefined, Value: value });
			return JSON.parse(text(this.Key, field === undefined ? '' : String(field)));
		}
		Function(name, ...a) {
			if (named(a[0])) return apiFunction(name, { Input: this.Key, ...a[0] });
			return apiFunction(name, this.Key, ...a);
		}
		WaitForCompletion(timeout) {
			if (test) return true;
			const end = Date.now() + (timeout === undefined ? Infinity : Number(timeout));
			while (this.State === 'Running') {
				if (Date.now() >= end) return false;
				sleep(50);
			}
			return true;
		}
	}
	const find = (id) => {
		const i = JSON.parse(info(String(idOf(id))));
		if (!i) bad('Input not found: ' + id);
		return i ? new InputItem(i.key) : null;
	};
	const Input = { Find: find };
	const quiet = (id) => { const i = JSON.parse(info(id)); return i ? new InputItem(i.key) : null; };
	Object.defineProperty(Input, 'Preview', { get: () => quiet('0') });
	Object.defineProperty(Input, 'Output', { get: () => quiet('-1') });

	const overlayIn = (n, input) => call('OverlayInput' + n + 'In', { Input: input });
	const overlayOut = (n) => call('OverlayInput' + n + 'Out', {});
	Object.assign(globalThis, {
		API: { Function: apiFunction, XML: () => xml(), Input: find },
		Input,
		Overlay: {
			Find: (n) => ({ In: (i) => overlayIn(n, i), Out: () => overlayOut(n), Off: () => call('OverlayInput' + n + 'Off', {}) }),
		},
		Console: { WriteLine: write },
		console: { log: write, info: write, warn: write, error: (...a) => print(a.map(show).join(' '), true) },
		Sleep: (ms) => sleep(Number(ms)),
		SetText: (input, field, value) => call('SetText', { Input: input, SelectedName: field || undefined, Value: value }),
		GetText: (input, field) => JSON.parse(text(String(idOf(input)), field === undefined ? '' : String(field))),
		OverlayIn: overlayIn,
		OverlayOut: overlayOut,
	});
})();
)JS";

ScriptRun *runOf(JSContext *ctx)
{
	return static_cast<ScriptRun *>(JS_GetContextOpaque(ctx));
}

QString toText(JSContext *ctx, JSValueConst v)
{
	size_t length = 0;
	const char *s = JS_ToCStringLen(ctx, &length, v);
	const QString text = s ? QString::fromUtf8(s, qsizetype(length)) : QString();
	JS_FreeCString(ctx, s);
	return text;
}

JSValue fromText(JSContext *ctx, const QString &s)
{
	const QByteArray utf8 = s.toUtf8();
	return JS_NewStringLen(ctx, utf8.constData(), size_t(utf8.size()));
}

JSValue stopped(JSContext *ctx)
{
	return JS_ThrowInternalError(ctx, "stopped");
}

// Asks the interface thread; the answer as a string.
JSValue askFor(JSContext *ctx, const ScriptRun::Work &work)
{
	QString answer;
	return runOf(ctx)->ask(work, &answer) ? fromText(ctx, answer) : stopped(ctx);
}

// __fn(name, params as JSON): "" when it worked, else why not.
JSValue jsFunction(JSContext *ctx, JSValueConst, int, JSValueConst *argv)
{
	const QString name = toText(ctx, argv[0]);
	const QJsonObject given = QJsonDocument::fromJson(toText(ctx, argv[1]).toUtf8()).object();
	QMap<QString, QString> params;
	for (auto it = given.begin(); it != given.end(); ++it)
		params.insert(it.key(), it.value().toString());
	const bool checkOnly = runOf(ctx)->test;
	return askFor(ctx, [name, params, checkOnly](Engine *engine) {
		const ApiFunctions::Result r = checkOnly ? ApiFunctions::check(engine, name, params) : ApiFunctions::run(engine, name, params);
		return r.ok ? QString() : r.text.isEmpty() ? QStringLiteral("failed") : r.text;
	});
}

// __info(input): {key, number, title, type, state, position, duration} as JSON, or "null".
JSValue jsInfo(JSContext *ctx, JSValueConst, int, JSValueConst *argv)
{
	const QString input = toText(ctx, argv[0]);
	return askFor(ctx, [input](Engine *engine) {
		const QJsonObject o = ApiFunctions::inputInfo(engine, input);
		return o.isEmpty() ? QStringLiteral("null") : QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
	});
}

// __text(input, field): the text as JSON, or "null" when there is no such title or field.
JSValue jsText(JSContext *ctx, JSValueConst, int, JSValueConst *argv)
{
	const QString input = toText(ctx, argv[0]), field = toText(ctx, argv[1]);
	return askFor(ctx, [input, field](Engine *engine) {
		QString text;
		if (!ApiFunctions::titleText(engine, input, field, &text))
			return QStringLiteral("null");
		const QByteArray list = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
		return QString::fromUtf8(list.mid(1, list.size() - 2));
	});
}

JSValue jsXml(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
	return askFor(ctx, [](Engine *engine) { return ApiFunctions::stateXml(engine); });
}

JSValue jsSleep(JSContext *ctx, JSValueConst, int, JSValueConst *argv)
{
	double ms = 0;
	if (JS_ToFloat64(ctx, &ms, argv[0]) < 0)
		return JS_EXCEPTION;
	ms = std::isfinite(ms) ? std::clamp(ms, 0.0, 86400000.0) : 0.0;
	ScriptRun *run = runOf(ctx);
	if (run->test)
		return run->over() ? stopped(ctx) : JS_UNDEFINED;
	return run->sleep(qint64(ms)) ? JS_UNDEFINED : stopped(ctx);
}

JSValue jsPrint(JSContext *ctx, JSValueConst, int, JSValueConst *argv)
{
	runOf(ctx)->print(toText(ctx, argv[0]), JS_ToBool(ctx, argv[1]) > 0);
	return JS_UNDEFINED;
}

// __problem(text, line): a function that failed.
JSValue jsProblem(JSContext *ctx, JSValueConst, int, JSValueConst *argv)
{
	int line = 0;
	JS_ToInt32(ctx, &line, argv[1]);
	runOf(ctx)->problem(toText(ctx, argv[0]), line);
	return JS_UNDEFINED;
}

int interrupted(JSContext *, void *opaque)
{
	return static_cast<ScriptRun *>(opaque)->over() ? 1 : 0;
}

// The exception waiting in `ctx`: its message and the script's line.
void takeError(JSContext *ctx, QString *message, int *line)
{
	JSValue e = JS_GetException(ctx);
	*message = toText(ctx, e);
	if (JS_IsObject(e)) {
		JSValue stack = JS_GetPropertyStr(ctx, e, "stack");
		static const QRegularExpression at(QStringLiteral("script:(\\d+)"));
		const QRegularExpressionMatch m = at.match(toText(ctx, stack));
		if (m.hasMatch())
			*line = m.captured(1).toInt();
		JS_FreeValue(ctx, stack);
	}
	JS_FreeValue(ctx, e);
	if (message->isEmpty())
		*message = QStringLiteral("Error");
}

} // namespace

void ScriptRun::execute()
{
	testEnd = nowMs() + TestMs;
	JSRuntime *rt = JS_NewRuntime();
	JSContext *ctx = rt ? JS_NewContext(rt) : nullptr;
	if (!ctx) {
		error = QStringLiteral("Out of memory");
		if (rt)
			JS_FreeRuntime(rt);
		return;
	}
	JS_SetMemoryLimit(rt, MemoryLimit);
	JS_SetMaxStackSize(rt, StackLimit);
	JS_SetInterruptHandler(rt, interrupted, this);
	JS_SetContextOpaque(ctx, this);

	JSValue global = JS_GetGlobalObject(ctx);
	auto add = [&](const char *fnName, JSCFunction *f, int args) {
		JS_SetPropertyStr(ctx, global, fnName, JS_NewCFunction(ctx, f, fnName, args));
	};
	add("__fn", jsFunction, 2);
	add("__info", jsInfo, 1);
	add("__text", jsText, 2);
	add("__xml", jsXml, 0);
	add("__sleep", jsSleep, 1);
	add("__print", jsPrint, 2);
	add("__problem", jsProblem, 2);
	JS_SetPropertyStr(ctx, global, "__test", JS_NewBool(ctx, test));
	JS_FreeValue(ctx, global);

	const QByteArray source = code.toUtf8(); // ends in a 0, as JS_Eval needs
	JSValue result = JS_Eval(ctx, Prelude, sizeof(Prelude) - 1, "obsMix", JS_EVAL_TYPE_GLOBAL);
	if (!JS_IsException(result)) {
		JS_FreeValue(ctx, result);
		result = JS_Eval(ctx, source.constData(), size_t(source.size()), "script", JS_EVAL_TYPE_GLOBAL);
	}
	bool bad = JS_IsException(result);
	JS_FreeValue(ctx, result);
	// What promises left to do.
	JSContext *jobContext = ctx;
	for (int more = 1; !bad && more > 0 && !over();) {
		more = JS_ExecutePendingJob(rt, &jobContext);
		bad = more < 0;
	}
	if (bad) {
		QString message;
		int line = 0;
		takeError(jobContext ? jobContext : ctx, &message, &line);
		testCut = test && !stopping && over();
		if (!over()) {
			if (test) {
				problem(message, line);
			} else {
				error = message;
				errorLine = line;
			}
		}
	}
	JS_FreeContext(ctx);
	JS_FreeRuntime(rt);
}

bool ScriptRun::over() const
{
	return stopping.load(std::memory_order_relaxed) || (test && nowMs() >= testEnd);
}

void ScriptRun::problem(const QString &text, int line)
{
	print(line > 0 ? QStringLiteral("line %1: %2").arg(line).arg(text) : text, true);
	if (test && error.isEmpty()) {
		error = text;
		errorLine = line;
	}
}

void ScriptRun::requestStop()
{
	std::lock_guard<std::mutex> lock(mutex);
	stopping = true;
	wake.notify_all();
}

void ScriptRun::detach()
{
	std::lock_guard<std::mutex> lock(mutex);
	stopping = true;
	detached = true;
	wake.notify_all();
}

bool ScriptRun::post(std::function<void()> f)
{
	std::lock_guard<std::mutex> lock(mutex); // the owner can't go away in between (detach)
	if (detached)
		return false;
	QMetaObject::invokeMethod(owner, std::move(f), Qt::QueuedConnection);
	return true;
}

bool ScriptRun::sleep(qint64 ms)
{
	std::unique_lock<std::mutex> lock(mutex);
	return !wake.wait_for(lock, std::chrono::milliseconds(ms), [this] { return stopping.load(); });
}

bool ScriptRun::ask(const Work &work, QString *answer)
{
	if (over())
		return false;
	const qint64 now = nowMs();
	if (now - windowStart >= 1000) {
		windowStart = now;
		callsInWindow = 0;
	}
	if (++callsInWindow > FreeCallsPerSecond && !sleep(BusyCallWaitMs))
		return false;

	// Lives as long as either side needs it: a stopped script does not wait for its answer.
	struct Call {
		bool done = false;
		QString answer;
	};
	auto call = std::make_shared<Call>();
	auto self = shared_from_this();
	if (!post([self, call, work] {
		    if (self->stopping)
			    return; // stopped meanwhile: nothing more is done
		    const QString result = work(self->engine);
		    std::lock_guard<std::mutex> lock(self->mutex);
		    call->answer = result;
		    call->done = true;
		    self->wake.notify_all();
	    }))
		return false;
	std::unique_lock<std::mutex> lock(mutex);
	wake.wait(lock, [&] { return call->done || stopping; });
	if (stopping)
		return false;
	*answer = call->answer;
	return true;
}

void ScriptRun::print(const QString &text, bool isError)
{
	if (test && ++testLines > MaxTestLines)
		return; // a loop: the first lines say enough
	const QString line = QStringLiteral("%1  %2: %3")
				     .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")),
					  test ? QStringLiteral("Test of ") + name : name, text.left(MaxLineLength));
	bool tell = false;
	{
		std::lock_guard<std::mutex> lock(console->mutex);
		console->lines.push_back({line, isError});
		while (console->lines.size() > ScriptConsole::MaxLines)
			console->lines.pop_front();
		tell = !console->told;
		console->told = true;
	}
	if (tell) {
		auto *scripts = static_cast<Scripts *>(owner);
		post([scripts] { emit scripts->consoleChanged(); });
	}
}
