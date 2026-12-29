// --selftest: the Output input (docs/39): it shows the Program, as a layer too; on air (itself, or a layer of the
// input on air) it holds its last picture - no runaway picture - and no frame is lost; it comes back with the project.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "SrtLink.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace {

// The Program's colour: a mid tone (pure red would not show a picture washed out by sRGB read twice).
const QColor Tone(180, 90, 40);

bool redAt(const QImage &image, double x, double y)
{
	if (image.isNull())
		return false;
	const QRgb p = image.pixel(int(image.width() * x), int(image.height() * y));
	return std::abs(qRed(p) - Tone.red()) <= 6 && std::abs(qGreen(p) - Tone.green()) <= 6 && std::abs(qBlue(p) - Tone.blue()) <= 6;
}

QString pixelText(const QImage &image, double x, double y)
{
	if (image.isNull())
		return QStringLiteral("none");
	const QRgb p = image.pixel(int(image.width() * x), int(image.height() * y));
	return QStringLiteral("%1,%2,%3").arg(qRed(p)).arg(qGreen(p)).arg(qBlue(p));
}

} // namespace

void SelfTest::addOutputInputChecks()
{
	struct State {
		Input *red = nullptr, *output = nullptr, *layout = nullptr;
		uint32_t lag = 0;
		bool shows = false, layer = false;
		QString detail;
	};
	auto st = std::make_shared<State>();
	add(0, [this, st] {
		st->red = engine->addColourInput(Tone, QStringLiteral("output test red"));
		engine->cutDirect(st->red);
		st->output = engine->addOutputInput();
		st->layout = engine->addColourInput(Qt::blue, QStringLiteral("output test layout"));
		Placement quarter;
		quarter.zoom = 0.5;
		quarter.panX = -0.5;
		quarter.panY = 0.5;
		engine->setLayerInput(st->layout, 1, st->output);
		engine->setPlacement(st->layout, 1, quarter);
	});
	add(1000, [this, st] {
		const QImage own = st->output ? render(st->output->source, 1920, 1080) : QImage();
		const QImage layout = st->layout ? render(obs_scene_get_source(st->layout->scene), 1920, 1080) : QImage();
		st->shows = redAt(own, 0.5, 0.5);
		st->layer = redAt(layout, 0.25, 0.25) && !redAt(layout, 0.75, 0.75);
		check(QStringLiteral("Output input: mostra o Programa, tambem como layer"), st->shows && st->layer,
		      QStringLiteral("own %1, layer quarter %2, outside %3")
			      .arg(pixelText(own, 0.5, 0.5), pixelText(layout, 0.25, 0.25), pixelText(layout, 0.75, 0.75)));
		st->lag = engine->frameStats().renderLagged;
		engine->cutDirect(st->output); // on air: it would show itself
	});
	add(1500, [this, st] {
		const QImage own = st->output ? render(st->output->source, 1920, 1080) : QImage();
		st->detail = QStringLiteral("itself on air %1").arg(pixelText(own, 0.5, 0.5));
		st->shows = redAt(own, 0.5, 0.5);
		engine->cutDirect(st->red);
	});
	add(1000, [this, st] {
		engine->cutDirect(st->layout); // on air with itself in a layer
	});
	add(1500, [this, st] {
		const QImage layout = st->layout ? render(obs_scene_get_source(st->layout->scene), 1920, 1080) : QImage();
		const uint32_t lagged = engine->frameStats().renderLagged - st->lag;
		check(QStringLiteral("Output input: no ar segura a ultima imagem (sem disparar), sem perder quadros"),
		      st->shows && redAt(layout, 0.25, 0.25) && lagged == 0,
		      st->detail + QStringLiteral(", as a layer on air %1, lagged %2").arg(pixelText(layout, 0.25, 0.25)).arg(lagged));
		engine->cutDirect(st->red);
		Input *copy = st->output ? engine->inputFromJson(engine->inputJson(st->output), nullptr) : nullptr;
		check(QStringLiteral("Output input: volta com o projeto"), copy && copy->type == InputType::Output,
		      QStringLiteral("type %1").arg(copy ? int(copy->type) : -1));
		for (Input *in : {copy, st->layout, st->output, st->red})
			if (in)
				engine->removeInput(in);
	});
}

static bool colourIs(const QImage &image, const QColor &c)
{
	if (image.isNull())
		return false;
	const QRgb p = image.pixel(image.width() / 2, image.height() / 2);
	return std::abs(qRed(p) - c.red()) < 25 && std::abs(qGreen(p) - c.green()) < 25 && std::abs(qBlue(p) - c.blue()) < 25;
}

// Recording one of the 4 outputs: Output 4 shows an input while another one is on air. The file must hold that
// input, also after the output is set to show another input halfway, and the next recording is the Program's again.
void SelfTest::addRecordOutputChecks()
{
	struct State {
		RecordingSettings record;
		NetOutputSettings net;
		Input *air = nullptr, *client = nullptr, *second = nullptr, *played = nullptr, *playedProgram = nullptr;
		QString file, programFile;
		bool started = false, stayed = false, stopped = false;
		uint32_t lag = 0;
	};
	auto st = std::make_shared<State>();
	auto show = [this, st](Input *in) {
		NetOutputSettings n = engine->netOutputSettings();
		n.outputs[3].source = OutputSettings::Source::Input;
		for (size_t i = 0; i < engine->inputs().size(); i++)
			if (engine->inputs()[i].get() == in)
				n.outputs[3].inputNumber = int(i) + 1;
		engine->setNetOutputSettings(n);
	};
	add(0, [this, st, show] {
		st->record = engine->recordingSettings();
		st->net = engine->netOutputSettings();
		st->air = engine->addColourInput(Qt::blue, QStringLiteral("record test on air"));
		st->client = engine->addColourInput(Tone, QStringLiteral("record test client"));
		st->second = engine->addColourInput(Qt::green, QStringLiteral("record test second"));
		engine->cutDirect(st->air);
		show(st->client);
		RecordingSettings r = st->record;
		r.folder = QDir::temp().filePath(QStringLiteral("obsmix-selftest-record"));
		r.format = QStringLiteral("mkv");
		r.output = 4;
		engine->setRecordingSettings(r);
		st->lag = engine->frameStats().renderLagged;
		QString error;
		st->started = engine->startRecording(&error);
		st->file = engine->recordingPath();
	});
	add(4000, [this, st, show] {
		show(st->second); // another input in the same output: the recording goes on
		st->stayed = engine->recording();
	});
	add(3000, [this, st] {
		st->stayed = st->stayed && engine->recording();
		engine->stopRecording();
	});
	add(2500, [this, st] {
		st->stopped = !engine->recording();
		RecordingSettings r = engine->recordingSettings();
		r.output = 1;
		engine->setRecordingSettings(r);
		QString error;
		engine->startRecording(&error);
		st->programFile = engine->recordingPath();
	});
	add(3000, [this] { engine->stopRecording(); });
	add(2500, [this, st] {
		st->played = engine->addFileInput(st->file);
		st->playedProgram = engine->addFileInput(st->programFile);
		for (Input *in : {st->played, st->playedProgram})
			if (in && !engine->isPlaying(in))
				engine->togglePlay(in);
	});
	auto first = std::make_shared<QImage>();
	auto program = std::make_shared<QImage>();
	add(1500, [this, st, first, program] {
		*first = st->played ? render(st->played->source, 1920, 1080) : QImage();
		*program = st->playedProgram ? render(st->playedProgram->source, 1920, 1080) : QImage();
	});
	add(4000, [this, st, first, program] {
		const QImage later = st->played ? render(st->played->source, 1920, 1080) : QImage();
		const uint32_t lagged = engine->frameStats().renderLagged - st->lag;
		check(QStringLiteral("gravacao: Output 4 (um input fora do ar), troca de input no meio, depois o Programa"),
		      st->started && st->stayed && st->stopped && colourIs(*first, Tone) && colourIs(later, Qt::green) && colourIs(*program, Qt::blue),
		      QStringLiteral("started %1, went on %2, stopped %3; file: %4 then %5; Program file: %6; lagged %7; %8")
			      .arg(st->started)
			      .arg(st->stayed)
			      .arg(st->stopped)
			      .arg(pixelText(*first, 0.5, 0.5), pixelText(later, 0.5, 0.5), pixelText(*program, 0.5, 0.5))
			      .arg(lagged)
			      .arg(QFileInfo(st->file).fileName()));
		for (Input *in : {st->playedProgram, st->played, st->second, st->client, st->air})
			if (in)
				engine->removeInput(in);
		engine->setRecordingSettings(st->record);
		engine->setNetOutputSettings(st->net);
	});
	add(1500, [st] {
		QFile::remove(st->file);
		QFile::remove(st->programFile);
		QDir::temp().rmdir(QStringLiteral("obsmix-selftest-record"));
	});
}

// A clip (plugins, docs/47): recorded at 1280x720 while the main recording goes on, both files whole.
void SelfTest::addClipChecks()
{
	struct State {
		RecordingSettings record;
		Input *air = nullptr, *played = nullptr;
		QString clip, main, closed, error;
		bool started = false, mainOn = false, stopped = false;
	};
	auto st = std::make_shared<State>();
	add(0, [this, st] {
		st->record = engine->recordingSettings();
		st->air = engine->addColourInput(Qt::blue, QStringLiteral("clip test on air"));
		engine->cutDirect(st->air);
		RecordingSettings r = st->record;
		r.folder = QDir::temp().filePath(QStringLiteral("obsmix-selftest-clip"));
		r.format = QStringLiteral("mkv");
		r.output = 1;
		engine->setRecordingSettings(r);
		QString error;
		engine->startRecording(&error);
		st->main = engine->recordingPath();
		st->clip = QDir::temp().filePath(QStringLiteral("obsmix-selftest-clip/.recording/clip.mp4"));
		st->started = engine->startClip(st->clip, {1, 1280, 720, 4000, 128}, &st->error);
	});
	add(3000, [this, st] { engine->stopClip([st](const QString &path) { st->closed = path; }); });
	add(1500, [this, st] {
		st->stopped = !engine->clipRecording();
		st->mainOn = engine->recording();
		engine->stopRecording();
		st->played = engine->addFileInput(st->clip);
		if (st->played && !engine->isPlaying(st->played))
			engine->togglePlay(st->played);
	});
	add(2000, [this, st] {
		const QImage frame = st->played ? render(st->played->source, 1280, 720) : QImage();
		const uint32_t w = st->played ? obs_source_get_width(st->played->source) : 0;
		const uint32_t h = st->played ? obs_source_get_height(st->played->source) : 0;
		check(QStringLiteral("clipe: grava ao lado da gravacao, em 1280x720, e avisa quando o arquivo fecha"),
		      st->started && st->stopped && st->mainOn && st->closed == st->clip && w == 1280 && h == 720 && colourIs(frame, Qt::blue),
		      QStringLiteral("started %1 %2, closed %3, main recording on %4, file %5x%6 %7")
			      .arg(st->started)
			      .arg(st->error)
			      .arg(st->closed == st->clip)
			      .arg(st->mainOn)
			      .arg(w)
			      .arg(h)
			      .arg(pixelText(frame, 0.5, 0.5)));
		for (Input *in : {st->played, st->air})
			if (in)
				engine->removeInput(in);
		engine->setRecordingSettings(st->record);
	});
	add(1500, [st] {
		QFile::remove(st->clip);
		QFile::remove(st->main);
		QDir(QDir::temp().filePath(QStringLiteral("obsmix-selftest-clip"))).removeRecursively();
	});

	// The clean PGM recording (plugins): the Output without its overlays, at the same time as a clip.
	struct Clean {
		Input *air = nullptr, *over = nullptr, *played = nullptr;
		QString file, clip, closed, error;
		bool started = false, clipStarted = false, stopped = false;
	};
	auto clean = std::make_shared<Clean>();
	add(0, [this, clean] {
		clean->air = engine->addColourInput(Qt::blue, QStringLiteral("clean test on air"));
		clean->over = engine->addColourInput(Qt::red, QStringLiteral("clean test overlay"));
		engine->cutDirect(clean->air);
		engine->toggleOverlay(0, clean->over);
	});
	add(1200, [this, clean] {
		const QString folder = QDir::temp().filePath(QStringLiteral("obsmix-selftest-clean"));
		clean->file = folder + QStringLiteral("/clean.mp4");
		clean->clip = folder + QStringLiteral("/clip.mp4");
		clean->started = engine->startCleanClip(clean->file, {1, 1280, 720, 4000, 128}, &clean->error);
		clean->clipStarted = engine->startClip(clean->clip, {1, 1280, 720, 4000, 128}, &clean->error);
	});
	add(3000, [this, clean] {
		engine->stopCleanClip([clean](const QString &path) { clean->closed = path; });
		engine->stopClip(nullptr);
	});
	add(1500, [this, clean] {
		clean->stopped = !engine->cleanClipRecording() && !engine->clipRecording();
		engine->overlayOut(0, true);
		clean->played = engine->addFileInput(clean->file);
		if (clean->played && !engine->isPlaying(clean->played))
			engine->togglePlay(clean->played);
	});
	add(2000, [this, clean] {
		const QImage frame = clean->played ? render(clean->played->source, 1280, 720) : QImage();
		check(QStringLiteral("gravacao do PGM limpo: sem os overlays, ao mesmo tempo que um clipe, e avisa quando fecha"),
		      clean->started && clean->clipStarted && clean->stopped && clean->closed == clean->file &&
			      colourIs(frame, Qt::blue),
		      QStringLiteral("started %1 (clip %2) %3, stopped %4, closed %5, picture %6")
			      .arg(clean->started)
			      .arg(clean->clipStarted)
			      .arg(clean->error)
			      .arg(clean->stopped)
			      .arg(clean->closed == clean->file)
			      .arg(pixelText(frame, 0.5, 0.5)));
		for (Input *in : {clean->played, clean->over, clean->air})
			if (in)
				engine->removeInput(in);
	});
	add(1500, [] { QDir(QDir::temp().filePath(QStringLiteral("obsmix-selftest-clean"))).removeRecursively(); });
}

// The Program without overlays (CleanFeed): Output 3 is recorded while overlay 1 covers the whole picture on
// air. The file holds the picture under it, follows a fade, and shows the overlay once it is ticked.
void SelfTest::addCleanFeedChecks()
{
	struct State {
		RecordingSettings record;
		NetOutputSettings net;
		Input *first = nullptr, *second = nullptr, *over = nullptr, *program = nullptr, *played = nullptr;
		QString file;
		QImage onAir, clean, faded, withOverlay;
		uint32_t lag = 0, lagged = 0;
		bool went = false;
	};
	auto st = std::make_shared<State>();
	auto overlays = [this](uint8_t mask) {
		NetOutputSettings n = engine->netOutputSettings();
		n.outputs[2].source = OutputSettings::Source::Program;
		n.outputs[2].overlays = mask;
		engine->setNetOutputSettings(n);
	};
	add(0, [this, st, overlays] {
		st->record = engine->recordingSettings();
		st->net = engine->netOutputSettings();
		st->first = engine->addColourInput(Qt::blue, QStringLiteral("clean test first"));
		st->second = engine->addColourInput(Qt::green, QStringLiteral("clean test second"));
		st->over = engine->addColourInput(Tone, QStringLiteral("clean test overlay"));
		st->program = engine->addOutputInput();
		engine->cutDirect(st->first);
		engine->toggleOverlay(0, st->over);
		overlays(0);
	});
	add(1000, [this, st] {
		RecordingSettings r = st->record;
		r.folder = QDir::temp().filePath(QStringLiteral("obsmix-selftest-record"));
		r.format = QStringLiteral("mkv");
		r.output = 3;
		engine->setRecordingSettings(r);
		st->lag = engine->frameStats().renderLagged;
		QString error;
		engine->startRecording(&error);
		st->file = engine->recordingPath();
	});
	add(3000, [this, st] {
		st->onAir = st->program ? render(st->program->source, 1920, 1080) : QImage();
		engine->setPreview(st->second);
		engine->transitionEffect(QStringLiteral("Fade"), 500);
	});
	add(3500, [this, st, overlays] { overlays(1); });
	add(3500, [this, st] {
		st->went = engine->recording();
		st->lagged = engine->frameStats().renderLagged - st->lag;
		engine->stopRecording();
	});
	add(2500, [this, st] {
		st->played = engine->addFileInput(st->file);
		if (st->played && !engine->isPlaying(st->played))
			engine->togglePlay(st->played);
	});
	add(1500, [this, st] { st->clean = st->played ? render(st->played->source, 1920, 1080) : QImage(); });
	add(3500, [this, st] { st->faded = st->played ? render(st->played->source, 1920, 1080) : QImage(); });
	add(3500, [this, st] {
		st->withOverlay = st->played ? render(st->played->source, 1920, 1080) : QImage();
		check(QStringLiteral("saida limpa: Output 3 sem overlays, segue a transicao, overlay marcado aparece"),
		      st->went && colourIs(st->onAir, Tone) && colourIs(st->clean, Qt::blue) && colourIs(st->faded, Qt::green) &&
			      colourIs(st->withOverlay, Tone),
		      QStringLiteral("on air %1; recorded %2, after the fade %3, overlay 1 ticked %4; lagged %5")
			      .arg(pixelText(st->onAir, 0.5, 0.5), pixelText(st->clean, 0.5, 0.5), pixelText(st->faded, 0.5, 0.5),
				   pixelText(st->withOverlay, 0.5, 0.5))
			      .arg(st->lagged));
		engine->toggleOverlay(0, st->over);
	});
	add(1000, [this, st] {
		for (Input *in : {st->played, st->program, st->over, st->second, st->first})
			if (in)
				engine->removeInput(in);
		engine->setRecordingSettings(st->record);
		engine->setNetOutputSettings(st->net);
	});
	add(1500, [st] {
		QFile::remove(st->file);
		QDir::temp().rmdir(QStringLiteral("obsmix-selftest-record"));
	});
}

// The sound of the SRT output (docs/20): a video only on Bus G is heard by the receiver when the
// output carries Bus G, and not when it carries the Master; the choice comes back with the settings.
void SelfTest::addSrtAudioChecks()
{
	struct State {
		Input *music = nullptr, *received = nullptr;
		NetOutputSettings net;
		bool busWas = false, saved = false;
		float bus = 0.0f, master = 0.0f;
		size_t busSamples = 0, masterSamples = 0;
		std::atomic<float> peak{0.0f};
		std::atomic<size_t> samples{0};
	};
	constexpr int BusG = AudioEngine::BusCount - 1;
	auto st = std::make_shared<State>();
	auto heard = [](void *param, obs_source_t *, const audio_data *audio, bool) {
		auto *s = static_cast<State *>(param);
		const float *p = reinterpret_cast<const float *>(audio->data[0]);
		float top = s->peak;
		for (uint32_t i = 0; p && i < audio->frames; i++)
			top = std::max(top, std::fabs(p[i]));
		s->peak = top;
		s->samples += audio->frames;
	};
	auto send = [this](int mix) {
		NetOutputSettings test;
		OutputSettings &out = test.outputs[0];
		out.srt = true;
		out.srtSettings.mode = SrtSettings::Mode::Listener;
		out.srtSettings.port = 9921;
		out.srtSettings.latencyMs = 120;
		out.srtSettings.videoKbps = 2500;
		out.srtSettings.audioMix = mix;
		engine->setNetOutputSettings(test);
	};
	add(0, [this, st, send, BusG] {
		if (files.isEmpty())
			return;
		AudioEngine *mixer = engine->audio();
		st->net = engine->netOutputSettings();
		st->busWas = mixer->bus(BusG).enabled;
		mixer->setBusEnabled(BusG, true);
		st->music = engine->addFileInput(files[0]);
		if (st->music) {
			mixer->setFollow(st->music->source, false);
			mixer->setRouting(st->music->source, 1u << (BusG + 1));
			mixer->setOn(st->music->source, true);
			engine->setLooping(st->music, true);
			if (!engine->isPlaying(st->music))
				engine->togglePlay(st->music);
		}
		send(BusG + 1);
		st->saved = SrtSettings::fromJson(engine->netOutputSettings().outputs[0].srtSettings.toJson()).audioMix == BusG + 1;
	});
	add(1500, [this, st, heard] {
		SrtSettings caller;
		caller.host = QStringLiteral("127.0.0.1");
		caller.port = 9921;
		caller.latencyMs = 120;
		st->received = engine->addSrtInput(caller, QStringLiteral("selftest SRT sound"));
		if (st->received) {
			// Only listened to here: in the mix it would go round.
			engine->audio()->setFollow(st->received->source, false);
			engine->audio()->setOn(st->received->source, false);
			obs_source_add_audio_capture_callback(st->received->source, heard, st.get());
		}
	});
	auto reset = [st] {
		st->peak = 0.0f;
		st->samples = 0;
	};
	add(4000, reset);
	add(2500, [this, st, send] {
		// The network report (Performance > SRT network): both ends, what went, the round trip, the pace.
		const SrtLink::Report *out = nullptr, *in = nullptr;
		const std::vector<SrtLink::Report> links = SrtLink::reports();
		for (const SrtLink::Report &l : links)
			(l.sending ? out : in) = &l;
		check(QStringLiteral("SRT: relatorio da rede (enviados, recebidos, ping)"),
		      out && in && out->packets > 500 && in->packets > 500 && in->latencyMs == 120 && out->rttMs >= 0 &&
			      out->rttMs < 50 && out->tooLate == 0 && in->tooLate == 0,
		      out && in ? QStringLiteral("%1: %2 sent, %3 Mbps; %4: %5 received, lost %6, too late %7, latency %8, rtt %9 ms")
					  .arg(QString::fromStdString(out->label)).arg(out->packets).arg(out->mbps, 0, 'f', 1)
					  .arg(QString::fromStdString(in->label)).arg(in->packets).arg(in->lost).arg(in->tooLate).arg(in->latencyMs)
					  .arg(out->rttMs, 0, 'f', 1)
				: QStringLiteral("%1 connections listed").arg(links.size()));
		st->bus = st->peak;
		st->busSamples = st->samples;
		send(0);
	});
	add(8000, reset); // the output starts again and the input calls again
	add(2500, [this, st, heard, BusG] {
		st->master = st->peak;
		st->masterSamples = st->samples;
		auto db = [](float v) { return v > 0.0f ? 20.0 * std::log10(double(v)) : -100.0; };
		check(QStringLiteral("SRT: leva o som do bus escolhido, nao so o Master"),
		      st->saved && st->busSamples > 48000 && db(st->bus) > -50.0 && st->masterSamples > 48000 && db(st->master) < -70.0,
		      QStringLiteral("video only on Bus G: received %1 dB with Bus G (%2 samples), %3 dB with Master (%4 samples); saved %5")
			      .arg(db(st->bus), 0, 'f', 1)
			      .arg(st->busSamples)
			      .arg(db(st->master), 0, 'f', 1)
			      .arg(st->masterSamples)
			      .arg(st->saved));
		if (st->received) {
			obs_source_remove_audio_capture_callback(st->received->source, heard, st.get());
			engine->removeInput(st->received);
		}
		if (st->music)
			engine->removeInput(st->music);
		engine->audio()->setBusEnabled(BusG, st->busWas);
		engine->setNetOutputSettings(st->net);
	});
}
