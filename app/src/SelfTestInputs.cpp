// --selftest: per-input transition options (Input Settings > General): Automatically Play /
// Restart / Pause with Transition.

#include "SelfTest.hpp"

#include "Engine.hpp"

#include <QFileInfo>

void SelfTest::addTransitionOptionChecks()
{
	const QString file = files.value(0);
	add(0, [this, file] {
		OBSDataAutoRelease st = obs_data_create();
		obs_data_set_string(st, "local_file", file.toUtf8().constData());
		obs_data_set_bool(st, "restart_on_activate", false);
		obs_data_set_bool(st, "close_when_inactive", false);
		optionVideo = engine->addInput(InputType::Video, QStringLiteral("selftest auto options"), st);
		optionOther = engine->addColourInput(QColor(30, 30, 200), QStringLiteral("selftest auto other"));
	});
	// 1. Play off: on air, it stays paused.
	add(1500, [this] {
		if (!optionVideo)
			return;
		engine->setTransitionOption(optionVideo, &Input::autoPlay, false);
		engine->cutDirect(optionVideo);
	});
	add(1000, [this] {
		check(QStringLiteral("auto play desligado: vai ao ar parado"), optionVideo && state(optionVideo) == OBS_MEDIA_STATE_PAUSED,
		      QStringLiteral("state %1").arg(state(optionVideo)));
		if (!optionVideo)
			return;
		// 2. Play and Restart on: back on air it starts again from the start.
		engine->setTransitionOption(optionVideo, &Input::autoPlay, true);
		engine->setTransitionOption(optionVideo, &Input::autoRestart, true);
		engine->cutDirect(optionOther);
		obs_source_media_set_time(optionVideo->source, 15000);
	});
	add(1000, [this] {
		if (optionVideo)
			engine->cutDirect(optionVideo);
	});
	add(1200, [this] {
		const qint64 t = time(optionVideo);
		check(QStringLiteral("auto restart: volta ao ar do inicio, tocando"),
		      optionVideo && state(optionVideo) == OBS_MEDIA_STATE_PLAYING && t < 3000,
		      QStringLiteral("state %1, at %2 ms (was 15000)").arg(state(optionVideo)).arg(t));
		if (!optionVideo)
			return;
		// 3. Pause off: off air it keeps playing.
		engine->setTransitionOption(optionVideo, &Input::autoRestart, false);
		engine->setTransitionOption(optionVideo, &Input::autoPause, false);
		engine->cutDirect(optionOther);
	});
	add(1200, [this] {
		const bool playing = optionVideo && state(optionVideo) == OBS_MEDIA_STATE_PLAYING;
		bool kept = false;
		if (optionVideo) {
			Input *copy = engine->inputFromJson(engine->inputJson(optionVideo), nullptr);
			kept = copy && copy->autoPlay && !copy->autoRestart && !copy->autoPause;
			if (copy)
				engine->removeInput(copy);
		}
		check(QStringLiteral("auto pause desligado: fora do ar continua tocando; salvo no projeto"), playing && kept,
		      QStringLiteral("state %1, project %2").arg(state(optionVideo)).arg(kept));
		if (optionVideo)
			engine->removeInput(optionVideo);
		if (optionOther)
			engine->removeInput(optionOther);
		optionVideo = optionOther = nullptr;
	});
	// A sound file comes in as an Audio input (the media player, marked as audio), also after the
	// project is saved and opened; what a dropped folder's List takes.
	add(0, [this] {
		// A system sound: Windows, or one of the usual Linux ones (alsa-utils, speech-dispatcher).
		QString wav;
		for (const QString &file : {QStringLiteral("C:/Windows/Media/Alarm01.wav"), QStringLiteral("/usr/share/sounds/alsa/Front_Center.wav"),
					    QStringLiteral("/usr/share/sounds/speech-dispatcher/test.wav")})
			if (wav.isEmpty() && QFileInfo::exists(file))
				wav = file;
		if (wav.isEmpty()) {
			blog(LOG_INFO, "[selftest] audio file check skipped (no system .wav)");
			return;
		}
		Input *in = engine->addFileInput(wav);
		Input *copy = in ? engine->inputFromJson(engine->inputJson(in), nullptr) : nullptr;
		const bool kinds = Engine::isAudioFile(QStringLiteral("a.MP3")) && !Engine::isAudioFile(QStringLiteral("a.mp4")) &&
				   Engine::isListFile(QStringLiteral("a.jpg")) && Engine::isListFile(QStringLiteral("a.wav")) &&
				   Engine::isListFile(QStringLiteral("a.mov")) && !Engine::isListFile(QStringLiteral("a.gtzip")) &&
				   !Engine::isListFile(QStringLiteral("a.txt"));
		check(QStringLiteral("arquivo de audio entra como Audio (e volta do projeto); tipos da pasta solta"),
		      in && in->type == InputType::Video && in->audioFile && copy && copy->audioFile && kinds,
		      QStringLiteral("input %1, audio %2, after the project %3, file kinds %4")
			      .arg(in != nullptr)
			      .arg(in && in->audioFile)
			      .arg(copy && copy->audioFile)
			      .arg(kinds));
		if (copy)
			engine->removeInput(copy);
		if (in)
			engine->removeInput(in);
	});
}
