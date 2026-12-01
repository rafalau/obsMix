#include "SystemMute.hpp"

#if defined(__linux__)
#include <pulse/pulseaudio.h>

#include <util/platform.h>

namespace {

struct Found {
	bool done = false;
	bool muted = false;
	QString description;
};

// Runs the loop until `ready` or ~2 s: never stuck behind a sound server that does not answer.
template<typename Ready> bool runUntil(pa_mainloop *loop, Ready ready)
{
	for (int i = 0; i < 400; i++) {
		while (pa_mainloop_iterate(loop, 0, nullptr) > 0) {
		}
		if (ready())
			return true;
		os_sleep_ms(5);
	}
	return false;
}

void sourceInfo(pa_context *, const pa_source_info *info, int eol, void *data)
{
	auto *f = static_cast<Found *>(data);
	if (eol) {
		f->done = true;
		return;
	}
	if (info) {
		f->muted = info->mute;
		f->description = QString::fromUtf8(info->description ? info->description : info->name);
	}
}

bool waitFor(pa_mainloop *loop, pa_operation *op)
{
	if (!op)
		return false;
	const bool ok = runUntil(loop, [op] { return pa_operation_get_state(op) != PA_OPERATION_RUNNING; });
	pa_operation_unref(op);
	return ok;
}

} // namespace

QStringList SystemMute::unmute(const QStringList &devices)
{
	QStringList unmuted;
	if (devices.isEmpty())
		return unmuted;
	pa_mainloop *loop = pa_mainloop_new();
	pa_context *ctx = pa_context_new(pa_mainloop_get_api(loop), "obsMix device check");
	if (ctx && pa_context_connect(ctx, nullptr, PA_CONTEXT_NOFLAGS, nullptr) >= 0 &&
	    runUntil(loop, [ctx] {
		    const pa_context_state_t s = pa_context_get_state(ctx);
		    return s == PA_CONTEXT_READY || !PA_CONTEXT_IS_GOOD(s);
	    }) &&
	    pa_context_get_state(ctx) == PA_CONTEXT_READY) {
		for (const QString &device : devices) {
			const QByteArray name =
				device.isEmpty() || device == QLatin1String("default") ? QByteArray("@DEFAULT_SOURCE@") : device.toUtf8();
			Found f;
			if (!waitFor(loop, pa_context_get_source_info_by_name(ctx, name.constData(), sourceInfo, &f)) || !f.muted)
				continue;
			if (waitFor(loop, pa_context_set_source_mute_by_name(ctx, name.constData(), 0, nullptr, nullptr)))
				unmuted << f.description;
		}
	}
	if (ctx) {
		pa_context_disconnect(ctx);
		pa_context_unref(ctx);
	}
	pa_mainloop_free(loop);
	return unmuted;
}

// --- the watcher ---------------------------------------------------------------------------------

#include <mutex>

namespace {

struct Watcher {
	std::mutex mutex; // devices and callback (set from the interface thread, read on the sound server's)
	QList<QByteArray> devices;
	std::function<void(const QString &)> unmuted;
	pa_threaded_mainloop *loop = nullptr;
	pa_context *ctx = nullptr;
};

Watcher &watcher()
{
	static Watcher w;
	return w;
}

void watchedInfo(pa_context *ctx, const pa_source_info *info, int eol, void *)
{
	if (eol || !info || !info->mute)
		return;
	pa_operation *op = pa_context_set_source_mute_by_index(ctx, info->index, 0, nullptr, nullptr);
	if (op)
		pa_operation_unref(op);
	Watcher &w = watcher();
	std::function<void(const QString &)> unmuted;
	{
		std::lock_guard<std::mutex> lock(w.mutex);
		unmuted = w.unmuted;
	}
	if (unmuted)
		unmuted(QString::fromUtf8(info->description ? info->description : info->name));
}

void checkWatched(pa_context *ctx)
{
	Watcher &w = watcher();
	QList<QByteArray> devices;
	{
		std::lock_guard<std::mutex> lock(w.mutex);
		devices = w.devices;
	}
	for (const QByteArray &name : devices)
		if (pa_operation *op = pa_context_get_source_info_by_name(ctx, name.constData(), watchedInfo, nullptr))
			pa_operation_unref(op);
}

void sourceEvent(pa_context *ctx, pa_subscription_event_type_t type, uint32_t, void *)
{
	const auto facility = type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;
	if (facility == PA_SUBSCRIPTION_EVENT_SOURCE || facility == PA_SUBSCRIPTION_EVENT_SERVER)
		checkWatched(ctx); // a few devices: just look at each of them again
}

void contextState(pa_context *ctx, void *)
{
	if (pa_context_get_state(ctx) != PA_CONTEXT_READY)
		return;
	pa_context_set_subscribe_callback(ctx, sourceEvent, nullptr);
	if (pa_operation *op = pa_context_subscribe(
		    ctx, pa_subscription_mask_t(PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SERVER), nullptr, nullptr))
		pa_operation_unref(op);
	checkWatched(ctx);
}

} // namespace

void SystemMute::watch(const QStringList &devices, std::function<void(const QString &)> unmuted)
{
	Watcher &w = watcher();
	QList<QByteArray> names;
	for (const QString &device : devices)
		names << (device.isEmpty() || device == QLatin1String("default") ? QByteArray("@DEFAULT_SOURCE@")
										 : device.toUtf8());
	{
		std::lock_guard<std::mutex> lock(w.mutex);
		w.devices = names;
		w.unmuted = std::move(unmuted);
	}
	if (!w.loop) {
		w.loop = pa_threaded_mainloop_new();
		if (!w.loop || pa_threaded_mainloop_start(w.loop) < 0) {
			if (w.loop)
				pa_threaded_mainloop_free(w.loop);
			w.loop = nullptr;
			return;
		}
	}
	pa_threaded_mainloop_lock(w.loop);
	// (Re)connect when there is no live connection (first time, or the sound server restarted).
	if (!w.ctx || !PA_CONTEXT_IS_GOOD(pa_context_get_state(w.ctx))) {
		if (w.ctx) {
			pa_context_disconnect(w.ctx);
			pa_context_unref(w.ctx);
		}
		w.ctx = pa_context_new(pa_threaded_mainloop_get_api(w.loop), "obsMix mute guard");
		if (w.ctx) {
			pa_context_set_state_callback(w.ctx, contextState, nullptr);
			if (pa_context_connect(w.ctx, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
				pa_context_unref(w.ctx);
				w.ctx = nullptr;
			}
		}
	} else if (pa_context_get_state(w.ctx) == PA_CONTEXT_READY) {
		checkWatched(w.ctx); // the list may have changed
	}
	pa_threaded_mainloop_unlock(w.loop);
}

#else

QStringList SystemMute::unmute(const QStringList &)
{
	return {};
}

void SystemMute::watch(const QStringList &, std::function<void(const QString &)>) {}

#endif
