#include "MediaProbe.hpp"

extern "C" {
#include <libavformat/avformat.h>
}

qint64 MediaProbe::durationMs(const QString &path)
{
	AVFormatContext *context = nullptr;
	const QByteArray utf8 = path.toUtf8();
	if (avformat_open_input(&context, utf8.constData(), nullptr, nullptr) < 0)
		return -1;

	qint64 duration = -1;
	if (avformat_find_stream_info(context, nullptr) >= 0 && context->duration != AV_NOPTS_VALUE &&
	    context->duration > 0)
		duration = context->duration / (AV_TIME_BASE / 1000);

	avformat_close_input(&context);
	return duration;
}
