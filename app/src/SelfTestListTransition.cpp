// --selftest: how a List goes from one item to the next (docs/07): a Fade really mixes both videos, a Stinger
// cuts at its cut point and, with Auto Next, on the end of the item; and it passes above the overlays, also the
// one of a transition button (docs/36). Read on the Program output itself, every frame.
// OBSMIX_SELFTEST_ONLY=listtransition runs only these.

#include "SelfTest.hpp"

#include "Engine.hpp"

#include <obs.h>
#include <util/platform.h>

#include <QDir>
#include <QFile>

extern "C" {
#include <libavformat/avformat.h>
}

#include <cstring>
#include <mutex>

bool SelfTest::writeTestVideo(const QString &path, int frames, const std::function<uint32_t(int, int, int)> &bgra)
{
	constexpr int W = 320, H = 180;
	AVFormatContext *f = nullptr;
	const QByteArray name = path.toUtf8();
	if (avformat_alloc_output_context2(&f, nullptr, "mov", name.constData()) < 0)
		return false;
	AVStream *s = avformat_new_stream(f, nullptr);
	s->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
	s->codecpar->codec_id = AV_CODEC_ID_RAWVIDEO;
	s->codecpar->codec_tag = MKTAG('B', 'G', 'R', 'A');
	s->codecpar->format = AV_PIX_FMT_BGRA;
	s->codecpar->bits_per_coded_sample = 32;
	s->codecpar->width = W;
	s->codecpar->height = H;
	s->time_base = {1, 25};
	s->avg_frame_rate = {25, 1};
	bool ok = avio_open(&f->pb, name.constData(), AVIO_FLAG_WRITE) >= 0 && avformat_write_header(f, nullptr) >= 0;
	AVPacket *packet = av_packet_alloc();
	for (int n = 0; ok && n < frames; n++) {
		ok = av_new_packet(packet, W * H * 4) >= 0;
		if (!ok)
			break;
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++) {
				const uint32_t pixel = bgra(x * 2 / W, y * 2 / H, n); // the quarter it is in
				memcpy(packet->data + (y * W + x) * 4, &pixel, 4);
			}
		packet->stream_index = 0;
		packet->pts = packet->dts = av_rescale_q(n, {1, 25}, s->time_base);
		packet->duration = av_rescale_q(1, {1, 25}, s->time_base);
		packet->flags = AV_PKT_FLAG_KEY;
		ok = av_write_frame(f, packet) >= 0;
		av_packet_unref(packet);
	}
	av_packet_free(&packet);
	if (ok)
		ok = av_write_trailer(f) >= 0;
	if (f->pb)
		avio_closep(&f->pb);
	avformat_free_context(f);
	return ok;
}

namespace {

constexpr uint32_t Red = 0xFFFF0000, Blue = 0xFF0000FF, Green = 0xFF00FF00, White = 0xFFFFFFFF; // 0xAARRGGBB

struct Shot {
	uint64_t ts;
	int under[3]; // r, g, b of a point where the stinger is clear
	int top[3];   // ...and of one where it is white
};

std::mutex shotsMutex;
std::vector<Shot> shots;

void onFrame(void *, struct video_data *frame)
{
	const auto at = [frame](uint32_t x, uint32_t y, int *rgb) {
		const uint8_t *p = frame->data[0] + size_t(y) * frame->linesize[0] + size_t(x) * 4;
		rgb[0] = p[2];
		rgb[1] = p[1];
		rgb[2] = p[0];
	};
	Shot s;
	s.ts = frame->timestamp;
	at(150, 85, s.under);
	at(40, 22, s.top);
	std::lock_guard<std::mutex> lock(shotsMutex);
	shots.push_back(s);
}

struct ListTest {
	QStringList files;
	QString stinger;
	Input *list = nullptr, *overlay = nullptr, *other = nullptr;
	uint64_t at = 0; // the operator's click
	std::vector<Shot> take()
	{
		std::lock_guard<std::mutex> lock(shotsMutex);
		std::vector<Shot> out;
		for (const Shot &s : shots)
			if (s.ts >= at)
				out.push_back(s);
		return out;
	}
	double ms(const Shot &s) const { return double(s.ts - at) / 1e6; }
};

bool is(const int *rgb, int channel)
{
	return rgb[channel] > 200 && rgb[(channel + 1) % 3] < 60 && rgb[(channel + 2) % 3] < 60;
}

bool white(const int *rgb)
{
	return rgb[0] > 220 && rgb[1] > 220 && rgb[2] > 220;
}

} // namespace

void SelfTest::addListTransitionChecks()
{
	auto st = std::make_shared<ListTest>();
	add(0, [this, st] {
		const QDir dir = QDir::temp();
		const std::pair<const char *, uint32_t> videos[] = {{"red", Red}, {"blue", Blue}, {"green", Green}};
		bool ok = true;
		for (const auto &[name, colour] : videos) {
			st->files << dir.filePath(QStringLiteral("obsmix-selftest-%1.mov").arg(QLatin1String(name)));
			ok &= writeTestVideo(st->files.back(), 125, [c = colour](int, int, int) { return c; }); // 5 s
		}
		st->stinger = dir.filePath(QStringLiteral("obsmix-selftest-list-stinger.mov"));
		ok &= writeTestVideo(st->stinger, 50, [](int x, int y, int) { return x == 0 && y == 0 ? White : 0u; }); // 2 s
		if (!ok)
			blog(LOG_WARNING, "[selftest] could not write the List transition videos");
		st->list = engine->addListInput(QStringLiteral("selftest list transition"), st->files);
		st->other = engine->addColourInput(Qt::black, QStringLiteral("selftest black"));
		engine->cutDirect(st->list);
		struct video_scale_info conv = {VIDEO_FORMAT_BGRA, 192, 108, VIDEO_RANGE_FULL, VIDEO_CS_709};
		obs_add_raw_video_callback(&conv, onFrame, nullptr);
	});
	add(1000, [this, st] {
		if (!engine->isPlaying(st->list))
			engine->togglePlay(st->list);
		engine->setListTransition(st->list, ListTransition::Fade, 1000, {});
	});
	add(800, [this, st] {
		st->at = os_gettime_ns();
		engine->listNext(st->list); // red -> blue
	});
	add(2000, [this, st] {
		double first = -1, last = -1;
		int mixed = 0, odd = 0;
		for (const Shot &s : st->take()) {
			const int r = s.under[0], g = s.under[1], b = s.under[2];
			if (r > 25 && b > 25) {
				mixed++;
				if (first < 0)
					first = st->ms(s);
				last = st->ms(s);
			}
			if (r + b < 180 || g > 60)
				odd++; // a dark frame, or another video
		}
		const std::vector<Shot> all = st->take();
		const bool ends = !all.empty() && is(all.back().under, 2);
		check(QStringLiteral("List, Fade entre videos: mistura os dois e termina no novo, sem tela preta"),
		      mixed >= 18 && odd == 0 && ends && last - first > 600 && last < 1400,
		      QStringLiteral("%1 mixed frames from %2 to %3 ms (1000 ms asked), %4 wrong, ends on the new %5")
			      .arg(mixed)
			      .arg(first, 0, 'f', 0)
			      .arg(last, 0, 'f', 0)
			      .arg(odd)
			      .arg(ends));
		// Now a Stinger (2 s, cut at 1200 ms), to an item that was not open ahead.
		StingerSettings stinger;
		stinger.path = st->stinger;
		stinger.pointMs = 1200;
		engine->setListTransition(st->list, ListTransition::Stinger, 1000, stinger);
	});
	add(500, [this, st] {
		st->at = os_gettime_ns();
		engine->listGoTo(st->list, 0, true); // blue -> red
	});
	add(3000, [this, st] {
		double shown = -1, gone = -1, cut = -1;
		int wrong = 0;
		for (const Shot &s : st->take()) {
			if (white(s.top)) {
				if (shown < 0)
					shown = st->ms(s);
				gone = st->ms(s);
			}
			if (cut < 0 && is(s.under, 0))
				cut = st->ms(s);
			if (!is(s.under, cut < 0 ? 2 : 0))
				wrong++;
		}
		check(QStringLiteral("List, Stinger: troca no ponto de corte, sem tela preta"),
		      shown >= 0 && shown < 200 && cut - shown > 1100 && cut - shown < 1300 && gone - shown > 1800 && wrong == 0,
		      QStringLiteral("stinger on screen %1-%2 ms, the video under it switched %3 ms into it (1200), %4 wrong frames")
			      .arg(shown, 0, 'f', 0)
			      .arg(gone, 0, 'f', 0)
			      .arg(cut - shown, 0, 'f', 0)
			      .arg(wrong));
	});
	// The red video (5 s) ends by itself: the Stinger has to be at its cut point then. It started at the cut above.
	add(4200, [this, st] {
		double shown = -1, cut = -1, before = -1;
		int wrong = 0;
		for (const Shot &s : st->take()) {
			const double ms = st->ms(s);
			if (before < 0 && is(s.under, 0))
				before = ms; // red came in
			if (ms > 2800 && shown < 0 && white(s.top))
				shown = ms;
			if (ms > 2800 && cut < 0 && is(s.under, 2))
				cut = ms;
			if (!is(s.under, 0) && !is(s.under, 2))
				wrong++;
		}
		check(QStringLiteral("List, Stinger com Auto Next: comeca antes e corta no fim do video"),
		      shown > 0 && cut - shown > 1050 && cut - shown < 1350 && cut - before > 4750 && cut - before < 5150 && wrong == 0,
		      QStringLiteral("stinger %1 ms before the change (1200); the video was on for %2 of 5000 ms; %3 wrong frames")
			      .arg(cut - shown, 0, 'f', 0)
			      .arg(cut - before, 0, 'f', 0)
			      .arg(wrong));
		// Above the overlays: overlay 1 covers everything in green.
		st->overlay = engine->addColourInput(Qt::green, QStringLiteral("selftest green"));
		engine->toggleOverlay(0, st->overlay);
	});
	add(1200, [this, st] {
		st->at = os_gettime_ns();
		engine->listNext(st->list);
	});
	add(1800, [this, st] {
		int above = 0, covered = 0;
		for (const Shot &s : st->take()) {
			above += white(s.top);
			covered += is(s.under, 1);
		}
		check(QStringLiteral("List, Stinger passa acima dos overlays"), above > 25 && covered > 25,
		      QStringLiteral("%1 frames with the stinger over overlay 1, %2 with the overlay beside it").arg(above).arg(covered));
	});
	add(1500, [this, st] {
		StingerSettings stinger;
		stinger.path = st->stinger;
		stinger.pointMs = 1000;
		engine->setSlotStinger(3, stinger);
		engine->setPreview(st->other);
	});
	add(1500, [this, st] {
		st->at = os_gettime_ns();
		engine->transition(3);
	});
	add(2800, [this, st] {
		int above = 0;
		for (const Shot &s : st->take())
			above += white(s.top);
		const std::vector<Shot> all = st->take();
		const bool over = !all.empty() && is(all.back().top, 1);
		check(QStringLiteral("Stinger do botao de transicao passa acima dos overlays"), above > 45 && over,
		      QStringLiteral("%1 frames of about 60 over overlay 1, gone at the end %2").arg(above).arg(over));
		obs_remove_raw_video_callback(onFrame, nullptr);
		engine->removeSlotStinger(3);
		engine->setSlotType(3, QStringLiteral("Swipe"));
		engine->overlayOut(0, true);
		for (Input *in : {st->overlay, st->other, st->list})
			engine->removeInput(in);
		{
			std::lock_guard<std::mutex> lock(shotsMutex);
			shots.clear();
		}
	});
	add(1000, [st] {
		for (const QString &file : st->files + QStringList{st->stinger})
			QFile::remove(file);
	});
}
