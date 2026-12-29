// The project ("Preset"): inputs with their settings, List items, marks, audio mixer
// channels, Preview/Output and transitions, as JSON. Saved by ProjectStore; docs/11.
#include "Engine.hpp"
#include "DataSource.hpp"

#include <QFileInfo>
#include <QJsonArray>

#include <algorithm>
#include <QJsonDocument>
#include <QTimer>

namespace {

const char *typeName(InputType type)
{
	switch (type) {
	case InputType::Camera:
		return "camera";
	case InputType::Video:
		return "video";
	case InputType::Image:
		return "image";
	case InputType::Colour:
		return "colour";
	case InputType::Browser:
		return "browser";
	case InputType::List:
		return "list";
	case InputType::NDI:
		return "ndi";
	case InputType::Title:
		return "title";
	case InputType::Photos:
		return "photos";
	case InputType::Stream:
		return "stream";
	case InputType::OMT:
		return "omt";
	case InputType::AudioInput:
		return "audioInput";
	case InputType::Call:
		return "call";
	case InputType::Ptz:
		return "ptz";
	case InputType::Rtsp:
		return "rtsp";
	case InputType::Screen:
		return "screen";
	case InputType::Window:
		return "window";
	case InputType::Raffle:
		return "raffle";
	case InputType::Slides:
		return "slides";
	case InputType::Output:
		return "output";
	}
	return "colour";
}

bool typeFromName(const QString &name, InputType *type)
{
	static const InputType all[] = {InputType::Camera, InputType::Video, InputType::Image, InputType::Colour,
					InputType::Browser, InputType::List,  InputType::NDI,    InputType::Title,
					InputType::Photos, InputType::Stream, InputType::OMT, InputType::AudioInput,
					InputType::Call, InputType::Ptz, InputType::Rtsp, InputType::Screen, InputType::Window,
					InputType::Raffle, InputType::Slides, InputType::Output};
	for (InputType t : all)
		if (name == QLatin1String(typeName(t))) {
			*type = t;
			return true;
		}
	return false;
}

QJsonObject sourceSettings(obs_source_t *source)
{
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	const char *json = obs_data_get_json(settings);
	return json ? QJsonDocument::fromJson(QByteArray(json)).object() : QJsonObject();
}

QJsonObject audioJson(const AudioEngine *audio, obs_source_t *s)
{
	QJsonObject a;
	a["routing"] = qint64(audio->routing(s));
	a["on"] = audio->isOn(s);
	a["follow"] = audio->follow(s);
	a["mode"] = int(audio->channelMode(s));
	if (audio->muteInHeadphones(s))
		a["muteInHeadphones"] = true;
	a["fader"] = double(audio->fader(s));
	a["gainDb"] = double(audio->gainDb(s));
	a["pad"] = audio->pad(s);
	a["delayMs"] = audio->delayMs(s);
	a["visible"] = audio->visibleInMixer(s);
	const AudioEngine::Dsp dsp = audio->dsp(s);
	QJsonArray eq;
	for (float db : dsp.eqDb)
		eq.append(double(db));
	a["eqOn"] = dsp.eqOn;
	a["eqDb"] = eq;
	a["compressorOn"] = dsp.compressorOn;
	a["compressorRatio"] = double(dsp.compressorRatio);
	a["compressorThresholdDb"] = double(dsp.compressorThresholdDb);
	a["gateOn"] = dsp.gateOn;
	a["gateThresholdDb"] = double(dsp.gateThresholdDb);
	return a;
}

void applyAudio(AudioEngine *audio, obs_source_t *s, const QJsonObject &a)
{
	if (a.isEmpty())
		return;
	audio->setRouting(s, uint32_t(a["routing"].toInteger(AudioEngine::MasterBit)));
	audio->setFollow(s, a["follow"].toBool(true));
	audio->setOn(s, a["on"].toBool(true));
	audio->setChannelMode(s, AudioEngine::ChannelMode(qBound(0, a["mode"].toInt(), 3)));
	audio->setMuteInHeadphones(s, a["muteInHeadphones"].toBool());
	audio->setFader(s, float(a["fader"].toDouble(1.0)));
	audio->setGainDb(s, float(a["gainDb"].toDouble(0.0)));
	audio->setPad(s, a["pad"].toBool());
	audio->setDelayMs(s, a["delayMs"].toInt());
	audio->setVisibleInMixer(s, a["visible"].toBool(true));
	AudioEngine::Dsp dsp;
	dsp.eqOn = a["eqOn"].toBool();
	const QJsonArray eq = a["eqDb"].toArray();
	for (int i = 0; i < Equalizer::BandCount && i < eq.size(); i++)
		dsp.eqDb[size_t(i)] = float(eq[i].toDouble());
	dsp.compressorOn = a["compressorOn"].toBool();
	dsp.compressorRatio = float(a["compressorRatio"].toDouble(dsp.compressorRatio));
	dsp.compressorThresholdDb = float(a["compressorThresholdDb"].toDouble(dsp.compressorThresholdDb));
	dsp.gateOn = a["gateOn"].toBool();
	dsp.gateThresholdDb = float(a["gateThresholdDb"].toDouble(dsp.gateThresholdDb));
	audio->setDsp(s, dsp);
}

// The file an input needs (nothing for cameras, colours, NDI...).
QString inputFile(InputType type, const QJsonObject &settings)
{
	if (type == InputType::Video)
		return settings["local_file"].toString();
	if (type == InputType::Image || type == InputType::Title)
		return settings["file"].toString();
	if (type == InputType::Browser && settings["is_local_file"].toBool())
		return settings["local_file"].toString();
	return {};
}

} // namespace

QJsonObject Engine::inputJson(const Input *in) const
{
	QJsonObject o;
	o["type"] = typeName(in->type);
	o["name"] = in->name;
	o["customName"] = in->customName;
	o["key"] = in->key;
	o["category"] = in->category;
	if (in->hidden)
		o["hidden"] = true;
	if (in->minimized)
		o["minimized"] = true;
	if (in->audioMinimized)
		o["audioMinimized"] = true;
	if (in->caption)
		o["caption"] = true;
	if (in->backColour.isValid())
		o["background"] = in->backColour.name();
	if (!in->triggers.isEmpty()) {
		QJsonArray list;
		for (const InputTrigger &t : in->triggers) {
			QJsonObject j{{"event", t.event}, {"function", t.function}};
			if (!t.input.isEmpty())
				j["input"] = t.input;
			if (!t.value.isEmpty())
				j["value"] = t.value;
			if (t.delayMs > 0)
				j["delay"] = t.delayMs;
			list.append(j);
		}
		o["triggers"] = list;
	}
	o["loop"] = in->looping;
	if (in->speed != 100)
		o["speed"] = in->speed;
	if (in->hasTransport()) {
		o["autoPlay"] = in->autoPlay;
		o["autoRestart"] = in->autoRestart;
		o["autoPause"] = in->autoPause;
	}
	if (in->showSpeed)
		o["showSpeed"] = true;
	if (in->type == InputType::List) {
		QJsonArray items;
		for (const ListItem &item : in->list) {
			QJsonObject i;
			i["path"] = item.path;
			i["title"] = item.title;
			i["enabled"] = item.enabled;
			i["markIn"] = item.markIn;
			i["markOut"] = item.markOut;
			items.append(i);
		}
		o["items"] = items;
		o["index"] = in->listIndex;
		o["autoNext"] = in->listAutoNext;
		o["autoFirst"] = in->listAutoFirst;
		o["interlaced"] = in->listInterlaced;
		if (!in->listFolder.isEmpty()) {
			o["folder"] = in->listFolder;
			o["sync"] = in->listSync;
			QJsonArray seen;
			for (const QString &name : in->listSyncSeen)
				seen.append(name);
			o["syncSeen"] = seen;
		}
		o["imageSeconds"] = in->imageSeconds;
		if (in->listTransition != ListTransition::Cut)
			o["itemTransition"] = in->listTransition == ListTransition::Fade ? "Fade" : "Stinger";
		o["itemFadeMs"] = in->listFadeMs;
		if (!in->listStinger.path.isEmpty()) {
			o["itemStingerPath"] = in->listStinger.path;
			o["itemStingerPointMs"] = in->listStinger.pointMs;
			o["itemStingerValues"] = in->listStinger.toJson()["values"];
			o["itemStingerBindings"] = in->listStinger.toJson()["bindings"];
		}
		if (in->noAudio)
			o["noAudio"] = true; // added without a mixer channel
	} else if (in->photos) {
		if (in->type == InputType::Slides)
			o["deck"] = in->photos->deck; // its pages come back from the cache (or are drawn again)
		else
			o["folder"] = in->photos->folder;
		o["photos"] = in->photos->settings.toJson();
		if (in->photos->index < in->photos->files.size())
			o["photo"] = QFileInfo(in->photos->files[in->photos->index]).fileName(); // the one on screen
	} else {
		QJsonObject settings = sourceSettings(in->source);
		// Set again by the engine when the input is created / its marks are applied.
		settings.remove("start_paused");
		settings.remove("start_ms");
		settings.remove("speed_percent"); // "speed" (the input's)
		o["settings"] = settings;
		o["markIn"] = in->markIn;
		o["markOut"] = in->markOut;
	}
	o["audio"] = audioJson(audioEngine.get(), in->source);
	const QJsonObject position = in->placement.toJson();
	if (!position.isEmpty())
		o["position"] = position;
	if (!in->colourAdjust.isDefault())
		o["colourAdjust"] = in->colourAdjust.toJson();
	if (!in->colourKey.isDefault())
		o["colourKey"] = in->colourKey.toJson();
	const QJsonArray layers = layersJson(in);
	if (!layers.isEmpty())
		o["layers"] = layers; // other inputs by number: applied once all inputs exist
	return o;
}

QJsonObject Engine::projectJson() const
{
	QJsonArray inputs;
	for (const auto &owned : inputList)
		inputs.append(inputJson(owned.get()));

	QJsonArray transitionList;
	for (const TransitionSlot &s : transitionSlots) {
		QJsonObject slot{{"type", s.typeId}, {"durationMs", s.durationMs}};
		if (!s.stinger.path.isEmpty()) {
			slot["stingerPath"] = s.stinger.path;
			slot["stingerPointMs"] = s.stinger.pointMs;
			slot["stingerValues"] = s.stinger.toJson()["values"];
			slot["stingerBindings"] = s.stinger.toJson()["bindings"];
		}
		transitionList.append(slot);
	}

	QJsonObject project;
	project["version"] = 1;
	project["inputs"] = inputs;
	project["preview"] = previewInput ? numberOf(previewInput) : 0;
	project["program"] = programInput ? numberOf(programInput) : 0;
	project["transitions"] = transitionList;
	QJsonArray banks;
	for (const auto &bank : stingerBanks) {
		banks.append(bank.toJson());
	}
	project["stingers"] = banks;
	project["dataSources"] = sources->toJson();
	// The mixer's Master and buses (kept in the preset).
	QJsonArray buses;
	for (int b = 0; b < AudioEngine::BusCount; b++) {
		const AudioEngine::Bus bus = audioEngine->bus(b);
		buses.append(QJsonObject{{"fader", bus.fader}, {"muted", bus.muted}});
	}
	project["mixer"] = QJsonObject{{"masterFader", audioEngine->masterFader()},
				       {"masterMuted", audioEngine->masterMuted()},
				       {"buses", buses}};
	assetsToJson(project);
	return project;
}

Input *Engine::inputFromJson(const QJsonObject &o, QStringList *missingFiles)
{
	InputType type = InputType::Video; // set by typeFromName
	const QString name = o["name"].toString();
	if (!typeFromName(o["type"].toString(), &type) || name.isEmpty())
		return nullptr;

	// Left out in the Open Preset window.
	if (o["skip"].toBool())
		return nullptr;

	Input *in = nullptr;
	if (type == InputType::Slides) {
		// Like Photos: it always comes back; a deck that is gone leaves it empty (black).
		const QString deck = o["deck"].toString();
		if (!QFileInfo(deck).isFile() && missingFiles)
			*missingFiles << deck;
		in = addSlidesInput(deck, o.contains("photos") ? PhotoSettings::fromJson(o["photos"].toObject()) : slideDefaults());
		if (in) {
			in->name = name;
			in->looping = o["loop"].toBool(false);
			in->photos->startFile = o["photo"].toString();
		}
	} else if (type == InputType::Photos) {
		// Like a List: it always comes back; a folder that is gone leaves it empty (black).
		const QString folder = o["folder"].toString();
		if (!QFileInfo(folder).isDir() && missingFiles)
			*missingFiles << folder;
		in = addPhotosInput(folder, PhotoSettings::fromJson(o["photos"].toObject()));
		if (in) {
			in->name = name;
			in->looping = o["loop"].toBool(true);
			in->photos->startFile = o["photo"].toString();
		}
	} else if (type == InputType::List) {
		// A List always comes back, without the files that are gone (maybe empty): the operator adds
		// new ones in the List panel. The item that was current is kept if it is still there.
		std::vector<ListItem> items;
		int index = o["index"].toInt();
		int position = -1;
		int saved = 0; // position in the file
		for (const QJsonValue &iv : o["items"].toArray()) {
			const QJsonObject i = iv.toObject();
			ListItem item;
			item.path = i["path"].toString();
			item.title = i["title"].toString(QFileInfo(item.path).fileName());
			item.enabled = i["enabled"].toBool(true);
			item.markIn = i["markIn"].toInteger(-1);
			item.markOut = i["markOut"].toInteger(-1);
			const int here = saved++;
			if (item.path.isEmpty())
				continue;
			if (!QFileInfo(item.path).isFile()) {
				if (missingFiles)
					*missingFiles << item.path;
				continue; // gone: left out of the List
			}
			if (here == index)
				position = int(items.size());
			items.push_back(item);
		}
		in = addListInput(name, {}, !o["noAudio"].toBool()); // empty, then the items that are still there
		if (in) {
			in->listAutoNext = o["autoNext"].toBool(true);
			in->listAutoFirst = o["autoFirst"].toBool();
			in->listInterlaced = o["interlaced"].toBool();
			in->imageSeconds = qMax(1, o["imageSeconds"].toInt(10));
			in->looping = o["loop"].toBool();
			const QString change = o["itemTransition"].toString();
			StingerSettings stinger;
			stinger.path = o["itemStingerPath"].toString();
			stinger.pointMs = o["itemStingerPointMs"].toInt(500);
			stinger.values =
				StingerSettings::fromJson(QJsonObject{{"values", o["itemStingerValues"]}}).values;
			stinger.bindings =
				StingerSettings::fromJson(QJsonObject{{"bindings", o["itemStingerBindings"]}}).bindings;
			setListTransition(in,
					  change == QLatin1String("Fade")      ? ListTransition::Fade
					  : change == QLatin1String("Stinger") ? ListTransition::Stinger
									       : ListTransition::Cut,
					  o["itemFadeMs"].toInt(500), stinger);
			if (!items.empty() && std::any_of(items.begin(), items.end(), [](const ListItem &i) { return i.enabled; })) {
				setListItems(in, std::move(items));
				if (position > 0 && position < int(in->list.size()) && in->list[size_t(position)].enabled)
					listGoTo(in, position, false);
				else
					applyMediaMarks(in);
			} else if (!items.empty()) {
				setListItems(in, std::move(items)); // all off: kept off, the List shows nothing
			}
			// Folder sync: what arrived in the folder while obsMix was closed comes in on the first round.
			if (o.contains("folder")) {
				in->listFolder = o["folder"].toString();
				for (const QJsonValue &name : o["syncSeen"].toArray())
					in->listSyncSeen.insert(name.toString());
				setListSync(in, o["sync"].toBool(true));
			}
		}
	} else {
		const QJsonObject settingsJson = o["settings"].toObject();
		const QString file = inputFile(type, settingsJson);
		// Any other input whose file is gone is not opened (only a List comes back, empty).
		if (!file.isEmpty() && !QFileInfo(file).isFile()) {
			if (missingFiles)
				*missingFiles << file;
			return nullptr;
		}
		OBSDataAutoRelease settings =
			obs_data_create_from_json(QJsonDocument(settingsJson).toJson(QJsonDocument::Compact).constData());
		in = addInput(type, name, settings);
		if (in && type == InputType::Video) {
			in->looping = o["loop"].toBool();
			in->markIn = o["markIn"].toInteger(-1);
			in->markOut = o["markOut"].toInteger(-1);
			applyMediaMarks(in);
		}
	}
	if (in) {
		const QString originalFile = inputFile(type, o["settings"].toObject());
		const bool inferred = originalFile.isEmpty() || (name != QFileInfo(originalFile).fileName() &&
								 name != QFileInfo(originalFile).completeBaseName());
		in->customName = o["customName"].toBool(inferred);
		in->category = qBound(-1, o["category"].toInt(-1), 5);
		in->hidden = o["hidden"].toBool(false);
		// The saved key comes back (apps keep it), unless another input has it (a clone).
		const QString key = o["key"].toString();
		if (!key.isEmpty() && std::none_of(inputList.begin(), inputList.end(),
						   [&key](const auto &other) { return other->key == key; }))
			in->key = key;
		in->minimized = o["minimized"].toBool();
		in->audioMinimized = o["audioMinimized"].toBool();
		setCaption(in, o["caption"].toBool());
		setBackColour(in, QColor(o["background"].toString())); // not there = not valid = none
		in->triggers.clear();
		for (const QJsonValue &v : o["triggers"].toArray()) {
			const QJsonObject j = v.toObject();
			InputTrigger t;
			t.event = j["event"].toString();
			t.function = j["function"].toString();
			t.input = j["input"].toString();
			t.value = j["value"].toString();
			t.delayMs = std::clamp(j["delay"].toInt(), 0, 3600000);
			if (!t.event.isEmpty() && !t.function.isEmpty())
				in->triggers.push_back(t);
		}
		in->showSpeed = o["showSpeed"].toBool() && supportsSpeed(in);
		if (in->hasTransport()) {
			in->autoPlay = o["autoPlay"].toBool(in->autoPlay);
			in->autoRestart = o["autoRestart"].toBool(in->autoRestart);
			in->autoPause = o["autoPause"].toBool(in->autoPause);
		}
		if (supportsSpeed(in))
			setSpeed(in, o["speed"].toInt(100));
		applyAudio(audioEngine.get(), in->source, o["audio"].toObject());
		if (o.contains("position")) {
			in->placement = Placement::fromJson(o["position"].toObject());
			applyPlacement(in, 0);
		}
		if (o.contains("colourAdjust") || o.contains("colourKey")) {
			in->colourAdjust = ColourAdjust::fromJson(o["colourAdjust"].toObject());
			in->colourKey = ColourKey::fromJson(o["colourKey"].toObject());
			applyColour(in);
		}
	}
	return in;
}

void Engine::loadProject(const QJsonObject &project, QStringList *missingFiles)
{
	if (project.contains("dataSources")) // (Append keeps the current ones)
		sources->load(project["dataSources"].toArray()); // titles bound to them update as data arrives
	if (project.contains("mixer")) {
		const QJsonObject mixer = project["mixer"].toObject();
		audioEngine->setMasterFader(float(mixer["masterFader"].toDouble(audioEngine->masterFader())));
		audioEngine->setMasterMuted(mixer["masterMuted"].toBool(false));
		const QJsonArray buses = mixer["buses"].toArray();
		for (int b = 0; b < AudioEngine::BusCount && b < buses.size(); b++) {
			const QJsonObject bus = buses[b].toObject();
			audioEngine->setBusFader(b, float(bus["fader"].toDouble(1.0)));
			audioEngine->setBusMuted(b, bus["muted"].toBool(false));
		}
	}
	layerAssetBase = int(assetList.size()); // the file's asset numbers come after these
	loadAssets(project, missingFiles); // before the layers that use them
	std::vector<Input *> created; // by position in the file (nullptr = could not be created)
	const QJsonArray inputList = project["inputs"].toArray();
	for (const QJsonValue &value : inputList) {
		if (loadProgress)
			loadProgress(int(created.size()), int(inputList.size()), value.toObject()["name"].toString());
		created.push_back(inputFromJson(value.toObject(), missingFiles));
	}

	const auto banks = project["stingers"].toArray();
	for (int n = 0; n < 4; ++n) {
		setStingerBank(n,
			       n < banks.size() ? StingerSettings::fromJson(banks[n].toObject()) : StingerSettings{});
	}
	const QJsonArray transitionList = project["transitions"].toArray();
	for (int i = 0; i < TransitionSlotCount && i < transitionList.size(); i++) {
		const QJsonObject s = transitionList[i].toObject();
		const QString type = s["type"].toString();
		StingerSettings stinger;
		stinger.path = s["stingerPath"].toString();
		stinger.pointMs = s["stingerPointMs"].toInt(500);
		stinger.values = StingerSettings::fromJson(QJsonObject{{"values", s["stingerValues"]}}).values;
		stinger.bindings = StingerSettings::fromJson(QJsonObject{{"bindings", s["stingerBindings"]}}).bindings;
		if (!stinger.path.isEmpty() && TransitionEffects::stingerIndex(type) >= 0 && banks.isEmpty()) {
			setStingerBank(i, stinger);
			setSlotType(i, i == 0 ? QStringLiteral("Stinger") : QStringLiteral("Stinger%1").arg(i + 1));
		} else if (!type.isEmpty() && type != transitionSlots[size_t(i)].typeId) {
			setSlotType(i, type);
		}
		if (TransitionEffects::stingerIndex(type) < 0) {
			transitionSlots[size_t(i)].stinger = stinger; // kept for when the button is a Stinger again
		}
		setSlotDuration(i, qBound(0, s["durationMs"].toInt(transitionSlots[size_t(i)].durationMs), 10000));
	}

	auto byNumber = [&created](int number) -> Input * {
		return number >= 1 && number <= int(created.size()) ? created[size_t(number - 1)] : nullptr;
	};
	const QJsonArray inputs = project["inputs"].toArray();
	for (size_t i = 0; i < created.size() && i < size_t(inputs.size()); i++)
		if (created[i])
			applyLayersJson(created[i], inputs[qsizetype(i)].toObject()["layers"].toArray(), byNumber);
	layerAssetBase = 0;
	// The last Output comes back on air with a cut, but nothing starts playing by itself: a video
	// stays paused on its frame until the operator plays it (reopening must not make noise).
	if (Input *program = byNumber(project["program"].toInt())) {
		runTransition(cutTransition, 0, program);
		programInput = program;
		updateAudioOnAir(0);
	}
	if (Input *preview = byNumber(project["preview"].toInt()))
		previewInput = preview;
	emit inputsChanged();
	emit stateChanged();
}

Input *Engine::cloneInput(Input *input)
{
	if (!input || !canClone(input->type))
		return nullptr; // a Video Call is one guest; a capture device opened twice freezes
	// The copy has the same source, settings, marks and mixer channel, and goes right after it.
	const QJsonObject json = inputJson(input);
	Input *copy = inputFromJson(json, nullptr);
	if (copy) {
		applyLayersJson(copy, json["layers"].toArray(), [this](int number) {
			return number >= 1 && number <= int(inputList.size()) ? inputList[size_t(number - 1)].get() : nullptr;
		});
		moveInput(copy, numberOf(input) + 1);
		emit inputsChanged();
		emit stateChanged();
	}
	return copy;
}

Input *Engine::replaceInput(Input *old, Input *created)
{
	if (!old || !created || old == created)
		return created;
	const QJsonObject json = inputJson(old);
	const int number = numberOf(old);

	// Everything that belongs to the input rather than to its source ("preserving all
	// settings including colour adjustments, chroma key, position and multi view").
	if (old->customName) {
		created->name = old->name;
		created->customName = true;
		updateCaption(created);
	}
	created->category = old->category;
	created->minimized = old->minimized;
	created->audioMinimized = old->audioMinimized;
	setCaption(created, old->caption);
	setBackColour(created, old->backColour);
	if (old->hasTransport() && created->hasTransport()) {
		created->autoPlay = old->autoPlay;
		created->autoRestart = old->autoRestart;
		created->autoPause = old->autoPause;
	}
	if (supportsSpeed(old) && supportsSpeed(created)) {
		created->showSpeed = old->showSpeed;
		setSpeed(created, old->speed);
	}
	setPlacement(created, 0, old->placement);
	setColourAdjust(created, old->colourAdjust);
	setColourKey(created, old->colourKey);
	applyAudio(audioEngine.get(), created->source, json["audio"].toObject());
	applyLayersJson(created, json["layers"].toArray(), [this](int n) {
		return n >= 1 && n <= int(inputList.size()) ? inputList[size_t(n - 1)].get() : nullptr;
	});

	// Whatever showed the old input shows the new one, before the old one goes (no black frame).
	for (const auto &owned : inputList) {
		Input *other = owned.get();
		if (other == old || other == created)
			continue;
		for (int slot = 1; slot <= Input::SlotCount; slot++)
			if (layerInput(other, slot) == old)
				setLayerInput(other, slot, created);
	}
	for (int i = 0; i < OverlayCount; i++)
		if (overlayInputs[i] == old)
			toggleOverlay(i, created);
	if (programInput == old)
		cutDirect(created);
	if (previewInput == old)
		setPreview(created);

	blog(LOG_INFO, "[obsMix] input %d '%s' changed to '%s'", number, old->name.toUtf8().constData(),
	     created->name.toUtf8().constData());
	removeInput(old);
	moveInput(created, number);
	emit inputsChanged();
	emit stateChanged();
	return created;
}

void Engine::removeAllInputs()
{
	while (!inputList.empty())
		removeInput(inputList.back().get());
	sources->clear(); // data sources belong to the preset
	removeAllAssets();
}

void Engine::setTriggers(Input *input, const QVector<InputTrigger> &triggers)
{
	if (!input)
		return;
	input->triggers = triggers;
	emit stateChanged(); // the project autosaves
}
