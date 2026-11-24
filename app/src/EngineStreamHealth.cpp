// How each stream's connection is doing (docs/21): libobs's output signals (start, reconnect,
// reconnect_success, stop with its code) become a state per channel - live, reconnecting, failed -
// and a log of what happened, with the time and the reason. The signals come on the output's own
// threads; everything is handed to the UI thread.
#include "Engine.hpp"

#include <QDateTime>
#include <QMetaObject>

#include <obs.h>

namespace {

enum Kind { Started, Lost, Back, Stopped };

struct SignalContext {
	Engine *engine;
	int channel;
};
SignalContext contexts[StreamSettings::Count];

QString reasonOf(int code, const char *lastError)
{
	switch (code) {
	case OBS_OUTPUT_BAD_PATH:
		return Engine::tr("the server URL is wrong");
	case OBS_OUTPUT_CONNECT_FAILED:
		return Engine::tr("could not connect to the server (internet, firewall or URL)");
	case OBS_OUTPUT_INVALID_STREAM:
		return Engine::tr("the server refused the stream key");
	case OBS_OUTPUT_DISCONNECTED:
		return Engine::tr("the connection dropped and did not come back");
	case OBS_OUTPUT_UNSUPPORTED:
		return Engine::tr("the server does not accept this format");
	case OBS_OUTPUT_ENCODE_ERROR:
		return Engine::tr("the video encoder failed");
	default:
		break;
	}
	return lastError && *lastError ? QString::fromUtf8(lastError) : Engine::tr("error %1").arg(code);
}

// The same functions connect and disconnect (a lambda each time would be a different one).
void onStart(void *d, calldata_t *cd)
{
	Engine::streamSignal(d, cd, Started);
}
void onLost(void *d, calldata_t *cd)
{
	Engine::streamSignal(d, cd, Lost);
}
void onBack(void *d, calldata_t *cd)
{
	Engine::streamSignal(d, cd, Back);
}
void onStop(void *d, calldata_t *cd)
{
	Engine::streamSignal(d, cd, Stopped);
}

} // namespace

void Engine::streamSignal(void *data, calldata_t *cd, int kind)
{
	auto *ctx = static_cast<SignalContext *>(data);
	Engine *engine = ctx->engine;
	const int channel = ctx->channel;
	const int code = kind == Stopped ? int(calldata_int(cd, "code")) : 0;
	QString reason;
	if (kind == Stopped && code != OBS_OUTPUT_SUCCESS) {
		auto *output = static_cast<obs_output_t *>(calldata_ptr(cd, "output"));
		reason = reasonOf(code, output ? obs_output_get_last_error(output) : nullptr);
	}
	QMetaObject::invokeMethod(
		engine, [engine, channel, kind, code, reason] { engine->onStreamEvent(channel, kind, code, reason); },
		Qt::QueuedConnection);
}

void Engine::watchStream(int channel)
{
	StreamRuntime &rt = streams[size_t(channel)];
	if (!rt.output)
		return;
	contexts[channel] = {this, channel};
	signal_handler_t *sh = obs_output_get_signal_handler(rt.output);
	void *ctx = &contexts[channel];
	signal_handler_connect(sh, "start", onStart, ctx);
	signal_handler_connect(sh, "reconnect", onLost, ctx);
	signal_handler_connect(sh, "reconnect_success", onBack, ctx);
	signal_handler_connect(sh, "stop", onStop, ctx);
	rt.watched = true;
}

void Engine::unwatchStream(StreamRuntime &rt)
{
	// Before the output is stopped by force or destroyed: no "stop" from a release reaches the log.
	if (!rt.output || !rt.watched)
		return;
	signal_handler_t *sh = obs_output_get_signal_handler(rt.output);
	for (int c = 0; c < StreamSettings::Count; c++) {
		if (&streams[size_t(c)] != &rt)
			continue;
		void *ctx = &contexts[c];
		signal_handler_disconnect(sh, "start", onStart, ctx);
		signal_handler_disconnect(sh, "reconnect", onLost, ctx);
		signal_handler_disconnect(sh, "reconnect_success", onBack, ctx);
		signal_handler_disconnect(sh, "stop", onStop, ctx);
	}
	rt.watched = false;
}

void Engine::onStreamEvent(int channel, int kind, int code, const QString &reason)
{
	StreamStatus &s = streamStatus[size_t(channel)];
	const StreamSettings &st = streamConfigs[size_t(channel)];
	const QString name = st.name.isEmpty() ? tr("Stream %1").arg(channel + 1) : st.name;
	QString text;
	bool problem = false;
	switch (kind) {
	case Started:
		s.health = StreamHealth::Live;
		s.problem.clear();
		text = tr("%1: on air").arg(name);
		break;
	case Lost:
		if (s.health == StreamHealth::Reconnecting) {
			// Each new try that fails: in the log, but no new notice on the screen.
			addStreamLog(tr("%1: still reconnecting...").arg(name), true);
			return;
		}
		s.health = StreamHealth::Reconnecting;
		s.problem = tr("connection lost, reconnecting");
		text = tr("%1: connection lost - reconnecting...").arg(name);
		problem = true;
		break;
	case Back:
		s.health = StreamHealth::Live;
		s.problem.clear();
		text = tr("%1: reconnected").arg(name);
		break;
	case Stopped:
		if (code == OBS_OUTPUT_SUCCESS) {
			s.health = StreamHealth::Off;
			s.problem.clear();
			text = tr("%1: stopped").arg(name);
		} else {
			s.health = StreamHealth::Failed;
			s.problem = reason;
			text = tr("%1: STOPPED - %2").arg(name, reason);
			problem = true;
		}
		break;
	}
	addStreamLog(text, problem);
	emit streamEvent(channel, text, problem);
	emit stateChanged();
}

void Engine::addStreamLog(const QString &text, bool problem)
{
	streamLogLines << QStringLiteral("%1  %2").arg(QDateTime::currentDateTime().toString(QStringLiteral("dd/MM HH:mm:ss")), text);
	while (streamLogLines.size() > 300)
		streamLogLines.removeFirst();
	blog(problem ? LOG_WARNING : LOG_INFO, "[obsMix stream] %s", text.toUtf8().constData());
}

void Engine::streamStartFailed(int channel, const QString &why)
{
	StreamStatus &s = streamStatus[size_t(channel)];
	s.health = StreamHealth::Failed;
	s.problem = why;
	const StreamSettings &st = streamConfigs[size_t(channel)];
	const QString name = st.name.isEmpty() ? tr("Stream %1").arg(channel + 1) : st.name;
	const QString text = tr("%1: did not start - %2").arg(name, why);
	addStreamLog(text, true);
	emit streamEvent(channel, text, true);
	emit stateChanged();
}

Engine::StreamHealth Engine::streamHealth(int channel) const
{
	return channel >= 0 && channel < StreamSettings::Count ? streamStatus[size_t(channel)].health : StreamHealth::Off;
}

QString Engine::streamProblem(int channel) const
{
	return channel >= 0 && channel < StreamSettings::Count ? streamStatus[size_t(channel)].problem : QString();
}

bool Engine::streamTrouble() const
{
	for (const StreamStatus &s : streamStatus)
		if (s.health == StreamHealth::Reconnecting || s.health == StreamHealth::Failed)
			return true;
	return false;
}

bool Engine::streamReconnecting() const
{
	for (const StreamStatus &s : streamStatus)
		if (s.health == StreamHealth::Reconnecting)
			return true;
	return false;
}

void Engine::clearStreamFailures()
{
	for (StreamStatus &s : streamStatus)
		if (s.health == StreamHealth::Failed) {
			s.health = StreamHealth::Off;
			s.problem.clear();
		}
	emit stateChanged();
}
