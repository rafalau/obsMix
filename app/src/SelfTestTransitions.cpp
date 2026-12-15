// --selftest: the transition effects (docs/36). obsMix's own (Zoom, Cube...) compile, are changing the
// picture half way and end on the new input; a Stinger button reads its video's length and switches the Output.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "ShaderTransitions.hpp"
#include "VideoFrames.hpp"

#include <QDir>
#include <QFile>
#include <QImage>

extern "C" {
#include <libavformat/avformat.h>
}

#include <memory>

namespace {

// A 2 s, 25 fps see-through video (no encoder needed: raw BGRA), whose top-left quarter of frame n has the
// blue value n * 4 and is solid: the picture underneath shows through the rest, and a frame tells its number.
bool writeClearVideo(const QString &path)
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
	for (int n = 0; ok && n < 50; n++) {
		ok = av_new_packet(packet, W * H * 4) >= 0;
		if (!ok)
			break;
		memset(packet->data, 0, size_t(packet->size));
		for (int y = 0; y < H / 2; y++)
			for (int x = 0; x < W / 2; x++) {
				packet->data[(y * W + x) * 4] = uint8_t(n * 4);
				packet->data[(y * W + x) * 4 + 3] = 255;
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
	avio_closep(&f->pb);
	avformat_free_context(f);
	return ok;
}

struct TransitionTest {
	QString clear; // the see-through stinger
	std::unique_ptr<VideoFrames> frames;
	QMap<qint64, QImage> seen;
	bool before = false, after = false;
	Input *red = nullptr, *blue = nullptr;
	QStringList mixed;  // effects that were changing half way
	QStringList failed; // effects that did not (with what they showed)
	QStringList ended;  // effects that did not end on the new input
};

// Mostly-red and mostly-blue pixels of a picture (every 16th; the Output is drawn at its full size).
std::pair<int, int> redBlue(const QImage &image)
{
	int red = 0, blue = 0;
	for (int y = 0; y < image.height(); y += 16)
		for (int x = 0; x < image.width(); x += 16) {
			const QRgb p = image.pixel(x, y);
			if (qRed(p) > 150 && qBlue(p) < 100)
				red++;
			else if (qBlue(p) > 150 && qRed(p) < 100)
				blue++;
		}
	return {red, blue};
}

const char *const OwnEffects[] = {"Zoom", "CrossZoom", "Fly", "FlyRotate", "Merge", "Cube", "CubeZoom"};

} // namespace

void SelfTest::addTransitionChecks()
{
	auto st = std::make_shared<TransitionTest>();
	add(0, [this, st] {
		st->red = engine->addColourInput(Qt::red, QStringLiteral("selftest red"));
		st->blue = engine->addColourInput(Qt::blue, QStringLiteral("selftest blue"));
		engine->cutDirect(st->red);
	});
	for (const char *effect : OwnEffects) {
		// From whichever is on air to the other one, 2 s; looked at after 1 s, then at the end.
		add(400, [this, st, effect] {
			Input *to = engine->program() == st->red ? st->blue : st->red;
			engine->setPreview(to);
			engine->transitionEffect(QString::fromLatin1(effect), 2000);
		});
		add(1000, [this, st, effect] {
			OBSSourceAutoRelease output = obs_get_output_source(0);
			const auto [red, blue] = redBlue(render(output, 1920, 1080));
			const int total = (1920 / 16) * (1080 / 16);
			// Half way it is neither the old picture alone nor the new one (both, blended or blurred).
			if (red < total * 9 / 10 && blue < total * 9 / 10)
				st->mixed << QString::fromLatin1(effect);
			else
				st->failed << QStringLiteral("%1 (red %2, blue %3)").arg(QLatin1String(effect)).arg(red).arg(blue);
		});
		add(1300, [this, st, effect] {
			OBSSourceAutoRelease output = obs_get_output_source(0);
			const auto [red, blue] = redBlue(render(output, 1920, 1080));
			const bool blueOn = engine->program() == st->blue;
			const int total = (1920 / 16) * (1080 / 16);
			if ((blueOn ? blue : red) < total * 9 / 10)
				st->ended << QString::fromLatin1(effect);
		});
	}
	add(0, [this, st] {
		check(QStringLiteral("transicoes proprias: compilam e no meio nao e so a imagem antiga nem so a nova"),
		      ShaderTransitions::failedCount() == 0 && st->failed.isEmpty(),
		      QStringLiteral("shaders %1 ok / %2 failed; mixed: %3; not: %4")
			      .arg(ShaderTransitions::compiledCount())
			      .arg(ShaderTransitions::failedCount())
			      .arg(st->mixed.join(QLatin1Char(' ')), st->failed.join(QStringLiteral(", "))));
		check(QStringLiteral("transicoes proprias: terminam na imagem nova inteira"), st->ended.isEmpty(),
		      QStringLiteral("not ending on the new picture: %1").arg(st->ended.join(QLatin1Char(' '))));
		// A Stinger on button 4 with the first test video, the switch half a second in.
		StingerSettings stinger;
		stinger.path = files.value(0);
		stinger.pointMs = 500;
		engine->setSlotStinger(3, stinger);
	});
	add(2500, [this, st] {
		const TransitionSlot &slot = engine->slot(3);
		Input *to = engine->program() == st->red ? st->blue : st->red;
		engine->setPreview(to);
		engine->transition(3);
		const bool switched = engine->program() == to;
		check(QStringLiteral("stinger: le a duracao do video e corta"),
		      slot.typeId == QLatin1String("Stinger") && slot.stingerLengthMs > 1000 &&
			      engine->slotRunMs(3) == int(slot.stingerLengthMs) + 250 && switched,
		      QStringLiteral("type %1, video %2 ms, runs %3 ms, switched %4")
			      .arg(slot.typeId)
			      .arg(slot.stingerLengthMs)
			      .arg(engine->slotRunMs(3))
			      .arg(switched));
	});
	// The cut point: with a see-through stinger the picture underneath is the old one until that moment and the
	// new one from it. And the Stinger window's pictures are the frames of the moments asked for.
	add(0, [this, st] {
		st->clear = QDir::temp().filePath(QStringLiteral("obsmix-selftest-stinger.mov"));
		const bool written = writeClearVideo(st->clear);
		StingerSettings stinger;
		stinger.path = st->clear;
		stinger.pointMs = 1200;
		engine->setSlotStinger(3, stinger);
		st->frames = std::make_unique<VideoFrames>();
		QObject::connect(st->frames.get(), &VideoFrames::frameReady, this,
				 [st](const QString &, qint64 ms, const QImage &image) { st->seen[ms] = image; });
		st->frames->open(written ? st->clear : QString());
		engine->cutDirect(st->red);
	});
	add(700, [st] { st->frames->request(1200); });
	add(400, [st] { st->frames->request(219); });
	add(400, [this, st] {
		engine->setPreview(st->blue);
		engine->transition(3);
	});
	auto under = [](bool wantBlue) { // the right half: the stinger is clear there
		OBSSourceAutoRelease output = obs_get_output_source(0);
		const QImage image = render(output, 1920, 1080);
		const QColor c = image.isNull() ? QColor() : image.pixelColor(1600, 900);
		return wantBlue ? c.blue() > 200 && c.red() < 60 : c.red() > 200 && c.blue() < 60;
	};
	add(1050, [st, under] { st->before = under(false); });
	add(300, [this, st, under] {
		st->after = under(true);
		check(QStringLiteral("stinger: a imagem de baixo troca no ponto de corte escolhido (1200 ms)"), st->before && st->after,
		      QStringLiteral("old picture at ~1050 ms %1, new at ~1350 ms %2").arg(st->before).arg(st->after));
		// 1200 ms = frame 30 (blue 120); 219 ms = still frame 5 (blue 20).
		const QImage a = st->seen.value(1200), b = st->seen.value(219);
		const QColor ca = a.isNull() ? QColor() : a.pixelColor(40, 40), cb = b.isNull() ? QColor() : b.pixelColor(40, 40);
		const int clear = a.isNull() ? -1 : a.pixelColor(300, 170).alpha();
		check(QStringLiteral("stinger: a janela mostra o quadro do instante escolhido, com a transparencia"),
		      ca.blue() == 120 && cb.blue() == 20 && ca.alpha() == 255 && clear == 0,
		      QStringLiteral("frame at 1200 ms: blue %1 (120), at 219 ms: %2 (20), clear part alpha %3")
			      .arg(ca.blue())
			      .arg(cb.blue())
			      .arg(clear));
	});
	add(1500, [this, st] {
		engine->removeSlotStinger(3);
		const TransitionSlot &slot = engine->slot(3);
		check(QStringLiteral("stinger: remover tira o video e o botao volta ao Fade"),
		      slot.typeId == QLatin1String("Fade") && slot.stinger.path.isEmpty() && slot.stingerLengthMs < 0,
		      QStringLiteral("type %1, file '%2'").arg(slot.typeId, slot.stinger.path));
		st->frames.reset();
		QFile::remove(st->clear);
		// Back as it was: a plain button 4 and nothing of the test left on air.
		engine->cutDirect(st->red);
		engine->setSlotType(3, QStringLiteral("Swipe"));
		engine->removeInput(st->blue);
		engine->removeInput(st->red);
	});
}
