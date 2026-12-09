// --selftest: the main video formats (docs/41). OBSMIX_SELFTEST_FORMATS = a folder with one clip of each
// (scripts/make-format-samples.py, and real files such as a phone's): every one must give a picture that is not
// black and moves, and sound when it has any. OBSMIX_SELFTEST_FORMATS_OUT = a folder for what each one showed.

#include "SelfTest.hpp"

#include "Engine.hpp"

#include <QDir>
#include <QFileInfo>
#include <QImage>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace {

// Average brightness, 0-255.
double brightness(const QImage &image)
{
	double sum = 0.0;
	for (int y = 0; y < image.height(); y++)
		for (int x = 0; x < image.width(); x++)
			sum += qGray(image.pixel(x, y));
	return image.isNull() ? 0.0 : sum / (image.width() * image.height());
}

int different(const QImage &a, const QImage &b)
{
	int count = 0;
	for (int y = 0; a.size() == b.size() && y < a.height(); y++)
		for (int x = 0; x < a.width(); x++)
			count += std::abs(qGray(a.pixel(x, y)) - qGray(b.pixel(x, y))) > 12;
	return count;
}

// The whole screen, as it goes to the Output, made small.
QImage screen(Input *in)
{
	return in ? SelfTest::render(obs_scene_get_source(in->scene), 1920, 1080).scaled(480, 270, Qt::IgnoreAspectRatio, Qt::SmoothTransformation) : QImage();
}

} // namespace

void SelfTest::addFormatChecks()
{
	struct State {
		Input *in = nullptr;
		QImage first;
		std::atomic<float> peak{0.0f};
		uint32_t lag = 0;
	};
	const QDir folder(qEnvironmentVariable("OBSMIX_SELFTEST_FORMATS"));
	const QStringList names = qEnvironmentVariableIsSet("OBSMIX_SELFTEST_FORMATS") ? folder.entryList(QDir::Files, QDir::Name) : QStringList();
	if (names.isEmpty()) {
		add(0, [this] { report << QStringLiteral("SKIP  formatos de video  (no OBSMIX_SELFTEST_FORMATS folder)"); });
		return;
	}
	auto heard = [](void *param, obs_source_t *, const audio_data *audio, bool) {
		auto *s = static_cast<State *>(param);
		const float *p = reinterpret_cast<const float *>(audio->data[0]);
		float top = s->peak;
		for (uint32_t i = 0; p && i < audio->frames; i++)
			top = std::max(top, std::fabs(p[i]));
		s->peak = top;
	};
	for (const QString &name : names) {
		auto st = std::make_shared<State>();
		add(200, [this, st, folder, name, heard] {
			st->in = engine->addFileInput(folder.filePath(name));
			if (!st->in)
				return;
			obs_source_add_audio_capture_callback(st->in->source, heard, st.get());
			engine->cutDirect(st->in);
		});
		add(1500, [this, st] {
			st->lag = engine->frameStats().renderLagged;
			if (st->in && !engine->isPlaying(st->in))
				engine->togglePlay(st->in);
		});
		add(1200, [st] {
			st->first = screen(st->in);
		});
		add(800, [this, st, name, heard] {
			const QImage now = screen(st->in);
			const double light = brightness(now);
			const int moved = different(st->first, now);
			const uint32_t w = st->in ? obs_source_get_width(st->in->source) : 0, h = st->in ? obs_source_get_height(st->in->source) : 0;
			check(QStringLiteral("formato %1: imagem e som").arg(name), light > 15.0 && moved > 200 && st->peak > 0.003f,
			      QStringLiteral("%1x%2, brightness %3, %4 pixels moved, sound %5, at %6 ms, %7 frames lost")
				      .arg(w)
				      .arg(h)
				      .arg(light, 0, 'f', 1)
				      .arg(moved)
				      .arg(st->peak.load(), 0, 'f', 3)
				      .arg(time(st->in))
				      .arg(engine->frameStats().renderLagged - st->lag));
			const QString out = qEnvironmentVariable("OBSMIX_SELFTEST_FORMATS_OUT");
			if (!out.isEmpty())
				now.save(QDir(out).filePath(name + QStringLiteral(".png")));
			if (st->in) {
				obs_source_remove_audio_capture_callback(st->in->source, heard, st.get());
				engine->removeInput(st->in);
			}
		});
	}
}
