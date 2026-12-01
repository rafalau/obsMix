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

#else

QStringList SystemMute::unmute(const QStringList &)
{
	return {};
}

#endif
