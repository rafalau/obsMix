#include "SelfTest.hpp"
#include "RtspSource.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "DataSource.hpp"
#include "Ndi.hpp"
#include "Omt.hpp"
#include "Title.hpp"
#include "TitleSource.hpp"

#include <QColor>
#include <QDate>
#include <QLocale>
#include <QImage>
#include <QPointF>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTimer>

#include <util/platform.h>

#include <cmath>
#include <cstdio>

namespace {

// Clicks: a sample-to-sample jump much larger than the signal's local slope (same rule that found
// the transport clicks by hand: jump > 0.08 and > 12x the mean slope over 10 ms).
int countClicks(const std::vector<float> &x, QString *where)
{
	if (x.size() < 1000)
		return 0;
	const size_t win = 480;
	std::vector<double> d(x.size() - 1);
	for (size_t i = 1; i < x.size(); i++)
		d[i - 1] = std::fabs(double(x[i]) - double(x[i - 1]));
	double sum = 0.0;
	for (size_t i = 0; i < win && i < d.size(); i++)
		sum += d[i];
	int clicks = 0;
	size_t last = 0;
	for (size_t i = 0; i < d.size(); i++) {
		const size_t lo = i >= win / 2 ? i - win / 2 : 0;
		const size_t hi = std::min(d.size(), lo + win);
		if (i == 0 || lo > 0) { // sliding window (approximate at the edges)
			if (lo > 0) {
				sum -= d[lo - 1];
				if (hi - 1 < d.size())
					sum += d[hi - 1];
			}
		}
		const double mean = sum / double(win);
		if (d[i] > 0.08 && d[i] > 12.0 * (mean + 1e-4) && (clicks == 0 || i - last > 2400)) {
			clicks++;
			last = i;
			if (where)
				*where += QStringLiteral(" %1s").arg(double(i) / 48000.0, 0, 'f', 2);
		}
	}
	return clicks;
}

// A small GT title (a bar, a text field and a QR code), written for the title check.
// A small obsMix title (a bar, a text field and a QR code), written as JSON then saved again with
// Title::save (zip) so the check covers both forms of the format.
QString writeTestTitle()
{
	const QDir temp(QStandardPaths::writableLocation(QStandardPaths::TempLocation));
	const QString plain = temp.filePath(QStringLiteral("obsmix-selftest-plain.obstitle"));
	const QString zipped = temp.filePath(QStringLiteral("obsmix-selftest.obstitle"));
	QFile file(plain);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		file.write(R"({"format":"obsmix-title","version":1,"width":1920,"height":1080,"elements":[
  {"type":"rectangle","name":"Bar","x":160,"y":880,"w":1600,"h":120,"radius":10,
   "fill":{"linear":[[0,"#ff690308"],[1,"#ff121d40"]],"from":[0,0.5],"to":[1,0.5]}},
  {"type":"text","name":"Headline","x":200,"y":890,"w":1300,"h":100,"text":"HEADLINE","font":"Arial","size":70,
   "weight":700,"valign":"center","shrink":true,"fill":{"color":"#ffffffff"},"shadow":{"blur":5,"offset":[2,2]}},
  {"type":"qrcode","name":"Code","x":1630,"y":885,"w":110,"h":110}]})");
	file.close();
	Title::Document doc;
	QString error;
	if (Title::load(plain, &doc, &error))
		Title::save(doc, zipped, &error);
	return zipped;
}

// Renders a source (as it shows on Output) into an image, to check what is really drawn.
QImage renderSource(obs_source_t *source, uint32_t w, uint32_t h)
{
	QImage image;
	obs_enter_graphics();
	gs_texrender_t *texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(w, h, GS_RGBA);
	if (gs_texrender_begin(texrender, w, h)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		obs_source_video_render(source);
		gs_blend_state_pop();
		gs_texrender_end(texrender);
		gs_stage_texture(stage, gs_texrender_get_texture(texrender));
		uint8_t *data = nullptr;
		uint32_t linesize = 0;
		if (gs_stagesurface_map(stage, &data, &linesize)) {
			image = QImage(data, int(w), int(h), int(linesize), QImage::Format_RGBA8888).copy();
			gs_stagesurface_unmap(stage);
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(texrender);
	obs_leave_graphics();
	return image;
}

// Which of red / blue / green / black a pixel is (the colours the layers check draws).
char colourAt(const QImage &image, int x, int y)
{
	if (image.isNull() || !image.rect().contains(x, y))
		return '?';
	const QColor c = image.pixelColor(x, y);
	if (c.red() > 150 && c.green() < 90 && c.blue() < 90)
		return 'R';
	if (c.blue() > 150 && c.red() < 90 && c.green() < 90)
		return 'B';
	if (c.green() > 150 && c.red() < 90 && c.blue() < 90)
		return 'G';
	if (c.red() < 40 && c.green() < 40 && c.blue() < 40)
		return 'K';
	return '?';
}

} // namespace

int SelfTest::clickCount(const std::vector<float> &audio, QString *where)
{
	return countClicks(audio, where);
}

QImage SelfTest::render(obs_source_t *source, uint32_t w, uint32_t h)
{
	return renderSource(source, w, h);
}

SelfTest::SelfTest(Engine *engine_, const QStringList &files_, QObject *parent)
	: QObject(parent), engine(engine_), files(files_)
{
}

qint64 SelfTest::time(Input *in) const
{
	return in ? obs_source_media_get_time(in->source) : -1;
}

int SelfTest::state(Input *in) const
{
	return in ? int(obs_source_media_get_state(in->source)) : -1;
}

void SelfTest::check(const QString &name, bool ok, const QString &detail)
{
	const QString line = QStringLiteral("%1  %2  (%3)").arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"), name, detail);
	report << line;
	if (!ok)
		failures++;
	blog(LOG_INFO, "[selftest] %s", line.toUtf8().constData());
}

void SelfTest::start()
{
	if (files.size() < 2) {
		check(QStringLiteral("arguments"), false, QStringLiteral("usage: obsmix --selftest <video1> <video2> [photo]"));
		finish();
		return;
	}
	const QString video1 = files[0], video2 = files[1];
	// The tests listen to what they add: their new inputs are heard at once on Master (not saved).
	engine->audio()->setTestNewInputs(true, AudioEngine::MasterBit);
	// No photo given: a large wallpaper that comes with the system (Windows, or GNOME on Linux).
	QString photo = files.size() > 2 ? files[2] : QString();
	for (const QString &file : {QStringLiteral("C:/Windows/Web/Wallpaper/Windows/img0.jpg"),
				    QStringLiteral("/usr/share/backgrounds/gnome/adwaita-l.jpg"),
				    QStringLiteral("/usr/share/backgrounds/gnome/adwaita-d.jpg")})
		if (photo.isEmpty() && QFileInfo::exists(file))
			photo = file;
	if (photo.isEmpty()) {
		check(QStringLiteral("arguments"), false, QStringLiteral("no photo: pass one as the third argument"));
		finish();
		return;
	}
	for (const QString &f : {video1, video2, photo})
		if (!QFileInfo::exists(f)) {
			check(QStringLiteral("arguments"), false, QStringLiteral("file not found: %1").arg(f));
			finish();
			return;
		}

	// The checks are written for 1080p29.97 (the NDI sender sends 30 fps, frame timings...): run in
	// that format whatever the operator chose. Not remembered, so the operator's setting stays.
	add(0, [this] {
		QString error;
		if (engine->baseWidth() != 1920 || engine->baseHeight() != 1080 || engine->frameRateNum() != 30000 ||
		    engine->frameRateDen() != 1001)
			engine->setVideoFormat(1920, 1080, 30000, 1001, &error, false);
	});
	// OBSMIX_SELFTEST_ONLY=raffle / caption / call: only that group (a quick check of one feature while working on it).
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("title")) {
		addTitleAnimationChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("listmotion")) {
		addListMotionChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("listtransition")) {
		addListTransitionChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("audiobuffer")) {
		addAudioBufferChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("listfreeze")) {
		addListFreezeChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("call")) {
		addCallChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("formats")) {
		addFormatChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("windows")) {
		addWindowChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("shortcuts")) {
		addShortcutChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("triggers")) {
		addTriggerChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("assets")) {
		addAssetReloadChecks();
		addListEmptyChecks();
		addVideoEndRestartChecks();
		addDropsAfterFormatChecks();
		addChromaControlChecks();
		addOutputDeviceChangeChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("transitions")) {
		addTransitionChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("scripts")) {
		addScriptChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("output")) {
		addOutputInputChecks();
		addRecordOutputChecks();
		addClipChecks();
		addCleanFeedChecks();
		addSrtAudioChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("link")) {
		addLinkChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("listsync")) {
		addListSyncChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("decodesize")) {
		addDecodeSizeChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("netclock")) {
		addNetClockChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("ptzbridge")) {
		addPtzBridgeChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("ndi")) {
		addNdiLongChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("wipe")) {
		addWipeChecks();
		addLayoutChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("caption")) {
		addCaptionChecks();
		addLayoutChecks();
		addBackgroundChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("slides")) {
		addSlidesChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("rtsp")) {
		addRtspChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}
	if (qEnvironmentVariable("OBSMIX_SELFTEST_ONLY") == QLatin1String("raffle")) {
		addRaffleChecks();
		addRaffleWheelChecks();
		add(0, [this] { finish(); });
		next();
		return;
	}

	// 1. A video opens paused on its first frame, without playing (no "micro play").
	add(0, [this, video1] {
		OBSDataAutoRelease st = obs_data_create();
		obs_data_set_string(st, "local_file", video1.toUtf8().constData());
		obs_data_set_bool(st, "restart_on_activate", false);
		obs_data_set_bool(st, "close_when_inactive", false);
		obs_data_set_bool(st, "hw_decode", true);
		video = engine->addInput(InputType::Video, QStringLiteral("selftest video"), st);
	});
	add(2000, [this] {
		check(QStringLiteral("abre pausado"), state(video) == OBS_MEDIA_STATE_PAUSED && time(video) < 200,
		      QStringLiteral("state %1, time %2 ms").arg(state(video)).arg(time(video)));
		obs_source_media_set_time(video->source, 20000);
	});
	// 2. Seek lands on the frame asked for, not on the keyframe before it.
	add(1000, [this] {
		const qint64 t = time(video);
		check(QStringLiteral("seek exato"), std::llabs(t - 20000) < 100, QStringLiteral("asked 20000 ms, got %1").arg(t));
		engine->cutDirect(video);
	});
	// 3. On air it plays; the transport (click on the bar, pause, play, drag, restart) is captured.
	add(1500, [this] {
		check(QStringLiteral("toca no ar"), state(video) == OBS_MEDIA_STATE_PLAYING && time(video) > 20200,
		      QStringLiteral("state %1, time %2 ms").arg(state(video)).arg(time(video)));
		engine->audio()->startCapture(30);
	});
	add(1500, [this] {
		const bool resume = engine->beginScrub(video);
		engine->scrubSeek(video, 5000);
		QTimer::singleShot(100, this, [this, resume] { engine->endScrub(video, resume); });
	});
	add(2500, [this] { engine->togglePlay(video); });
	add(1000, [this] { engine->togglePlay(video); });
	add(2500, [this] {
		const bool resume = engine->beginScrub(video);
		engine->scrubSeek(video, 12000);
		QTimer::singleShot(150, this, [this] {
			engine->scrubDragging(video);
			engine->scrubSeek(video, 13000);
		});
		QTimer::singleShot(450, this, [this, resume] {
			engine->scrubSeek(video, 14000);
			engine->endScrub(video, resume);
		});
	});
	add(3000, [this] { engine->restart(video); });
	add(2500, [this] {
		const std::vector<float> audio = engine->audio()->stopCapture();
		double peak = 0.0;
		for (float v : audio)
			peak = std::max(peak, double(std::fabs(v)));
		QString where;
		const int clicks = countClicks(audio, &where);
		check(QStringLiteral("audio sem estalos"), clicks == 0 && peak > 0.01,
		      QStringLiteral("%1 s analysed, peak %2, clicks %3%4")
			      .arg(double(audio.size()) / 48000.0, 0, 'f', 1)
			      .arg(peak, 0, 'f', 2)
			      .arg(clicks)
			      .arg(where));
		// 4. Mark In / Out: starts at In, stops at Out.
		engine->setMarkIn(video, 5000);
		engine->setMarkOut(video, 7000);
		engine->restart(video);
	});
	add(700, [this] {
		const qint64 t = time(video);
		check(QStringLiteral("Mark In"), t >= 4900 && t < 6000, QStringLiteral("restart went to %1 ms (In 5000)").arg(t));
	});
	add(2500, [this] {
		const qint64 t = time(video);
		check(QStringLiteral("Mark Out"), state(video) == OBS_MEDIA_STATE_PAUSED && t >= 6900 && t < 7300,
		      QStringLiteral("state %1, stopped at %2 ms (Out 7000)").arg(state(video)).arg(t));
	});
	// 5. A List switching between videos and a photo on air loses no frames.
	add(0, [this, video1, video2, photo] {
		list = engine->addListInput(QStringLiteral("selftest list"), {video1, photo, video2, photo});
		engine->cutDirect(list);
	});
	add(2000, [this] { lagBefore = engine->frameStats().renderLagged; });
	for (int i = 1; i <= 8; i++)
		add(1200, [this, i] { engine->listGoTo(list, i % 4, true); });
	add(1500, [this] {
		const uint32_t lagged = engine->frameStats().renderLagged - lagBefore;
		check(QStringLiteral("List sem perder quadros"), lagged == 0,
		      QStringLiteral("8 switches video/photo on air, %1 frames lost").arg(lagged));
		// 6. Mark Out on a List item ends the item (Auto Next -> next item).
		engine->listGoTo(list, 0, true);
	});
	add(800, [this] {
		engine->setMarkIn(list, 2000);
		engine->setMarkOut(list, 3500);
		engine->restart(list);
	});
	add(2500, [this] {
		check(QStringLiteral("List: Out passa ao próximo"), list->listIndex == 1,
		      QStringLiteral("item %1 after the Out of item 0").arg(list->listIndex));
	});
	// 7. Output Size / Master Frame Rate change live: the new format is in effect and the input on
	// air still fills the output from its centre (libobs keeps positions relative to the aspect,
	// so a 16:9 -> vertical change used to push the picture off screen).
	add(0, [this] {
		formatBefore = {engine->baseWidth(), engine->baseHeight(), engine->frameRateNum(), engine->frameRateDen()};
		colour = engine->addColourInput(QColor(200, 30, 30));
		engine->cutDirect(colour);
		QString error;
		if (!engine->setVideoFormat(1080, 1920, 60000, 1001, &error, false))
			check(QStringLiteral("formato de saída"), false, error);
	});
	add(600, [this] {
		obs_video_info ovi = {};
		obs_get_video_info(&ovi);
		vec2 both[2] = {}; // the input's position and bounds in the new canvas
		if (colour && colour->scene)
			obs_scene_enum_items(
				colour->scene,
				[](obs_scene_t *, obs_sceneitem_t *item, void *param) {
					auto *out = static_cast<vec2 *>(param);
					obs_sceneitem_get_pos(item, &out[0]);
					obs_sceneitem_get_bounds(item, &out[1]);
					return false;
				},
				both);
		const vec2 pos = both[0], bounds = both[1];
		const bool ok = ovi.base_width == 1080 && ovi.base_height == 1920 && ovi.fps_num == 60000 &&
				std::fabs(pos.x - 540.0f) < 1.0f && std::fabs(pos.y - 960.0f) < 1.0f && std::fabs(bounds.x - 1080.0f) < 1.0f &&
				std::fabs(bounds.y - 1920.0f) < 1.0f && obs_source_get_width(colour->source) == 1080;
		check(QStringLiteral("formato de saída"), ok,
		      QStringLiteral("%1x%2 @ %3/%4, input at %5,%6 size %7x%8")
			      .arg(ovi.base_width).arg(ovi.base_height).arg(ovi.fps_num).arg(ovi.fps_den)
			      .arg(pos.x).arg(pos.y).arg(bounds.x).arg(bounds.y));
		QString error;
		engine->setVideoFormat(formatBefore[0], formatBefore[1], formatBefore[2], formatBefore[3], &error, false);
	});
	// 8. Title (GT .gtzip) on Overlay 1: it loads, lists its fields, and typing into it (30 changes,
	// like the Title Editor with Live on or a data source) loses no frames on air.
	add(800, [this] {
		titleFile = writeTestTitle();
		title = engine->addTitleInput(titleFile);
		if (title)
			engine->toggleOverlay(0, title);
	});
	add(1500, [this] {
		const QVector<Title::Field> fields = title ? TitleSource::fields(title->source) : QVector<Title::Field>{};
		QStringList names;
		for (const Title::Field &f : fields)
			names << f.name;
		const bool ok = title && obs_source_get_width(title->source) == 1920 &&
				names.contains(QStringLiteral("Headline.Text")) && names.contains(QStringLiteral("Code.Text"));
		check(QStringLiteral("título: abre o .obstitle"), ok,
		      QStringLiteral("%1x%2, fields: %3")
			      .arg(title ? obs_source_get_width(title->source) : 0)
			      .arg(title ? obs_source_get_height(title->source) : 0)
			      .arg(names.join(QStringLiteral(", "))));
		lagBefore = engine->frameStats().renderLagged;
	});
	for (int i = 1; i <= 30; i++)
		add(100, [this, i] {
			engine->setTitleValues(title, {{QStringLiteral("Headline.Text"), QStringLiteral("LOTE %1 - NOME DO ANIMAL").arg(i)},
						       {QStringLiteral("Code.Text"), QStringLiteral("https://example.com/%1").arg(i)}});
		});
	add(1000, [this] {
		const uint32_t lagged = engine->frameStats().renderLagged - lagBefore;
		check(QStringLiteral("título: texto ao vivo sem perder quadros"), title && lagged == 0,
		      QStringLiteral("30 changes on Overlay 1, %1 frames lost").arg(lagged));
		if (title)
			engine->toggleOverlay(0, title);
	});
	// 9. Data sources: a JSON file (columns in the file's order) and a CSV with ";" feed the title;
	// Next moves both bound fields to the second row.
	add(0, [this] {
		const QDir temp(QStandardPaths::writableLocation(QStandardPaths::TempLocation));
		const QString jsonFile = temp.filePath(QStringLiteral("obsmix-selftest.json"));
		const QString csvFile = temp.filePath(QStringLiteral("obsmix-selftest.csv"));
		QFile json(jsonFile), csv(csvFile);
		if (json.open(QIODevice::WriteOnly | QIODevice::Truncate))
			json.write(R"([{"LOTE":"01","Headline":"NETUNO DA LAGOA"},{"LOTE":"02","Headline":"ESTRELA DO SUL"}])");
		json.close();
		if (csv.open(QIODevice::WriteOnly | QIODevice::Truncate))
			csv.write("Nome;Code\r\nPrimeiro;https://a.example\r\n\"Segundo; com aspas\";https://b.example\r\n");
		csv.close();
		DataSource::Settings js;
		js.type = DataSource::Type::Json;
		js.name = QStringLiteral("selftest json");
		js.location = jsonFile;
		js.refreshMs = 200;
		jsonSource = engine->dataSources()->add(js)->id();
		DataSource::Settings cs;
		cs.type = DataSource::Type::Excel;
		cs.name = QStringLiteral("selftest csv");
		cs.location = csvFile;
		cs.refreshMs = 200;
		csvSource = engine->dataSources()->add(cs)->id();
		if (title) {
			TitleBinding headline;
			headline.source = jsonSource; // Auto: the "Headline" column
			engine->setTitleBinding(title, QStringLiteral("Headline.Text"), headline);
			TitleBinding code;
			code.source = csvSource;
			code.column = QStringLiteral("Code");
			code.format = QStringLiteral("{0}/lote");
			engine->setTitleBinding(title, QStringLiteral("Code.Text"), code);
		}
	});
	add(1000, [this] {
		DataSource *js = engine->dataSources()->find(jsonSource);
		DataSource *cs = engine->dataSources()->find(csvSource);
		const QHash<QString, QString> v = engine->titleValues(title);
		const bool ok = js && cs && js->table().columns == QStringList{QStringLiteral("LOTE"), QStringLiteral("Headline")} &&
				cs->table().rows.size() == 2 && cs->table().value(1, 0) == QStringLiteral("Segundo; com aspas") &&
				v.value(QStringLiteral("Headline.Text")) == QStringLiteral("NETUNO DA LAGOA") &&
				v.value(QStringLiteral("Code.Text")) == QStringLiteral("https://a.example/lote");
		check(QStringLiteral("data source: JSON e CSV no título"), ok,
		      QStringLiteral("json columns %1 | csv rows %2 | Headline=\"%3\" Code=\"%4\"%5")
			      .arg(js ? js->table().columns.join(QLatin1Char(',')) : QStringLiteral("-"))
			      .arg(cs ? cs->table().rows.size() : -1)
			      .arg(v.value(QStringLiteral("Headline.Text")), v.value(QStringLiteral("Code.Text")))
			      .arg(js && !js->error().isEmpty() ? QStringLiteral(" | ") + js->error() : QString()));
		if (js)
			js->next();
		if (cs)
			cs->next();
	});
	add(500, [this] {
		const QHash<QString, QString> v = engine->titleValues(title);
		const bool ok = v.value(QStringLiteral("Headline.Text")) == QStringLiteral("ESTRELA DO SUL") &&
				v.value(QStringLiteral("Code.Text")) == QStringLiteral("https://b.example/lote");
		check(QStringLiteral("data source: Next troca a linha"), ok,
		      QStringLiteral("Headline=\"%1\" Code=\"%2\"")
			      .arg(v.value(QStringLiteral("Headline.Text")), v.value(QStringLiteral("Code.Text"))));
	});
	// XML with an API-like document and an XPath with two attribute conditions.
	add(0, [this] {
		DataTable t;
		QString error;
		const QByteArray xml = R"(<state><inputs>
			<input key="1" type="VideoList" shortTitle="ANIMAIS"><list><item>a.mp4</item><item selected="true">b.mp4</item></list>NETUNO</input>
			<input key="2" type="Image" shortTitle="ANIMAIS">foto</input>
			<input key="3" type="VideoList" shortTitle="EXTRAS1">x</input></inputs></state>)";
		const bool parsed = DataParse::xml(xml, QStringLiteral("/state/inputs/input[@shortTitle='ANIMAIS'][@type='VideoList']"), &t, &error);
		DataTable all;
		DataParse::xml(xml, QStringLiteral("//input"), &all, &error);
		const bool ok = parsed && t.rows.size() == 1 && t.value(0, int(t.columns.indexOf(QStringLiteral("key")))) == QStringLiteral("1") &&
				t.value(0, int(t.columns.indexOf(QStringLiteral("Text")))) == QStringLiteral("NETUNO") && all.rows.size() == 3;
		check(QStringLiteral("data source: XML com XPath"), ok,
		      QStringLiteral("%1 row(s), columns %2, //input -> %3 %4")
			      .arg(t.rows.size()).arg(t.columns.join(QLatin1Char(','))).arg(all.rows.size()).arg(error));
	});
	// 9g. Title fields with the date / time and a countdown (docs/14): Headline shows the year now,
	// Code a 10 s countdown as "ss": 10 before Start, 09 or 08 after 1.3 s running, still the same
	// after a pause, 10 again after Reset.
	add(0, [this] {
		if (!title)
			return;
		TitleBinding clock;
		clock.kind = TitleBinding::Kind::Clock;
		clock.timeFormat = QStringLiteral("yyyy");
		engine->setTitleBinding(title, QStringLiteral("Headline.Text"), clock);
		TitleBinding countdown;
		countdown.kind = TitleBinding::Kind::Countdown;
		countdown.durationMs = 10000;
		countdown.timeFormat = QStringLiteral("ss");
		engine->setTitleBinding(title, QStringLiteral("Code.Text"), countdown);
		countdownBefore = engine->titleValues(title).value(QStringLiteral("Code.Text"));
		engine->countdownStart(title, QStringLiteral("Code.Text"));
	});
	add(1300, [this] {
		if (!title)
			return;
		engine->countdownPause(title, QStringLiteral("Code.Text"));
		const QString running = engine->titleValues(title).value(QStringLiteral("Code.Text"));
		const QString year = engine->titleValues(title).value(QStringLiteral("Headline.Text"));
		countdownAfter = running;
		check(QStringLiteral("titulo: data/hora no campo"), year == QString::number(QDate::currentDate().year()),
		      QStringLiteral("Headline = %1").arg(year));
		check(QStringLiteral("titulo: contagem regressiva"),
		      countdownBefore == QLatin1String("10") && (running == QLatin1String("09") || running == QLatin1String("08")),
		      QStringLiteral("before %1, after 1.3 s %2").arg(countdownBefore, running));
		// Month names in the language chosen for the field, not always English.
		TitleBinding month;
		month.kind = TitleBinding::Kind::Clock;
		month.timeFormat = QStringLiteral("MMMM");
		month.language = QStringLiteral("pt_BR");
		engine->setTitleBinding(title, QStringLiteral("Headline.Text"), month);
		const QString pt = engine->titleValues(title).value(QStringLiteral("Headline.Text"));
		month.language = QStringLiteral("en_US");
		engine->setTitleBinding(title, QStringLiteral("Headline.Text"), month);
		const QString en = engine->titleValues(title).value(QStringLiteral("Headline.Text"));
		const int m = QDate::currentDate().month();
		check(QStringLiteral("titulo: data na lingua escolhida"),
		      pt == QLocale(QStringLiteral("pt_BR")).monthName(m) && en == QLocale(QStringLiteral("en_US")).monthName(m),
		      QStringLiteral("pt_BR %1, en_US %2").arg(pt, en));
	});
	add(700, [this] {
		if (!title)
			return;
		const QString paused = engine->titleValues(title).value(QStringLiteral("Code.Text"));
		engine->countdownReset(title, QStringLiteral("Code.Text"));
		const QString reset = engine->titleValues(title).value(QStringLiteral("Code.Text"));
		check(QStringLiteral("titulo: pausa e reset da contagem"), paused == countdownAfter && reset == QLatin1String("10"),
		      QStringLiteral("paused %1 (was %2), reset %3").arg(paused, countdownAfter, reset));
		engine->setTitleBinding(title, QStringLiteral("Headline.Text"), TitleBinding());
		engine->setTitleBinding(title, QStringLiteral("Code.Text"), TitleBinding());
	});
	// 9l. Change (Input Settings > General): a red input, zoomed to 0.5 with a colour adjustment and
	// shown as a layer of another input and in Preview, is changed to a blue one: the blue one takes
	// its number, zoom, colour adjustment, the layer and the Preview.
	add(0, [this] {
		Input *red = engine->addColourInput(QColor(220, 20, 20), QStringLiteral("change red"));
		Input *holder = engine->addColourInput(QColor(20, 220, 20), QStringLiteral("change holder"));
		if (!red || !holder)
			return;
		Placement half;
		half.zoom = 0.5;
		engine->setPlacement(red, 0, half);
		ColourAdjust adjust;
		adjust.brightness = 0.2;
		engine->setColourAdjust(red, adjust);
		engine->setLayerInput(holder, 1, red);
		engine->setPreview(red);
		const int number = engine->numberOf(red);
		Input *blue = engine->addColourInput(QColor(20, 20, 220), QStringLiteral("change blue"));
		Input *now = engine->replaceInput(red, blue);
		const bool ok = now == blue && engine->numberOf(blue) == number && std::abs(blue->placement.zoom - 0.5) < 1e-6 &&
				std::abs(blue->colourAdjust.brightness - 0.2) < 1e-6 && engine->layerInput(holder, 1) == blue &&
				engine->preview() == blue && engine->inputs().size() >= 2;
		check(QStringLiteral("change: nova fonte mantem numero, posicao, cor, layer e preview"), ok,
		      QStringLiteral("number %1 (was %2), zoom %3, brightness %4, layer %5, preview %6")
			      .arg(engine->numberOf(blue))
			      .arg(number)
			      .arg(blue->placement.zoom)
			      .arg(blue->colourAdjust.brightness)
			      .arg(engine->layerInput(holder, 1) == blue)
			      .arg(engine->preview() == blue));
		engine->removeInput(holder);
		engine->removeInput(blue);
	});
	// 9k. A List with short Mark Outs must not run through by itself (2026-11-15 bug): right after an
	// item change the player still reports the previous file's time and end. Item 1 Out 1.5 s, item
	// 2 Out 0.8 s (less than item 1's time), item 3 plays on: 3 s later it must still be on item 3.
	add(0, [this, video1, video2] {
		cascadeList = engine->addListInput(QStringLiteral("selftest marks"), {video1, video2, video1});
		if (!cascadeList)
			return;
		cascadeList->listAutoNext = true;
		cascadeList->list[0].markOut = 1500;
		cascadeList->list[1].markOut = 800;
		engine->listGoTo(cascadeList, 0, true);
	});
	add(3800, [this] {
		if (!cascadeList)
			return;
		const qint64 time = obs_source_media_get_time(cascadeList->source);
		check(QStringLiteral("List: Mark Out curto nao dispara a lista"),
		      cascadeList->listIndex == 2 && engine->isPlaying(cascadeList) && time > 300,
		      QStringLiteral("item %1, playing %2, at %3 ms").arg(cascadeList->listIndex + 1).arg(engine->isPlaying(cascadeList)).arg(time));
		engine->removeInput(cascadeList);
		cascadeList = nullptr;
	});
	// 9l. Playback speed (Show/Hide PlayBack Speed): the player reopens the file for a new
	// speed; it must go on from where it was, playing (or paused) as it was, at the new speed.
	add(0, [this, video1] {
		OBSDataAutoRelease st = obs_data_create();
		obs_data_set_string(st, "local_file", video1.toUtf8().constData());
		obs_data_set_bool(st, "restart_on_activate", false);
		obs_data_set_bool(st, "close_when_inactive", false);
		obs_data_set_bool(st, "hw_decode", true);
		speedVideo = engine->addInput(InputType::Video, QStringLiteral("selftest speed"), st);
	});
	add(1500, [this] {
		if (!speedVideo)
			return;
		obs_source_media_set_time(speedVideo->source, 10000);
		engine->togglePlay(speedVideo);
	});
	add(1000, [this] {
		if (!speedVideo)
			return;
		speedFrom = time(speedVideo);
		// No flash (changes speed without one): the picture never goes dark and the time never
		// goes back while the speed changes. Sampled every ~33 ms for 1 s.
		const auto brightness = [this] {
			const QImage image = engine->snapshot(speedVideo->source, 64, 36);
			if (image.isNull())
				return -1.0;
			double sum = 0.0;
			for (int y = 0; y < image.height(); y++)
				for (int x = 0; x < image.width(); x++)
					sum += qGray(image.pixel(x, y));
			return sum / (image.width() * image.height());
		};
		speedBrightness = brightness();
		speedDarkest = 1e9;
		speedBackwards = 0;
		speedLast = speedFrom;
		for (int i = 1; i <= 30; i++)
			QTimer::singleShot(i * 33, this, [this, brightness] {
				if (!speedVideo)
					return;
				speedDarkest = std::min(speedDarkest, brightness());
				const qint64 now = time(speedVideo);
				if (now < speedLast - 100)
					speedBackwards++;
				speedLast = now;
			});
		engine->setSpeed(speedVideo, 200);
	});
	add(1100, [this] {
		check(QStringLiteral("velocidade: troca sem piscar (sem preto, sem voltar)"),
		      speedBrightness > 10 && speedDarkest > speedBrightness * 0.6 && speedBackwards == 0,
		      QStringLiteral("brightness %1, darkest %2, time went back %3 time(s)")
			      .arg(speedBrightness, 0, 'f', 1)
			      .arg(speedDarkest, 0, 'f', 1)
			      .arg(speedBackwards));
	});
	add(1400, [this] {
		if (!speedVideo)
			return;
		const qint64 t = time(speedVideo);
		// 2.5 s at 200 % (less the fade) is ~4.5-5 s of the file; at 100 % it would be 2.5 s.
		check(QStringLiteral("velocidade: 200% continua de onde estava, tocando"),
		      state(speedVideo) == OBS_MEDIA_STATE_PLAYING && t > speedFrom + 3800 && t < speedFrom + 5500,
		      QStringLiteral("state %1, from %2 to %3 ms in 2.5 s").arg(state(speedVideo)).arg(speedFrom).arg(t));
		engine->togglePlay(speedVideo);
	});
	add(800, [this] {
		if (!speedVideo)
			return;
		speedFrom = time(speedVideo);
		engine->setSpeed(speedVideo, 50);
	});
	add(1200, [this] {
		if (!speedVideo)
			return;
		const qint64 t = time(speedVideo);
		OBSDataAutoRelease st = obs_source_get_settings(speedVideo->source);
		Input *copy = engine->inputFromJson(engine->inputJson(speedVideo), nullptr);
		const bool kept = copy && copy->speed == 50;
		check(QStringLiteral("velocidade: pausado continua pausado no mesmo quadro, salva no projeto"),
		      state(speedVideo) == OBS_MEDIA_STATE_PAUSED && std::llabs(t - speedFrom) < 150 &&
			      obs_data_get_int(st, "speed_percent") == 50 && obs_data_get_int(st, "start_ms") == 0 && kept,
		      QStringLiteral("state %1, %2 -> %3 ms, speed %4, start %5, copy %6")
			      .arg(state(speedVideo))
			      .arg(speedFrom)
			      .arg(t)
			      .arg(obs_data_get_int(st, "speed_percent"))
			      .arg(obs_data_get_int(st, "start_ms"))
			      .arg(copy ? copy->speed : -1));
		if (copy)
			engine->removeInput(copy);
		engine->removeInput(speedVideo);
		speedVideo = nullptr;
	});
	// 9m. Video Call (SelfTestCall.cpp): only where Node.js and Chrome / Edge are installed.
	addCallChecks();
	// 9n. Automatically Play / Restart / Pause with Transition (SelfTestInputs.cpp).
	addTransitionOptionChecks();
	// 9n2. Shortcuts (SelfTestShortcuts.cpp).
	addFormatChecks();
	addShortcutChecks();
	addTriggerChecks();
	// 9o. Title animations (SelfTestTitle.cpp).
	addTitleAnimationChecks();
	// 9p. A List switching videos on air: no black, sound at once, no clicks (SelfTestListSwitch.cpp).
	addListSwitchChecks();
	addListFreezeChecks();
	addListMotionChecks();
	addListTransitionChecks();
	addCutToAirChecks();
	// 9p. PTZ cameras (SelfTestPtz.cpp): a pretend VISCA camera on this machine.
	addPtzChecks();
	addPtzBridgeChecks(); // SelfTestPtzBridge.cpp
	// 9s. A camera / capture card in the size and frame rate chosen (SelfTestCamera.cpp, Linux).
	addCameraModeChecks();
	// 9q. IP camera over RTSP (SelfTestRtsp.cpp): only with a test server.
	addRtspChecks();
	// 9t. Raffle (SelfTestRaffle.cpp): Shuffle and Wheel.
	addRaffleChecks();
	addSlidesChecks(); // PowerPoint (SelfTestSlides.cpp)
	addRaffleWheelChecks();
	// 9u. Show Caption (SelfTestCaption.cpp).
	addDropsAfterFormatChecks();
	addOutputDeviceChangeChecks();
	addChromaControlChecks();
	addListEmptyChecks();
	addVideoEndRestartChecks();
	addNetClockChecks();
	addWipeChecks();
	addDecodeSizeChecks();
	addListSyncChecks();
	addAssetReloadChecks();
	addCaptionChecks();
	addLayoutChecks();
	addSrtAudioChecks();
	addLinkChecks();
	addTransitionChecks();
	addOutputInputChecks();
	addRecordOutputChecks();
	addClipChecks();
	addWindowChecks();
	addCleanFeedChecks();
	addSrtAudioChecks();
	addScriptChecks();
	// 9k. A new input starts silent (Audio off, no Auto, the default buses - none unless set), and Add
	// Input's "Audio Visible in Mixer" unticked adds a video / List without a mixer channel.
	add(0, [this] {
		AudioEngine *audio = engine->audio();
		audio->clearTestNewInputs(); // the real defaults
		Input *video = engine->addFileInput(files[0]);
		Input *quiet = engine->addFileInput(files[0], false);
		Input *list = engine->addListInput(QStringLiteral("selftest quiet list"), {files[0]}, false);
		Input *copy = list ? engine->inputFromJson(engine->inputJson(list), nullptr) : nullptr;
		const bool silent = video && audio->hasAudio(video->source) && !audio->isOn(video->source) &&
				    !audio->follow(video->source) && audio->routing(video->source) == audio->defaultRouting();
		const bool noChannel = quiet && quiet->noAudio && !audio->hasAudio(quiet->source) && list && list->noAudio &&
				       !audio->hasAudio(list->source) && copy && copy->noAudio;
		check(QStringLiteral("input novo: audio desligado, sem Auto, buses padrao"), silent,
		      QStringLiteral("on %1, auto %2, routing %3 (default %4)")
			      .arg(video && audio->isOn(video->source))
			      .arg(video && audio->follow(video->source))
			      .arg(video ? audio->routing(video->source) : 0)
			      .arg(audio->defaultRouting()));
		check(QStringLiteral("add input: Audio Visible in Mixer desmarcado, sem canal (video e List, salvo)"), noChannel,
		      QStringLiteral("video %1, list %2, reopened %3")
			      .arg(quiet && !audio->hasAudio(quiet->source))
			      .arg(list && !audio->hasAudio(list->source))
			      .arg(copy && copy->noAudio));
		for (Input *in : {copy, list, quiet, video})
			engine->removeInput(in);
		audio->setTestNewInputs(true, AudioEngine::MasterBit);
	});
	// 9j. Audio Input (docs/23): the computer's sound as an input, heard at once (no Auto), Mono L
	// and Mute in Headphones kept when the project is saved and opened again.
	add(0, [this] {
		Input *in = engine->addAudioInput(AudioInputKind::System, QStringLiteral("default"), QStringLiteral("selftest audio"),
						  AudioEngine::ChannelMode::MonoLeft, true);
		AudioEngine *audio = engine->audio();
		bool ok = in && qstrcmp(obs_source_get_unversioned_id(in->source),
					Engine::audioInputSourceId(AudioInputKind::System)) == 0 &&
			  audio->isOn(in->source) && !audio->follow(in->source);
		Input *copy = in ? engine->inputFromJson(engine->inputJson(in), nullptr) : nullptr;
		const bool kept = copy && audio->muteInHeadphones(copy->source) &&
				  audio->channelMode(copy->source) == AudioEngine::ChannelMode::MonoLeft &&
				  qstrcmp(obs_source_get_unversioned_id(copy->source), obs_source_get_unversioned_id(in->source)) == 0;
		// The same audio twice would be mixed twice: Add Input points to this one instead.
		const bool guarded = in && engine->inputUsingAudioDevice(AudioInputKind::System, QStringLiteral("default")) == in &&
				     !engine->inputUsingAudioDevice(AudioInputKind::Device, QStringLiteral("default"));
		check(QStringLiteral("audio input: o mesmo audio nao entra duas vezes"), guarded,
		      QStringLiteral("System Audio found in use: %1").arg(guarded));
		check(QStringLiteral("audio input: som do sistema, ligado, salvo no projeto"), ok && kept,
		      QStringLiteral("source %1, on %2, auto %3; reopened: mute in headphones %4, mono L %5")
			      .arg(in ? QString::fromUtf8(obs_source_get_unversioned_id(in->source)) : QStringLiteral("-"))
			      .arg(in && audio->isOn(in->source))
			      .arg(in && audio->follow(in->source))
			      .arg(copy && audio->muteInHeadphones(copy->source))
			      .arg(copy && audio->channelMode(copy->source) == AudioEngine::ChannelMode::MonoLeft));
		engine->removeInput(copy);
		// Reset (right click): the capture opens again, the input stays the same (device, mixer).
		if (in) {
			obs_source_t *before = in->source;
			engine->resetInput(in);
			OBSDataAutoRelease after = obs_source_get_settings(in->source);
			check(QStringLiteral("reset: entrada continua a mesma"),
			      in->source == before && QString::fromUtf8(obs_data_get_string(after, "device_id")) == QLatin1String("default") &&
				      audio->isOn(in->source),
			      QStringLiteral("device_id %1").arg(QString::fromUtf8(obs_data_get_string(after, "device_id"))));
		}
		engine->removeInput(in);
	});
	// 9i. SRT and NDI outputs (docs/20): the Output goes out over SRT (listener on 9911) and NDI, and
	// comes back in through an SRT input (caller) and an NDI input. The saved output settings are
	// put back at the end (the test must not leave them on).
	add(0, [this] {
		savedNet = engine->netOutputSettings();
		NetOutputSettings test;
		OutputSettings &out1 = test.outputs[0];
		out1.ndi = Ndi::available();
		out1.omt = Omt::available();
		out1.srt = true;
		out1.srtSettings.mode = SrtSettings::Mode::Listener;
		out1.srtSettings.port = 9911;
		out1.srtSettings.latencyMs = 120;
		out1.srtSettings.videoKbps = 2500;
		out1.rtsp = true; // and served over RTSP (docs/34), pulled back below by TCP and by UDP
		test.rtspPort = 18554;
		// Output 2 shows the MultiView over NDI (a view rendered only for it).
		test.outputs[1].source = OutputSettings::Source::MultiView;
		test.outputs[1].ndi = Ndi::available();
		engine->setNetOutputSettings(test);
		netLag = engine->frameStats().renderLagged;
	});
	add(1500, [this] {
		SrtSettings caller;
		caller.host = QStringLiteral("127.0.0.1");
		caller.port = 9911;
		caller.latencyMs = 120;
		srtIn = engine->addSrtInput(caller, QStringLiteral("selftest SRT"));
		// Starting the encoders (SRT, RTSP: NVENC) costs a few frames once; what counts is sending.
		netStartLost = engine->frameStats().renderLagged - netLag;
		netLag = engine->frameStats().renderLagged;
		Engine::RtspCamera c;
		c.host = QStringLiteral("127.0.0.1");
		c.port = 18554;
		c.path = QStringLiteral("/output1");
		c.protocol = QStringLiteral("tcp");
		rtspTcp = engine->addRtspInput(c, QStringLiteral("selftest RTSP out TCP"));
		c.protocol = QStringLiteral("udp");
		rtspUdp = engine->addRtspInput(c, QStringLiteral("selftest RTSP out UDP"));
	});
	add(6000, [this] {
		const bool picture = srtIn && obs_source_get_width(srtIn->source) > 0 &&
				     Engine::streamReceiving(srtIn);
		check(QStringLiteral("SRT: a saida chega a uma entrada SRT"),
		      picture && engine->srtState() == Engine::SrtState::Connected,
		      QStringLiteral("input %1x%2 state %3, output: %4")
			      .arg(srtIn ? obs_source_get_width(srtIn->source) : 0)
			      .arg(srtIn ? obs_source_get_height(srtIn->source) : 0)
			      .arg(Engine::streamReceiving(srtIn) ? 1 : 0)
			      .arg(engine->srtStatusText()));
		for (Input *in : {rtspTcp, rtspUdp}) {
			obs_source_t *s = in ? in->source.Get() : nullptr;
			check(in == rtspTcp ? QStringLiteral("RTSP: a saida chega por TCP") : QStringLiteral("RTSP: a saida chega por UDP"),
			      s && Rtsp::videoFrames(s) > 60 && Rtsp::audioFrames(s) > 60 && obs_source_get_width(s) == engine->baseWidth(),
			      QStringLiteral("%1 video frames, %2 audio frames, %3x%4; %5")
				      .arg(s ? Rtsp::videoFrames(s) : 0)
				      .arg(s ? Rtsp::audioFrames(s) : 0)
				      .arg(s ? obs_source_get_width(s) : 0)
				      .arg(s ? obs_source_get_height(s) : 0)
				      .arg(engine->rtspStatusText()));
		}
		check(QStringLiteral("RTSP: dois receptores ao mesmo tempo"),
		      engine->rtspStatusText().contains(QLatin1String("2 receivers")), engine->rtspStatusText());
		engine->removeInput(rtspTcp);
		engine->removeInput(rtspUdp);
		rtspTcp = rtspUdp = nullptr;
		// A second SRT input calling a port nobody listens on fails again and again: with FFmpeg's SRT
		// each failure dropped the other SRT inputs (2026-11-24, Linux). SrtLink keeps them apart.
		SrtSettings dead;
		dead.host = QStringLiteral("127.0.0.1");
		dead.port = 9918;
		srtDead = engine->addSrtInput(dead, QStringLiteral("selftest SRT nobody"));
		srtFrames = srtIn ? Rtsp::videoFrames(srtIn->source) : 0;
		if (!Ndi::available())
			return;
		auto receive = [this](const QString &output, const QString &name) -> Input * {
			QString found;
			for (const QString &n : Ndi::sources())
				if (n.contains(output))
					found = n;
			if (found.isEmpty())
				return nullptr;
			OBSDataAutoRelease st = obs_data_create();
			obs_data_set_string(st, "ndi_name", found.toUtf8().constData());
			return engine->addInput(InputType::NDI, name, st);
		};
		ndiBack = receive(QStringLiteral("obsMix - Output 1"), QStringLiteral("selftest NDI back"));
		ndiView = receive(QStringLiteral("obsMix - Output 2"), QStringLiteral("selftest NDI view"));
		// OMT: the same Output 1, received back by an OMT input.
		for (const QString &n : Omt::sources())
			if (n.contains(QLatin1String("obsMix - Output 1")))
				omtBack = engine->addOmtInput(n);
	});
	add(8000, [this] {
		// Still playing 8 s later: the SRT input did not drop (OBS's own SRT output used to drop it).
		// NDI takes about 4 s to connect to a new source, then sends.
		const unsigned long long frames = srtIn ? Rtsp::videoFrames(srtIn->source) - srtFrames : 0;
		const bool steady = srtIn && Engine::streamReceiving(srtIn) && frames >= 200;
		check(QStringLiteral("SRT: entrada continua conectada (outra SRT falhando ao lado)"), steady,
		      QStringLiteral("%1 frames in 8 s").arg(frames));
		if (srtDead)
			engine->removeInput(srtDead);
		srtDead = nullptr;
		if (Ndi::available()) {
			// Its sound is in the mix all the time (not dropped as late): sampled for half a second.
			int heard = 0;
			for (int i = 0; ndiBack && i < 50; i++) {
				heard += obs_source_audio_pending(ndiBack->source) ? 0 : 2;
				os_sleep_ms(10);
			}
			check(QStringLiteral("NDI: a saida chega a uma entrada NDI, com o som sempre na mistura"),
			      ndiBack && Ndi::videoFrames(ndiBack->source) > 30 && Ndi::audioFrames(ndiBack->source) > 30 && heard >= 80,
			      QStringLiteral("%1 video frames, %2 audio frames, %3 receiver(s); sound in the mix %4 % of the time")
				      .arg(ndiBack ? Ndi::videoFrames(ndiBack->source) : 0)
				      .arg(ndiBack ? Ndi::audioFrames(ndiBack->source) : 0)
				      .arg(engine->ndiConnections())
				      .arg(heard));
		}
		if (Omt::available())
			check(QStringLiteral("OMT: a saida chega a uma entrada OMT"),
			      omtBack && Omt::videoFrames(omtBack->source) > 30 && Omt::audioFrames(omtBack->source) > 30,
			      QStringLiteral("%1 video frames, %2 audio frames, %3 source(s) seen: %4")
				      .arg(omtBack ? Omt::videoFrames(omtBack->source) : 0)
				      .arg(omtBack ? Omt::audioFrames(omtBack->source) : 0)
				      .arg(Omt::sources().size())
				      .arg(Omt::sources().join(QStringLiteral(", "))));
		engine->removeInput(omtBack);
		omtBack = nullptr;
		if (Ndi::available())
			check(QStringLiteral("saidas: Output 2 (MultiView) sai por NDI"), ndiView && Ndi::videoFrames(ndiView->source) > 30,
			      QStringLiteral("%1 video frames").arg(ndiView ? Ndi::videoFrames(ndiView->source) : 0));
		// The MultiView itself: green frame round Preview (top left), red round Program (top right).
		const QImage mv = renderSource(engine->multiviewSource(), engine->baseWidth(), engine->baseHeight());
		const QColor left = mv.isNull() ? QColor() : mv.pixelColor(1, 270);
		const QColor right = mv.isNull() ? QColor() : mv.pixelColor(int(engine->baseWidth()) - 2, 270);
		check(QStringLiteral("multiview: Preview verde, Output vermelho"),
		      left.green() > 150 && left.red() < 90 && right.red() > 150 && right.green() < 90,
		      QStringLiteral("left %1, right %2").arg(left.name(), right.name()));
		engine->removeInput(ndiView);
		ndiView = nullptr;
		const uint32_t lagged = engine->frameStats().renderLagged - netLag;
		check(QStringLiteral("SRT/NDI/RTSP: sem perder quadros enquanto envia"), lagged <= 2,
		      QStringLiteral("%1 frame(s) lost while sending; %2 while the encoders started").arg(lagged).arg(netStartLost));
		engine->removeInput(srtIn);
		engine->removeInput(ndiBack);
		srtIn = ndiBack = nullptr;
		// A listener input waiting for a sender is removed at once (its wait is interrupted).
		SrtSettings listener;
		listener.mode = SrtSettings::Mode::Listener;
		listener.port = 9912;
		Input *waiting = engine->addSrtInput(listener, QStringLiteral("selftest SRT listener"));
		QTimer::singleShot(1500, this, [this, waiting] {
			QElapsedTimer t;
			t.start();
			engine->removeInput(waiting);
			check(QStringLiteral("SRT: entrada esperando conexao fecha na hora"), t.elapsed() < 500,
			      QStringLiteral("removed in %1 ms").arg(t.elapsed()));
		});
		// The output goes back to what it was (off), and stops at once too.
		QElapsedTimer t;
		t.start();
		engine->setNetOutputSettings(savedNet);
		check(QStringLiteral("SRT/NDI: desligar a saida nao trava"), t.elapsed() < 500,
		      QStringLiteral("%1 ms").arg(t.elapsed()));
	});
	// 9h. Photos input (docs/19): a folder of red, green and blue pictures (the blue one square, so it
	// gets black bars), shown in name order; Next and Go To change the picture; playing without Loop
	// stops on the last one, with Loop it goes round to the first; reopened from the project it
	// comes back on the same photo with the same settings.
	add(0, [this] {
		photosDir = QDir::temp().filePath(QStringLiteral("obsmix-selftest-photos"));
		QDir(photosDir).removeRecursively();
		QDir().mkpath(photosDir);
		const std::pair<const char *, QColor> pictures[] = {
			{"a.png", QColor(220, 20, 20)}, {"b.png", QColor(20, 220, 20)}, {"c.png", QColor(20, 20, 220)}};
		for (const auto &[file, colour] : pictures) {
			QImage img(file[0] == 'c' ? QSize(1000, 1000) : QSize(1920, 1080), QImage::Format_RGB32);
			img.fill(colour);
			img.save(QDir(photosDir).filePath(QString::fromLatin1(file)));
		}
		QFile notes(QDir(photosDir).filePath(QStringLiteral("notes.txt"))); // not a picture: left out
		if (notes.open(QIODevice::WriteOnly))
			notes.write("x");
		PhotoSettings s;
		s.seconds = 1;
		s.effectMs = 200;
		photosIn = engine->addPhotosInput(photosDir, s);
		photosLag = engine->frameStats().renderLagged;
	});
	add(1000, [this] {
		if (!photosIn)
			return;
		const QImage img = renderSource(photosIn->sceneSource(), engine->baseWidth(), engine->baseHeight());
		check(QStringLiteral("photos: le a pasta (so imagens, por nome)"),
		      photosIn->photos->files.size() == 3 && photosIn->photos->index == 0 && colourAt(img, 960, 540) == 'R' &&
			      engine->inputLabel(photosIn) == QLatin1String("obsmix-selftest-photos - a.png"),
		      QStringLiteral("%1 file(s), index %2, centre %3, label %4")
			      .arg(photosIn->photos->files.size())
			      .arg(photosIn->photos->index)
			      .arg(QChar(colourAt(img, 960, 540)))
			      .arg(engine->inputLabel(photosIn)));
		engine->listNext(photosIn); // the Next button of Preview / Output
	});
	add(700, [this] {
		if (!photosIn)
			return;
		const QImage next = renderSource(photosIn->sceneSource(), engine->baseWidth(), engine->baseHeight());
		const char afterNext = colourAt(next, 960, 540);
		engine->photosGoTo(photosIn, 2);
		QTimer::singleShot(700, this, [this, afterNext] {
			if (!photosIn)
				return;
			const QImage img = renderSource(photosIn->sceneSource(), engine->baseWidth(), engine->baseHeight());
			check(QStringLiteral("photos: proxima e escolher a foto (com barras pretas)"),
			      afterNext == 'G' && colourAt(img, 960, 540) == 'B' && colourAt(img, 100, 540) == 'K',
			      QStringLiteral("next %1, go to 3: centre %2, side %3")
				      .arg(QChar(afterNext))
				      .arg(QChar(colourAt(img, 960, 540)))
				      .arg(QChar(colourAt(img, 100, 540))));
			photosJson = engine->inputJson(photosIn);
			engine->setLooping(photosIn, false);
			engine->togglePlay(photosIn); // on the last photo, without Loop
		});
	});
	add(2500, [this] {
		if (!photosIn)
			return;
		const bool stopped = photosIn->photos->index == 2 && !engine->isPlaying(photosIn);
		engine->setLooping(photosIn, true);
		engine->togglePlay(photosIn);
		QTimer::singleShot(1700, this, [this, stopped] {
			if (!photosIn)
				return;
			check(QStringLiteral("photos: sem Loop para na ultima, com Loop volta a primeira"),
			      stopped && photosIn->photos->index == 0,
			      QStringLiteral("stopped at the end %1, after 1.7 s with Loop: photo %2")
				      .arg(stopped)
				      .arg(photosIn->photos->index + 1));
			engine->togglePlay(photosIn);
			photosCopy = engine->inputFromJson(photosJson, nullptr);
		});
	});
	add(2700, [this] {
		if (!photosIn)
			return;
		const uint32_t lagged = engine->frameStats().renderLagged - photosLag;
		const bool ok = photosCopy && photosCopy->photos && photosCopy->photos->index == 2 &&
				photosCopy->photos->settings.seconds == 1 && photosCopy->photos->settings.effectMs == 200;
		check(QStringLiteral("photos: volta do projeto na mesma foto"), ok,
		      QStringLiteral("photo %1, %2 s, %3 ms; frames lost during the photos checks: %4")
			      .arg(photosCopy && photosCopy->photos ? photosCopy->photos->index + 1 : 0)
			      .arg(photosCopy && photosCopy->photos ? photosCopy->photos->settings.seconds : -1)
			      .arg(photosCopy && photosCopy->photos ? photosCopy->photos->settings.effectMs : -1)
			      .arg(lagged));
		engine->removeInput(photosCopy);
		photosCopy = nullptr;
		// Dragged order (SlideShow window): c, a, b; the photo on screen stays; kept by the project.
		const QString current = photosIn->photos->files.value(photosIn->photos->index);
		const QStringList all = photosIn->photos->files;
		engine->setPhotoOrder(photosIn, {all[2], all[0], all[1]});
		const QJsonObject saved = engine->inputJson(photosIn);
		Input *reopened = engine->inputFromJson(saved, nullptr);
		photosCopy = reopened;
		const bool kept = photosIn->photos->files.value(photosIn->photos->index) == current &&
				  photosIn->photos->settings.order == PhotoSettings::Order::Custom;
		QTimer::singleShot(800, this, [this, kept] {
			const QStringList order = photosCopy && photosCopy->photos ? photosCopy->photos->files : QStringList();
			QStringList names;
			for (const QString &f : order)
				names << QFileInfo(f).fileName();
			check(QStringLiteral("photos: ordem arrastada (Custom) e salva no projeto"),
			      kept && names == QStringList{"c.png", "a.png", "b.png"},
			      QStringLiteral("same photo on screen %1, reopened order %2").arg(kept).arg(names.join(QLatin1Char(','))));
			engine->removeInput(photosCopy);
			engine->removeInput(photosIn);
			photosCopy = photosIn = nullptr;
			QDir(photosDir).removeRecursively();
		});
	});
	// 9b. Flip horizontal / vertical: a blue layer cropped to the bottom-right of the top-right quarter
	// goes to its top-left when flipped both ways (the picture mirrored in its own box).
	auto flipBase = std::make_shared<Input *>(nullptr);
	add(0, [this, flipBase] {
		*flipBase = engine->addColourInput(QColor(220, 20, 20));
		Input *blue = engine->addColourInput(QColor(20, 20, 220));
		if (!*flipBase || !blue || !engine->setLayerInput(*flipBase, 1, blue))
			return;
		Placement main;
		main.zoom = 0.5; // red in the middle (x 480..1440, y 270..810)
		engine->setPlacement(*flipBase, 0, main);
		Placement p;
		p.zoom = 0.5;
		p.panX = 0.5;
		p.panY = 0.5;
		p.crop = true;
		p.cropX1 = 0.5;
		p.cropY1 = 0.5;
		engine->setPlacement(*flipBase, 1, p);
	});
	add(300, [this, flipBase] {
		if (!*flipBase)
			return;
		const QImage before = renderSource((*flipBase)->sceneSource(), engine->baseWidth(), engine->baseHeight());
		Placement p = engine->placement(*flipBase, 1);
		p.flipH = p.flipV = true;
		engine->setPlacement(*flipBase, 1, p);
		const QImage after = renderSource((*flipBase)->sceneSource(), engine->baseWidth(), engine->baseHeight());
		const QString got = QString(QChar(colourAt(before, 1700, 400))) + colourAt(before, 1200, 135) +
				    colourAt(after, 1700, 400) + colourAt(after, 1200, 135);
		Input *copy = engine->cloneInput(*flipBase); // through the project JSON
		const bool saved = copy && engine->placement(copy, 1).flipH && engine->placement(copy, 1).flipV;
		check(QStringLiteral("posicao: flip horizontal e vertical (e salvo no projeto)"), got == QLatin1String("BKKB") && saved,
		      QStringLiteral("pixels %1 (want BKKB), saved %2").arg(got).arg(saved));
		Input *blue = engine->layerInput(*flipBase, 1);
		for (Input *in : {copy, *flipBase, blue})
			if (in)
				engine->removeInput(in);
	});
	// 10. Position and layers: a blue input as layer 1 of a red one, zoom 0.5 in the top-right
	// quarter with a green border; then cropped to its right half; then the main picture zoomed
	// out. Checked on the pixels the scene really draws (output 1920x1080 during the check).
	add(0, [this] {
		layerBase = engine->addColourInput(QColor(220, 20, 20));
		layerTop = engine->addColourInput(QColor(20, 20, 220));
		if (!layerBase || !layerTop || !engine->setLayerInput(layerBase, 1, layerTop))
			return;
		Placement p;
		p.zoom = 0.5;
		p.panX = 0.5;
		p.panY = 0.5;
		p.border = true;
		p.thickness = 10;
		p.borderColour = QColor(20, 220, 20);
		engine->setPlacement(layerBase, 1, p);
	});
	add(300, [this] {
		if (!layerBase)
			return;
		const uint32_t w = engine->baseWidth(), h = engine->baseHeight();
		const QImage img = renderSource(layerBase->sceneSource(), w, h);
		// Top-right quarter: x 960..1920, y 0..540.
		const QString got = QString(QChar(colourAt(img, 480, 540))) + colourAt(img, 1440, 270) +
				    colourAt(img, 1914, 270) + colourAt(img, 965, 270) + colourAt(img, 1440, 535) +
				    colourAt(img, 1440, 700);
		check(QStringLiteral("camadas: layer com zoom, pan e borda"), w == 1920 && got == QLatin1String("RBGGGR"),
		      QStringLiteral("%1x%2, pixels %3 (want RBGGGR)").arg(w).arg(h).arg(got));
		// With a border the layer is drawn through VideoProxy's frame: its colours come out exactly as they
		// are (an sRGB encode twice showed dark parts lighter, washed out: 20 came out as ~80).
		const QColor layerColour = img.isNull() ? QColor() : img.pixelColor(1440, 270);
		const bool exact = layerColour.isValid() && std::abs(layerColour.red() - 20) <= 6 &&
				   std::abs(layerColour.green() - 20) <= 6 && std::abs(layerColour.blue() - 220) <= 6;
		check(QStringLiteral("camadas: layer com borda mantem a cor (20,20,220)"), exact,
		      QStringLiteral("got %1,%2,%3").arg(layerColour.red()).arg(layerColour.green()).arg(layerColour.blue()));
		Placement p = engine->placement(layerBase, 1);
		p.border = false;
		p.crop = true;
		p.cropX1 = 0.5; // only its right half
		engine->setPlacement(layerBase, 1, p);
		Placement main;
		main.zoom = 0.5; // the red picture in the middle, black around it
		engine->setPlacement(layerBase, 0, main);
	});
	add(300, [this] {
		if (!layerBase)
			return;
		const QImage img = renderSource(layerBase->sceneSource(), engine->baseWidth(), engine->baseHeight());
		const QString got = QString(QChar(colourAt(img, 1100, 400))) + colourAt(img, 1700, 270) +
				    colourAt(img, 960, 540) + colourAt(img, 100, 900);
		check(QStringLiteral("camadas: crop e zoom da principal"), got == QLatin1String("RBRK"),
		      QStringLiteral("pixels %1 (want RBRK)").arg(got));
		// Clone goes through the project JSON: the copy has the same layer and placements.
		Input *copy = engine->cloneInput(layerBase);
		const Placement l1 = copy ? engine->placement(copy, 1) : Placement();
		const bool cloned = copy && engine->layerInput(copy, 1) == layerTop && l1.crop && l1.cropX1 == 0.5 &&
				    l1.zoom == 0.5 && engine->placement(copy, 0).zoom == 0.5;
		check(QStringLiteral("camadas: clone/projeto guarda as layers"), cloned,
		      QStringLiteral("layer 1 = %1, zoom %2, crop %3").arg(copy && engine->layerInput(copy, 1) ? engine->layerInput(copy, 1)->name : QStringLiteral("none")).arg(l1.zoom).arg(l1.cropX1));
		// The copy is independent: changing its layers and position leaves the original as it was,
		// also in the picture it draws.
		if (copy) {
			const QImage before = renderSource(layerBase->sceneSource(), engine->baseWidth(), engine->baseHeight());
			engine->setLayerInput(copy, 1, nullptr);
			engine->setPlacement(copy, 0, Placement());
			const QImage after = renderSource(layerBase->sceneSource(), engine->baseWidth(), engine->baseHeight());
			const bool same = engine->layerInput(layerBase, 1) == layerTop && engine->placement(layerBase, 0).zoom == 0.5 &&
					  engine->placement(layerBase, 1).crop && before == after;
			const QImage copied = renderSource(copy->sceneSource(), engine->baseWidth(), engine->baseHeight());
			check(QStringLiteral("clone: mudar a copia nao muda a original"), same && colourAt(copied, 1700, 270) == 'R',
			      QStringLiteral("original kept %1, copy top-right %2 (want R: its layer removed)")
				      .arg(same).arg(QChar(colourAt(copied, 1700, 270))));
		}
		engine->removeInput(copy);
		// Blank: transparent, so only its layer shows (the blue one, zoomed out in the middle).
		Input *blank = engine->addBlankInput();
		if (blank) {
			engine->setLayerInput(blank, 1, layerTop);
			Placement half;
			half.zoom = 0.5;
			engine->setPlacement(blank, 1, half);
			const QImage b = renderSource(blank->sceneSource(), engine->baseWidth(), engine->baseHeight());
			const int cornerAlpha = b.isNull() ? -1 : b.pixelColor(100, 100).alpha();
			check(QStringLiteral("camadas: Blank transparente com layer"),
			      blank->name == QLatin1String("Blank") && cornerAlpha == 0 && colourAt(b, 960, 540) == 'B',
			      QStringLiteral("name %1, corner alpha %2, centre %3").arg(blank->name).arg(cornerAlpha).arg(QChar(colourAt(b, 960, 540))));
			engine->removeInput(blank);
		}
		engine->removeInput(layerTop);
		const bool cleared = !engine->layerInput(layerBase, 1);
		check(QStringLiteral("camadas: apagar a entrada tira a layer"), cleared, QString());
		engine->removeInput(layerBase);
		layerBase = layerTop = nullptr;
	});
	// 9a. An empty List (Add Input with no files) and a project whose files are gone: a Video that is
	// gone is not opened, a List comes back without its missing files (empty if none is left), an
	// input unticked in Open Preset ("skip") is left out.
	add(0, [this, video1, video2] {
		Input *empty = engine->addListInput(QStringLiteral("selftest empty list"), {});
		bool ok = empty && empty->list.empty();
		if (empty) {
			engine->togglePlay(empty); // nothing to play: must not fail
			engine->addListFiles(empty, {video2});
			ok = ok && empty->list.size() == 1;
			engine->setListItems(empty, {});
			ok = ok && empty->list.empty() && engine->inputLabel(empty) == empty->name;
			engine->removeInput(empty);
		}
		check(QStringLiteral("List vazia: cria, recebe itens, volta a vazia"), ok, QString());

		const QString gone = QDir::temp().filePath(QStringLiteral("obsmix-selftest-gone/video.mp4"));
		auto item = [](const QString &path) { return QJsonObject{{"path", path}}; };
		const QJsonObject project{
			{"inputs",
			 QJsonArray{
				 QJsonObject{{"type", "video"}, {"name", "gone video"}, {"settings", QJsonObject{{"local_file", gone}}}},
				 QJsonObject{{"type", "list"}, {"name", "half list"}, {"items", QJsonArray{item(gone), item(video1)}}},
				 QJsonObject{{"type", "list"}, {"name", "empty list"}, {"items", QJsonArray{item(gone)}}},
				 QJsonObject{{"type", "video"},
					     {"name", "skipped"},
					     {"skip", true},
					     {"settings", QJsonObject{{"local_file", video1}}}}}}};
		const size_t before = engine->inputs().size();
		QStringList missing;
		engine->loadProject(project, &missing);
		std::vector<Input *> made;
		for (size_t i = before; i < engine->inputs().size(); i++)
			made.push_back(engine->inputs()[i].get());
		const bool shape = made.size() == 2 && made[0]->name == QLatin1String("half list") && made[0]->list.size() == 1 &&
				   made[1]->name == QLatin1String("empty list") && made[1]->list.empty() && missing.contains(gone);
		check(QStringLiteral("projeto com arquivos sumidos: List fica, o resto nao abre"), shape,
		      QStringLiteral("%1 input(s) made, missing %2").arg(made.size()).arg(missing.join(QStringLiteral(", "))));
		for (Input *in : made)
			engine->removeInput(in);
	});
	// 9c. An image in a List stays its time (here 1 s) and then the List rules apply: with Auto Next
	// it goes to the next item; without Auto Next and Loop it stays and the List stops.
	add(0, [this, video2] {
		QImage png(320, 180, QImage::Format_ARGB32);
		png.fill(QColor(20, 20, 220));
		photoPng = QDir::temp().filePath(QStringLiteral("obsmix-selftest-photo.png"));
		png.save(photoPng);
		photoList = engine->addListInput(QStringLiteral("selftest photo list"), {photoPng, video2});
		photoStay = engine->addListInput(QStringLiteral("selftest photo stays"), {photoPng, video2});
		if (!photoList || !photoStay)
			return;
		engine->setListImageSeconds(photoList, 1);
		engine->setListImageSeconds(photoStay, 1);
		engine->setListAutoNext(photoStay, false);
		engine->cutDirect(photoList);
		engine->toggleOverlay(1, photoStay);
	});
	add(2200, [this] {
		if (!photoList || !photoStay)
			return;
		check(QStringLiteral("List: foto fica o tempo e vai ao proximo"), photoList->listIndex == 1,
		      QStringLiteral("item %1 after 2.2 s (image time 1 s)").arg(photoList->listIndex));
		check(QStringLiteral("List: foto sem Auto Next nem Loop fica e para"),
		      photoStay->listIndex == 0 && !photoStay->listPlaying,
		      QStringLiteral("item %1, playing %2").arg(photoStay->listIndex).arg(photoStay->listPlaying));
		// The whole list's time (shown under Preview / Output with Auto Next): photo 1 s + the video.
		qint64 elapsed = 0, total = 0;
		const bool known = engine->listTimes(photoList, &elapsed, &total);
		const qint64 video = photoList->list.size() > 1 ? photoList->list[1].durationMs : -1;
		check(QStringLiteral("List: tempo da lista inteira"),
		      known && video > 0 && total == 1000 + video && elapsed >= 1000 && elapsed < 1000 + 3000,
		      QStringLiteral("known %1, elapsed %2 of %3 ms (video %4 ms)").arg(known).arg(elapsed).arg(total).arg(video));
		engine->toggleOverlay(1, photoStay);
		engine->removeInput(photoList);
		engine->removeInput(photoStay);
		photoList = photoStay = nullptr;
		QFile::remove(photoPng);
	});
	// 9b. The end without Loop: the last item of a List and a Video stay paused on their last frame
	// (the player would clear the picture at the very end and leave the input transparent).
	add(0, [this, video2] {
		endList = engine->addListInput(QStringLiteral("selftest end list"), {video2});
		OBSDataAutoRelease st = obs_data_create();
		obs_data_set_string(st, "local_file", video2.toUtf8().constData());
		endVideo = engine->addInput(InputType::Video, QStringLiteral("selftest end video"), st);
	});
	add(1500, [this] {
		if (!endList || !endVideo)
			return;
		engine->cutDirect(endList);
		engine->toggleOverlay(0, endVideo);
	});
	add(1500, [this] {
		if (!endList)
			return;
		for (Input *in : {endList, endVideo})
			obs_source_media_set_time(in->source, obs_source_media_get_duration(in->source) - 1200);
	});
	add(3000, [this] {
		if (!endList)
			return;
		for (Input *in : {endList, endVideo}) {
			const QImage img = renderSource(in->sceneSource(), engine->baseWidth(), engine->baseHeight());
			const int alpha = img.isNull() ? -1 : img.pixelColor(960, 540).alpha();
			const qint64 duration = obs_source_media_get_duration(in->source);
			const qint64 t = time(in);
			check(in == endList ? QStringLiteral("fim da List sem Loop: pausa no ultimo quadro")
					    : QStringLiteral("fim do Video sem Loop: pausa no ultimo quadro"),
			      state(in) == OBS_MEDIA_STATE_PAUSED && alpha == 255 && t > duration - 1000,
			      QStringLiteral("state %1, time %2 of %3 ms, picture alpha %4").arg(state(in)).arg(t).arg(duration).arg(alpha));
		}
		engine->togglePlay(endVideo); // Play at the end: from the start again
	});
	add(1500, [this] {
		if (!endList)
			return;
		check(QStringLiteral("Play depois do fim recomeca"), state(endVideo) == OBS_MEDIA_STATE_PLAYING && time(endVideo) < 3000,
		      QStringLiteral("state %1, time %2 ms").arg(state(endVideo)).arg(time(endVideo)));
		engine->toggleOverlay(0, endVideo);
		engine->removeInput(endList);
		engine->removeInput(endVideo);
		endList = endVideo = nullptr;
	});
	// 9d. Colour Key and Colour Adjust (docs/18), read on the pixels the input draws: a pure green
	// picture keyed out (Chroma Key), a white one keyed out by Luma Key, a red one turned grey by
	// Saturation -1, an orange one made neutral by Auto White Balance, and a Clone that keeps the key.
	add(0, [this] {
		const uint32_t w = engine->baseWidth(), h = engine->baseHeight();
		auto centre = [&](Input *in) { return engine->snapshot(in->sceneSource(), w, h).pixelColor(int(w / 2), int(h / 2)); };

		Input *green = engine->addColourInput(QColor(0, 255, 0));
		ColourKey chroma;
		chroma.mode = ColourKey::Mode::Chroma;
		engine->setColourKey(green, chroma);
		const int greenAlpha = centre(green).alpha();
		Input *copy = engine->cloneInput(green);
		const bool cloned = copy && copy->colourKey.mode == ColourKey::Mode::Chroma && centre(copy).alpha() == 0;
		check(QStringLiteral("cor: chroma key verde (e o clone leva junto)"), greenAlpha == 0 && cloned,
		      QStringLiteral("alpha %1, clone keyed %2").arg(greenAlpha).arg(cloned));

		Input *white = engine->addColourInput(QColor(255, 255, 255));
		ColourKey luma;
		luma.mode = ColourKey::Mode::Luma;
		luma.lumaMax = 0.5;
		engine->setColourKey(white, luma);
		const int whiteAlpha = centre(white).alpha();
		check(QStringLiteral("cor: luma key tira o branco"), whiteAlpha == 0, QStringLiteral("alpha %1").arg(whiteAlpha));

		Input *red = engine->addColourInput(QColor(220, 30, 30));
		ColourAdjust grey;
		grey.saturation = -1.0;
		engine->setColourAdjust(red, grey);
		const QColor g = centre(red);
		check(QStringLiteral("cor: saturacao -1 deixa cinza"),
		      g.red() > 40 && std::abs(g.red() - g.green()) < 12 && std::abs(g.green() - g.blue()) < 12,
		      QStringLiteral("rgb %1,%2,%3").arg(g.red()).arg(g.green()).arg(g.blue()));

		Input *orange = engine->addColourInput(QColor(210, 150, 90));
		ColourAdjust balanced;
		const bool found = engine->autoWhiteBalance(orange, &balanced);
		if (found)
			engine->setColourAdjust(orange, balanced);
		const QColor o = centre(orange);
		const int spread = std::max({o.red(), o.green(), o.blue()}) - std::min({o.red(), o.green(), o.blue()});
		check(QStringLiteral("cor: auto white balance neutraliza"), found && spread < 30 && o.green() > 80,
		      QStringLiteral("rgb %1,%2,%3 (was 210,150,90)").arg(o.red()).arg(o.green()).arg(o.blue()));
		// Eyedropper and key background: any colour can be the key (here a teal), the background
		// input shows under the keyed picture and a layer stays on top; a Clone keeps the background.
		Input *teal = engine->addColourInput(QColor(40, 160, 200));
		Input *under = engine->addColourInput(QColor(220, 20, 20));
		Input *over = engine->addColourInput(QColor(20, 20, 220));
		QColor sampled;
		const bool got = engine->sampleColour(teal, QPointF(0.3, 0.7), &sampled);
		ColourKey picked; // as the eyedropper does: the colour as clicked
		picked.mode = ColourKey::Mode::Chroma;
		picked.keyType = QStringLiteral("custom");
		picked.colour = sampled;
		engine->setColourKey(teal, picked);
		const int keyedAlpha = centre(teal).alpha();
		const bool near = got && std::abs(sampled.red() - 40) < 6 && std::abs(sampled.green() - 160) < 6 &&
				  std::abs(sampled.blue() - 200) < 6;
		// ...and what is not that colour stays (a grey suit, a white shirt).
		Input *greyIn = engine->addColourInput(QColor(110, 110, 115));
		engine->setColourKey(greyIn, picked);
		const int greyAlpha = centre(greyIn).alpha();
		engine->removeInput(greyIn);
		check(QStringLiteral("cor: conta-gotas pega qualquer cor e tira"), near && keyedAlpha == 0 && greyAlpha == 255,
		      QStringLiteral("sampled %1, keyed alpha %2, grey stays %3").arg(sampled.name()).arg(keyedAlpha).arg(greyAlpha));
		// An uneven screen (obsMix's own chroma key, docs/18): picked on a mid green, its shadow and
		// its hotspot go too, while skin, a dark suit and a white shirt stay (preset 1, the default).
		{
			ColourKey screen;
			screen.mode = ColourKey::Mode::Chroma;
			screen.keyType = QStringLiteral("custom");
			screen.colour = QColor(41, 150, 44);
			QStringList seen;
			bool unevenOk = true;
			const struct {
				QColor colour;
				bool keyed;
			} cases[] = {{QColor(41, 150, 44), true},   {QColor(30, 110, 32), true},	 {QColor(120, 250, 110), true},
				     {QColor(60, 150, 30), true},   {QColor(220, 170, 140), false}, {QColor(25, 30, 45), false},
				     {QColor(235, 238, 240), false}};
			for (const auto &c : cases) {
				Input *patch = engine->addColourInput(c.colour);
				engine->setColourKey(patch, screen);
				const int a = centre(patch).alpha();
				engine->removeInput(patch);
				unevenOk = unevenOk && (c.keyed ? a < 20 : a > 235);
				seen << QStringLiteral("%1:%2").arg(c.colour.name()).arg(a);
			}
			check(QStringLiteral("cor: chroma com fundo irregular (sombra, brilho, tom) sai, pele/terno/camisa ficam"), unevenOk,
			      seen.join(QLatin1Char(' ')));
		}
		engine->setKeyBackground(teal, under, nullptr);
		engine->setLayerInput(teal, 1, over);
		Placement small;
		small.zoom = 0.5;
		engine->setPlacement(teal, 1, small);
		const QImage composed = engine->snapshot(teal->sceneSource(), w, h);
		const QString order = QString(QChar(colourAt(composed, 100, 100))) + colourAt(composed, int(w / 2), int(h / 2));
		Input *tealCopy = engine->cloneInput(teal);
		const bool copied = tealCopy && engine->layerInput(tealCopy, Input::KeyBackground) == under;
		check(QStringLiteral("cor: fundo do chroma por baixo, layer por cima"), order == QLatin1String("RB") && copied,
		      QStringLiteral("corner/centre %1 (want RB), clone keeps background %2").arg(order).arg(copied));
		for (Input *in : {green, copy, white, red, orange, tealCopy, teal, under, over})
			engine->removeInput(in);
	});
	// 9d2. Desktop capture (docs/29): a screen input gets the screen's picture (only its size is
	// read: nothing of the screen is kept); External with nowhere to send says so.
	add(0, [this] {
		// Wayland: the capture needs the operator to pick a screen in the system's window.
		const auto targets = Engine::desktopPortal() ? QList<QPair<QString, QString>>() : Engine::desktopTargets(false);
		const QString id = targets.isEmpty() ? QString() : targets.first().first;
		desktopInput = id.isEmpty() ? nullptr : engine->addDesktopInput(false, id, QStringLiteral("selftest screen"), true, false);
		ExternalSettings saved = engine->externalSettings(), none;
		none.virtualCam = false;
		engine->setExternalSettings(none);
		QString error;
		const bool started = engine->startExternal(&error);
		engine->setExternalSettings(saved);
		check(QStringLiteral("External sem destino nao liga e avisa"), !started && !engine->externalActive() && !error.isEmpty(), error);
	});
	add(2500, [this] {
		const uint32_t w = desktopInput ? obs_source_get_width(desktopInput->source) : 0;
		const uint32_t h = desktopInput ? obs_source_get_height(desktopInput->source) : 0;
		if (Engine::desktopPortal())
			report << QStringLiteral("SKIP  captura de tela  (Wayland: the screen is chosen in the system's window)");
		else
			check(QStringLiteral("captura de tela: o monitor chega como entrada"), w > 0 && h > 0, QStringLiteral("%1x%2").arg(w).arg(h));
		if (desktopInput)
			engine->removeInput(desktopInput);
		desktopInput = nullptr;
	});
	// 9d3. A device that is not connected (docs/09): an audio input on a device id that does not
	// exist is marked OFFLINE by the device check (every 3 s).
	add(0, [this] {
		offlineInput = engine->addAudioInput(AudioInputKind::Device, QStringLiteral("{0.0.1.00000000}.{obsmix-selftest-missing}"),
						     QStringLiteral("selftest missing mic"), AudioEngine::ChannelMode::Stereo, false);
	});
	add(7000, [this] {
		const bool missing = offlineInput && offlineInput->deviceMissing;
		check(QStringLiteral("dispositivo desconectado aparece OFFLINE"), missing,
		      offlineInput ? QStringLiteral("deviceMissing %1").arg(missing) : QStringLiteral("no input"));
		if (offlineInput)
			engine->removeInput(offlineInput);
		offlineInput = nullptr;
	});
	// 9e. An input used as a layer shows itself as composed (its own layers too): a red picture
	// inside a Blank, that Blank inside a blue input; a loop (the Blank showing the blue input that
	// shows it) is refused, also through a disabled layer.
	add(0, [this] {
		const uint32_t w = engine->baseWidth(), h = engine->baseHeight();
		Input *red = engine->addColourInput(QColor(220, 20, 20));
		Input *blank = engine->addBlankInput();
		Input *blue = engine->addColourInput(QColor(20, 20, 220));
		engine->setLayerInput(blank, 1, red);
		Placement half;
		half.zoom = 0.5;
		engine->setPlacement(blank, 1, half);
		const bool nested = engine->setLayerInput(blue, 1, blank);
		const QImage img = engine->snapshot(blue->sceneSource(), w, h);
		const QString got = QString(QChar(colourAt(img, int(w / 2), int(h / 2)))) + colourAt(img, 60, 60);
		engine->setLayerEnabled(blank, 1, false);
		const bool loopRefused = !engine->setLayerInput(blank, 2, blue) && !engine->setLayerInput(red, 1, blue);
		check(QStringLiteral("camadas: entrada com layers dentro de outra"), nested && got == QLatin1String("RB") && loopRefused,
		      QStringLiteral("centre/corner %1 (want RB), loop refused %2").arg(got).arg(loopRefused));
		for (Input *in : {blue, blank, red})
			engine->removeInput(in);
	});
	// 9f. Trapezoid (Perspective X): a full blue layer with the right side bigger over red: the top
	// left corner shows the red (the left side got shorter), the top right and the centre are blue.
	add(0, [this] {
		const uint32_t w = engine->baseWidth(), h = engine->baseHeight();
		Input *red = engine->addColourInput(QColor(220, 20, 20));
		Input *blue = engine->addColourInput(QColor(20, 20, 220));
		engine->setLayerInput(red, 1, blue);
		Placement turned;
		turned.perspectiveX = 0.5;
		engine->setPlacement(red, 1, turned);
		const QImage img = engine->snapshot(red->sceneSource(), w, h);
		const QString got = QString(QChar(colourAt(img, 20, 100))) + colourAt(img, int(w) - 20, 100) +
				    colourAt(img, int(w / 2), int(h / 2));
		check(QStringLiteral("camadas: trapezio (perspectiva)"), got == QLatin1String("RBB"),
		      QStringLiteral("top-left/top-right/centre %1 (want RBB)").arg(got));
		engine->removeInput(red);
		engine->removeInput(blue);
	});
	// 10a. Border on some sides, inside and outside: a blue picture at zoom 0.5 in the middle of a
	// red one (x 480..1440, y 270..810). Outside, top and bottom only, 40 px green: green above and
	// below, red at the sides, and the picture keeps its size. Then inside, left only.
	add(0, [this] {
		frameBase = engine->addColourInput(QColor(220, 20, 20));
		frameTop = engine->addColourInput(QColor(20, 20, 220));
		if (!frameBase || !frameTop || !engine->setLayerInput(frameBase, 1, frameTop))
			return;
		Placement p;
		p.zoom = 0.5;
		p.border = true;
		p.thickness = 40;
		p.borderColour = QColor(20, 220, 20);
		p.borderOutside = true;
		p.borderLeft = p.borderRight = false;
		engine->setPlacement(frameBase, 1, p);
	});
	add(300, [this] {
		if (!frameBase)
			return;
		const QImage out = renderSource(frameBase->sceneSource(), engine->baseWidth(), engine->baseHeight());
		// above, below, centre, just inside the left edge, left of it, just inside the top edge
		const QString got = QString(QChar(colourAt(out, 960, 250))) + colourAt(out, 960, 830) + colourAt(out, 960, 540) +
				    colourAt(out, 486, 540) + colourAt(out, 470, 540) + colourAt(out, 960, 276);
		check(QStringLiteral("borda: externa so em cima e embaixo"), got == QLatin1String("GGBBRB"),
		      QStringLiteral("pixels %1 (want GGBBRB)").arg(got));
		Placement p = engine->placement(frameBase, 1);
		p.borderOutside = false;
		p.borderTop = p.borderBottom = false;
		p.borderLeft = true;
		engine->setPlacement(frameBase, 1, p);
		const QImage in = renderSource(frameBase->sceneSource(), engine->baseWidth(), engine->baseHeight());
		// inside the left band, right of it, top edge (no border), right edge, outside on the left
		const QString got2 = QString(QChar(colourAt(in, 500, 540))) + colourAt(in, 560, 540) + colourAt(in, 960, 276) +
				     colourAt(in, 1434, 540) + colourAt(in, 470, 540);
		check(QStringLiteral("borda: interna so na esquerda"), got2 == QLatin1String("GBBBR"),
		      QStringLiteral("pixels %1 (want GBBBR)").arg(got2));
		engine->removeInput(frameBase);
		engine->removeInput(frameTop);
		frameBase = frameTop = nullptr;
	});
	// 10b. Assets (docs/17): a PNG with transparency and a video used on layers of a Blank without
	// being inputs. The PNG keeps its alpha; the video plays while the Blank is on Output, pauses
	// and rewinds when it leaves; the project saves them; removing one empties its layer.
	add(0, [this, video1] {
		QImage png(400, 200, QImage::Format_ARGB32);
		png.fill(Qt::transparent);
		for (int y = 0; y < 200; y++)
			for (int x = 0; x < 200; x++)
				png.setPixelColor(x, y, QColor(20, 20, 220)); // left half blue, right half transparent
		assetPng = QDir::temp().filePath(QStringLiteral("obsmix-selftest-asset.png"));
		png.save(assetPng);
		const size_t inputsBefore = engine->inputs().size();
		assetImage = engine->addAsset(assetPng);
		assetVideo = engine->addAsset(video1);
		assetBlank = engine->addBlankInput();
		if (!assetImage || !assetVideo || !assetBlank)
			return;
		engine->setLayerAsset(assetBlank, Input::layerSlot(0), assetImage);
		engine->setLayerAsset(assetBlank, Input::layerSlot(1), assetVideo);
		Placement corner; // the video small in the bottom-right corner
		corner.zoom = 0.25;
		corner.panX = 0.75;
		corner.panY = -0.75;
		engine->setPlacement(assetBlank, Input::layerSlot(1), corner);
		check(QStringLiteral("assets: nao viram entradas"), engine->inputs().size() == inputsBefore + 1,
		      QStringLiteral("%1 inputs before, %2 after (only the Blank)").arg(inputsBefore).arg(engine->inputs().size()));
		engine->cutDirect(assetBlank);
	});
	add(2000, [this] {
		if (!assetBlank)
			return;
		const QImage img = renderSource(assetBlank->sceneSource(), engine->baseWidth(), engine->baseHeight());
		const int rightAlpha = img.isNull() ? -1 : img.pixelColor(1300, 300).alpha();
		const char left = colourAt(img, 480, 540);
		check(QStringLiteral("assets: imagem com transparencia na layer"), left == 'B' && rightAlpha == 0,
		      QStringLiteral("left %1, right alpha %2").arg(QChar(left)).arg(rightAlpha));
		const int st = int(obs_source_media_get_state(assetVideo->source));
		const int64_t t = obs_source_media_get_time(assetVideo->source);
		check(QStringLiteral("assets: video toca no ar"), st == OBS_MEDIA_STATE_PLAYING && t > 300,
		      QStringLiteral("state %1, time %2 ms").arg(st).arg(t));
		// Near its end: it must come back to the start and keep playing (loop).
		const int64_t duration = obs_source_media_get_duration(assetVideo->source);
		if (duration > 2000)
			obs_source_media_set_time(assetVideo->source, duration - 700);
	});
	add(1800, [this] {
		if (!assetBlank)
			return;
		const int st = int(obs_source_media_get_state(assetVideo->source));
		const int64_t t = obs_source_media_get_time(assetVideo->source);
		check(QStringLiteral("assets: video em loop no ar"), st == OBS_MEDIA_STATE_PLAYING && t < 1600,
		      QStringLiteral("state %1, time %2 ms after the end").arg(st).arg(t));
		assetOff = engine->addColourInput(QColor(0, 0, 0));
		engine->cutDirect(assetOff); // the Blank leaves the Output
	});
	add(1000, [this] {
		if (!assetBlank)
			return;
		const int st = int(obs_source_media_get_state(assetVideo->source));
		const int64_t t = obs_source_media_get_time(assetVideo->source);
		check(QStringLiteral("assets: fora do ar pausa e volta ao inicio"), st == OBS_MEDIA_STATE_PAUSED && t < 200,
		      QStringLiteral("state %1, time %2 ms").arg(st).arg(t));
		const QJsonObject project = engine->projectJson();
		bool saved = project["assets"].toArray().size() == 2;
		bool layerSaved = false;
		for (const QJsonValue &in : project["inputs"].toArray())
			for (const QJsonValue &l : in.toObject()["layers"].toArray())
				if (l.toObject()["asset"].toInt() == engine->assetNumber(assetVideo))
					layerSaved = true;
		engine->removeAsset(assetImage);
		const bool emptied = !engine->layerAsset(assetBlank, Input::layerSlot(0)) &&
				     engine->layerAsset(assetBlank, Input::layerSlot(1)) == assetVideo;
		check(QStringLiteral("assets: projeto guarda e remover tira da layer"), saved && layerSaved && emptied,
		      QStringLiteral("assets saved %1, layer saved %2, removed %3").arg(saved).arg(layerSaved).arg(emptied));
		// Folders (bins) and renaming: saved with the project; removing a folder removes what is in it.
		AssetFolder *bin = engine->addAssetFolder(QStringLiteral("Bin"));
		AssetFolder *sub = engine->addAssetFolder(QStringLiteral("Sub"), bin->id);
		engine->moveAsset(assetVideo, sub->id);
		engine->renameAsset(assetVideo, QStringLiteral("Clip"));
		const QJsonObject withFolders = engine->projectJson();
		const QJsonArray folders = withFolders["assetFolders"].toArray();
		const QJsonObject saved0 = withFolders["assets"].toArray().first().toObject();
		const bool foldersSaved = folders.size() == 2 && folders[1].toObject()["parent"].toInt() == 1 &&
					  saved0["folder"].toInt() == 2 && saved0["name"].toString() == QLatin1String("Clip");
		const QString label = engine->assetLabel(assetVideo);
		engine->removeAssetFolder(bin);
		const bool folderRemoved = engine->assets().empty() && engine->assetFolders().empty() &&
					   !engine->layerAsset(assetBlank, Input::layerSlot(1));
		check(QStringLiteral("assets: pastas, renomear e remover pasta"),
		      foldersSaved && label == QLatin1String("Bin / Sub / Clip") && folderRemoved,
		      QStringLiteral("saved %1, label \"%2\", removed %3").arg(foldersSaved).arg(label).arg(folderRemoved));
		engine->removeInput(assetBlank);
		engine->removeInput(assetOff);
		assetBlank = assetOff = nullptr;
		assetImage = assetVideo = nullptr;
		QFile::remove(assetPng);
	});
	// 11. NDI: a test sender in this process is found on the network, received as an input and put
	// on air (video + audio, no lost frames), and with uneven arrival every frame reaches the
	// Output once (none shown twice or skipped). Skipped when the NDI runtime is not installed.
	add(0, [this] {
		QString error;
		if (!Ndi::available(&error)) {
			report << QStringLiteral("SKIP  NDI  (%1)").arg(error);
			return;
		}
		Ndi::startDiscovery();
		// Frames leave up to 20 ms late (a busy sender / network): the picture must still be smooth.
		// Audio timecodes off by up to 60 ms either way (like the user's CAMERA 1): libobs's audio
		// buffering must not grow (it delays every sound in obsMix and never comes back down).
		Ndi::startTestSender(QStringLiteral("obsMix selftest"), 20, 60);
	});
	add(6000, [this] {
		if (!Ndi::available())
			return;
		QString found;
		for (const QString &s : Ndi::sources())
			if (s.contains(QStringLiteral("obsMix selftest")))
				found = s;
		check(QStringLiteral("NDI: fonte encontrada na rede"), !found.isEmpty(),
		      QStringLiteral("%1 source(s): %2").arg(Ndi::sources().size()).arg(Ndi::sources().join(QStringLiteral(", "))));
		if (found.isEmpty())
			return;
		OBSDataAutoRelease st = obs_data_create();
		obs_data_set_string(st, "ndi_name", found.toUtf8().constData());
		ndiInput = engine->addInput(InputType::NDI, QStringLiteral("selftest NDI"), st);
		engine->cutDirect(ndiInput);
	});
	// Connecting takes a moment; then measure the frame rate over 3 s on air.
	add(0, [this] {
		if (!ndiInput)
			return;
		ndiClock.start();
		waitForNdi();
	});
	add(0, [] {}); // placeholder, replaced by waitForNdi's own timing
	addAudioBufferChecks(); // last: they leave the buffering large
	add(0, [this] { finish(); });

	blog(LOG_INFO, "[selftest] start: %s | %s | %s", video1.toUtf8().constData(), video2.toUtf8().constData(),
	     photo.toUtf8().constData());
	next();
}

void SelfTest::waitForNdi()
{
	// Runs before the next step: holds the sequence until the first frame (max 10 s), then measures.
	if (!ndiInput)
		return;
	if (Ndi::videoFrames(ndiInput->source) == 0 && ndiClock.elapsed() < 10000) {
		current--; // run this step again
		steps[current].delayMs = 100;
		steps[current].run = [this] { waitForNdi(); };
		return;
	}
	const qint64 connectMs = ndiClock.elapsed();
	// Let the first frames settle, then measure for 5 s on air.
	steps[current].delayMs = 1000;
	steps[current].run = [this, connectMs] {
		current--;
		const quint64 v0 = Ndi::videoFrames(ndiInput->source), a0 = Ndi::audioFrames(ndiInput->source);
		const uint32_t lag0 = engine->frameStats().renderLagged;
		Ndi::startOutputWatch();
		steps[current].delayMs = 5000;
		steps[current].run = [this, connectMs, v0, a0, lag0] {
			const Ndi::OutputSmoothness out = Ndi::stopOutputWatch();
			const double fps = double(Ndi::videoFrames(ndiInput->source) - v0) / 5.0;
			const quint64 audio = Ndi::audioFrames(ndiInput->source) - a0;
			const uint32_t lagged = engine->frameStats().renderLagged - lag0;
			check(QStringLiteral("NDI: recebe vídeo e áudio no ar"),
			      connectMs < 10000 && fps > 25.0 && audio > 50 && obs_source_get_width(ndiInput->source) == 1280 &&
				      lagged == 0,
			      QStringLiteral("connected in %1 ms, %2 fps, %3 audio frames in 5 s, %4x%5, %6 frames lost")
				      .arg(connectMs)
				      .arg(fps, 0, 'f', 1)
				      .arg(audio)
				      .arg(obs_source_get_width(ndiInput->source))
				      .arg(obs_source_get_height(ndiInput->source))
				      .arg(lagged));
			check(QStringLiteral("NDI: fluido com rede irregular"),
			      out.frames >= 140 && out.unreadable == 0 && out.repeats == 0 && out.skips == 0,
			      QStringLiteral("frames sent up to 20 ms late; Output: %1 frames, %2 shown twice, %3 skipped, "
					     "latency %4 ms")
				      .arg(out.frames)
				      .arg(out.repeats)
				      .arg(out.skips)
				      .arg(out.latencyMs, 0, 'f', 0));
			const uint64_t buffering = engine->audio()->bufferingNs() / 1000000ULL;
			check(QStringLiteral("NDI: timecode de áudio irregular não aumenta o buffer de áudio"), buffering < 150,
			      QStringLiteral("audio timecodes off by up to 60 ms; libobs audio buffering %1 ms").arg(buffering));
			Ndi::stopTestSender();
		};
	};
}

void SelfTest::next()
{
	if (current >= steps.size())
		return;
	const Step &step = steps[current];
	QTimer::singleShot(step.delayMs, this, [this] {
		std::function<void()> run = steps[current].run;
		current++;
		run();
		next();
	});
}

void SelfTest::finish()
{
	steps.clear();
	const QString summary = failures ? QStringLiteral("SELFTEST FAILED: %1 check(s)").arg(failures)
					 : QStringLiteral("SELFTEST PASSED (%1 checks)").arg(report.size());
	report << summary;
	blog(LOG_INFO, "[selftest] %s", summary.toUtf8().constData());

	const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
	QDir().mkpath(dir);
	QFile out(dir + QStringLiteral("/selftest.txt"));
	if (out.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
		out.write((report.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
	std::fputs(qPrintable(report.join(QLatin1Char('\n')) + QLatin1Char('\n')), stdout);
	std::fflush(stdout);
	QCoreApplication::exit(failures ? 1 : 0);
}
