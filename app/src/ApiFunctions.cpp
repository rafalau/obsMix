// The control API's functions and state XML (docs/15). Names, parameters and XML follow the
// common switcher HTTP API (Function=, Input=, Value=, the state XML):
// Input = number, title or key; Value; Duration (ms); SelectedName ("Headline.Text") / SelectedIndex.
#include "ApiFunctions.hpp"

#include "AudioEngine.hpp"
#include <QObject>
#include "DataSource.hpp"
#include "Engine.hpp"
#include "NumberText.hpp"
#include "PtzManager.hpp"
#include "Scripts.hpp"
#include "TitleSource.hpp"
#include "Version.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QXmlStreamWriter>

#include <algorithm>
#include <functional>

namespace ApiFunctions {

namespace {

using Params = QMap<QString, QString>;

Result fail(const QString &why)
{
	return {false, why};
}

QString keyOf(const Input *in)
{
	return in ? in->key : QString();
}

QString titleOf(Engine *engine, const Input *in)
{
	return engine->inputLabel(in);
}

// Input=: a number (1.., as numbered on screen: hidden inputs left out), H1.. = a hidden input, 0 = Preview,
// -1 = Program, the title / name, or the key.
Input *findInput(Engine *engine, const QString &value)
{
	const QString v = value.trimmed();
	if (v.isEmpty())
		return nullptr;
	bool isNumber = false;
	const int n = v.toInt(&isNumber);
	const auto &list = engine->inputs();
	if (isNumber) {
		if (n == 0)
			return engine->preview();
		if (n == -1)
			return engine->program();
		return engine->inputByNumberText(v);
	}
	if (Input *hidden = v.size() > 1 && v[0].toUpper() == QLatin1Char('H') && v[1].isDigit() ? engine->inputByNumberText(v) : nullptr)
		return hidden;
	for (const auto &in : list)
		if (keyOf(in.get()).compare(v, Qt::CaseInsensitive) == 0)
			return in.get();
	for (const auto &in : list)
		if (in->name == v || titleOf(engine, in.get()) == v)
			return in.get();
	for (const auto &in : list)
		if (in->name.compare(v, Qt::CaseInsensitive) == 0 || titleOf(engine, in.get()).compare(v, Qt::CaseInsensitive) == 0)
			return in.get();
	return nullptr;
}

// The PowerPoint input a slide function without Input means: on air, else in Preview, else the first.
Input *slidesInput(Engine *engine)
{
	for (Input *in : {engine->program(), engine->preview()})
		if (in && in->type == InputType::Slides)
			return in;
	for (const auto &in : engine->inputs())
		if (in->type == InputType::Slides)
			return in.get();
	return nullptr;
}

QString typeName(const Input *in)
{
	switch (in->type) {
	case InputType::Camera:
		return QStringLiteral("Capture");
	case InputType::Video:
		return in->audioFile ? QStringLiteral("AudioFile") : QStringLiteral("Video");
	case InputType::Image:
		return QStringLiteral("Image");
	case InputType::Colour:
		return QStringLiteral("Colour");
	case InputType::Browser:
		return QStringLiteral("Browser");
	case InputType::List:
		return QStringLiteral("VideoList");
	case InputType::NDI:
		return QStringLiteral("NDI");
	case InputType::Title:
		return QStringLiteral("GT");
	case InputType::Photos:
		return QStringLiteral("Photos");
	case InputType::Stream:
		return QStringLiteral("SRT");
	case InputType::OMT:
		return QStringLiteral("OMT");
	case InputType::AudioInput:
		return QStringLiteral("Audio");
	case InputType::Call:
		return QStringLiteral("VideoCall");
	case InputType::Ptz:
		return QStringLiteral("PTZ");
	case InputType::Rtsp:
		return QStringLiteral("RTSP");
	case InputType::Screen:
		return QStringLiteral("Desktop");
	case InputType::Window:
		return QStringLiteral("WindowCapture");
	case InputType::Raffle:
		return QStringLiteral("Raffle");
	case InputType::Slides:
		return QStringLiteral("PowerPoint");
	case InputType::Output:
		return QStringLiteral("Output");
	}
	return QStringLiteral("Unknown");
}

QString boolText(bool b)
{
	return b ? QStringLiteral("True") : QStringLiteral("False");
}

// A title's field: SelectedName ("Headline.Text" or just "Headline") or SelectedIndex (0-based,
// in the order of the state XML).
QString titleField(Input *in, const Params &p, bool image)
{
	const QVector<Title::Field> fields = TitleSource::fields(in->source);
	if (p.contains(QStringLiteral("SelectedName"))) {
		QString name = p.value(QStringLiteral("SelectedName"));
		if (!name.contains(QLatin1Char('.')))
			name += image ? QStringLiteral(".Source") : QStringLiteral(".Text");
		return name;
	}
	int index = p.value(QStringLiteral("SelectedIndex"), QStringLiteral("0")).toInt();
	for (const Title::Field &f : fields)
		if (f.image == image && index-- == 0)
			return f.name;
	return {};
}

// What a title's field shows now: the value given, else the design's own. False: no such field (or not read yet).
bool fieldText(Engine *engine, Input *in, const QString &field, QString *text)
{
	const QHash<QString, QString> values = engine->titleValues(in);
	if (const auto it = values.find(field); it != values.end()) {
		*text = *it;
		return true;
	}
	for (const Title::Field &f : TitleSource::fields(in->source))
		if (f.name == field) {
			*text = f.value;
			return true;
		}
	return false;
}

int overlayIndex(const QString &function, int prefixLength)
{
	// "OverlayInput3In" -> 2
	const QChar digit = function.size() > prefixLength ? function.at(prefixLength) : QChar();
	const int n = digit.isDigit() ? digit.digitValue() : 0;
	return n >= 1 && n <= Engine::OverlayCount ? n - 1 : -1;
}

bool playing(Engine *engine, Input *in)
{
	return engine->isPlaying(in);
}

} // namespace

namespace {

// For check(): the function exists and its input was looked for; now what else it needs.
Result checkNeeds(Engine *engine, const QString &f, Input *in, const Params &p, const Result &noInput)
{
	if (!in && usage(f).input == Usage::InputUse::Required)
		return noInput;
	const QString value = p.value(QStringLiteral("Value"));
	const bool text = f.compare(QLatin1String("SetText"), Qt::CaseInsensitive) == 0;
	if (text || f.compare(QLatin1String("SetImage"), Qt::CaseInsensitive) == 0) {
		if (in->type != InputType::Title)
			return fail(QStringLiteral("%1 is not a title").arg(in->name));
		const QString field = titleField(in, p, !text);
		const QVector<Title::Field> fields = TitleSource::fields(in->source);
		if (std::none_of(fields.begin(), fields.end(), [&](const Title::Field &x) { return x.name == field; }))
			return fail(QStringLiteral("%1 has no field %2").arg(in->name, p.value(QStringLiteral("SelectedName"))));
		QString now, changed, error;
		if (text && NumberText::isChange(value) && fieldText(engine, in, field, &now) && !NumberText::apply(now, value, &changed, &error))
			return fail(error);
	}
	if (f.compare(QLatin1String("ScriptStart"), Qt::CaseInsensitive) == 0 &&
	    !(Scripts::instance() && Scripts::instance()->names().contains(value.trimmed(), Qt::CaseInsensitive)))
		return fail(QStringLiteral("Script not found: %1").arg(value));
	return {};
}

Result dispatch(Engine *engine, const QString &functionName, const Params &p, bool checkOnly)
{
	const QString f = functionName.trimmed();
	const QString inputParam = p.value(QStringLiteral("Input"));
	Input *in = findInput(engine, inputParam);
	const QString value = p.value(QStringLiteral("Value"));
	auto needInput = [&]() -> bool { return in != nullptr; };
	const Result noInput = fail(inputParam.isEmpty() ? QStringLiteral("Input parameter missing")
							 : QStringLiteral("Input not found: %1").arg(inputParam));
	AudioEngine *audio = engine->audio();

	// SetOutputFullscreen / SetOutputFullscreen2: what Fullscreen 1 / 2 shows (Value: Input with the input,
	// Output, Preview or MultiView). Preview, Program and the other fullscreen stay; a closed one stays closed.
	QString fullscreenKey = f.toLower();
	fullscreenKey.remove(QLatin1Char(' '));
	fullscreenKey.replace(QLatin1String("fullsceen"), QLatin1String("fullscreen")); // a common misspelling
	if (fullscreenKey == QLatin1String("setoutputfullscreen") ||
	    fullscreenKey == QLatin1String("setoutputfullscreen1") ||
	    fullscreenKey == QLatin1String("setoutputfullscreen2")) {
		const int display = fullscreenKey.endsWith(QLatin1Char('2')) ? 1 : 0;
		const QString route = value.trimmed().toLower();
		OutputSettings::Source kind = OutputSettings::Source::Input;
		if (route == QLatin1String("output") || route == QLatin1String("program")) {
			kind = OutputSettings::Source::Program;
		} else if (route == QLatin1String("preview")) {
			kind = OutputSettings::Source::Preview;
		} else if (route == QLatin1String("multiview")) {
			kind = OutputSettings::Source::MultiView;
		} else if (!route.isEmpty() && route != QLatin1String("input")) {
			return fail(QStringLiteral("Value must be Input, Output, Preview or MultiView"));
		}
		if (kind == OutputSettings::Source::Input && !in) {
			return noInput;
		}
		if (!checkOnly) {
			engine->setFullscreenSource(display, kind, in ? engine->numberOf(in) : 1);
		}
		return {};
	}

	// --- Overlays: OverlayInput1..8 (toggle), ...In / ...Out / ...Off / ...Last, OverlayInputAllOff.
	if (f.startsWith(QLatin1String("OverlayInput"), Qt::CaseInsensitive)) {
		const QString rest = f.mid(12);
		if (rest.compare(QLatin1String("AllOff"), Qt::CaseInsensitive) == 0) {
			if (checkOnly)
				return {};
			for (int i = 0; i < Engine::OverlayCount; i++)
				if (Input *on = engine->overlay(i))
					engine->toggleOverlay(i, on);
			return {};
		}
		const int index = overlayIndex(f, 12);
		if (index < 0)
			return fail(QStringLiteral("Unknown overlay: %1").arg(f));
		const QString mode = rest.mid(1);
		if (checkOnly) {
			const QString m = mode.toLower();
			if (m.isEmpty() || m == QLatin1String("in"))
				return needInput() ? Result() : noInput;
			if (m == QLatin1String("out") || m == QLatin1String("off"))
				return inputParam.isEmpty() || in ? Result() : noInput;
			return m == QLatin1String("last") ? Result() : fail(QStringLiteral("Unknown function: %1").arg(f));
		}
		Input *on = engine->overlay(index);
		if (mode.isEmpty()) { // toggle with that input
			if (!needInput())
				return noInput;
			engine->toggleOverlay(index, in);
		} else if (mode.compare(QLatin1String("In"), Qt::CaseInsensitive) == 0) {
			if (!needInput())
				return noInput;
			if (on != in)
				engine->toggleOverlay(index, in);
		} else if (mode.compare(QLatin1String("Out"), Qt::CaseInsensitive) == 0 ||
			   mode.compare(QLatin1String("Off"), Qt::CaseInsensitive) == 0) {
			// Out: with the overlay's transition; Off: at once. With an Input: only when that
			// input is the one on the overlay (another one put there since stays).
			if (!inputParam.isEmpty() && !in)
				return noInput;
			if (on && (!in || on == in))
				engine->overlayOut(index, mode.compare(QLatin1String("Off"), Qt::CaseInsensitive) == 0);
		} else if (mode.compare(QLatin1String("Last"), Qt::CaseInsensitive) == 0) {
			engine->toggleOverlayLast(index);
		} else {
			return fail(QStringLiteral("Unknown function: %1").arg(f));
		}
		return {};
	}

	static const QHash<QString, std::function<Result(Engine *, Input *, const Params &)>> table = [] {
		QHash<QString, std::function<Result(Engine *, Input *, const Params &)>> t;
		auto withInput = [](std::function<void(Engine *, Input *, const Params &)> body) {
			return [body](Engine *e, Input *in, const Params &p) -> Result {
				if (!in)
					return fail(QStringLiteral("Input not found"));
				body(e, in, p);
				return {};
			};
		};
		// Switching
		// Fullscreen output (the button next to the transitions).
		t["fullscreen"] = [](Engine *e, Input *, const Params &) -> Result {
			emit e->fullscreenRequested(-1);
			return {};
		};
		t["fullscreenon"] = [](Engine *e, Input *, const Params &) -> Result {
			emit e->fullscreenRequested(1);
			return {};
		};
		t["fullscreenoff"] = [](Engine *e, Input *, const Params &) -> Result {
			emit e->fullscreenRequested(0);
			return {};
		};
		// The frames-lost counters shown (status bar Drops, Performance) count again from now.
		t["resetdrops"] = [](Engine *e, Input *, const Params &) -> Result {
			e->resetFrameStats();
			return {};
		};
		t["resetstatistics"] = t["resetdrops"];
		t["previewinput"] = withInput([](Engine *e, Input *in, const Params &) { e->setPreview(in); });
		t["activeinput"] = withInput([](Engine *e, Input *in, const Params &) { e->cutDirect(in); });
		t["cutdirect"] = t["activeinput"];
		t["cut"] = [](Engine *e, Input *in, const Params &) -> Result {
			if (in)
				e->cutDirect(in);
			else
				e->cut();
			return {};
		};
		for (int s = 1; s <= Engine::TransitionSlotCount; s++)
			t[QStringLiteral("transition%1").arg(s)] = [s](Engine *e, Input *in, const Params &) -> Result {
				if (in)
					e->setPreview(in);
				e->transition(s - 1);
				return {};
			};
		// Fade / Merge / Wipe / Zoom / CubeZoom / Iris...: that effect (TransitionEffects), with that input
		// and Duration (ms): a button with it runs, else the effect runs on its own. Stinger1..4: Stinger 1-4
		// of the project, run by any button or none.
		for (const TransitionEffect &effect : TransitionEffects::list())
			if (!TransitionEffects::isStinger(effect))
				t[QString::fromLatin1(effect.name).toLower()] = [name = QString::fromLatin1(effect.name)](
											Engine *e, Input *in, const Params &p) -> Result {
					if (in)
						e->setPreview(in);
					e->transitionEffect(name, p.value(QStringLiteral("Duration")).toInt());
					return {};
				};
		for (int n = 1; n <= Engine::TransitionSlotCount; n++)
			t[QStringLiteral("stinger%1").arg(n)] = [n](Engine *e, Input *in, const Params &) -> Result {
				if (in)
					e->setPreview(in);
				e->transitionEffect(QStringLiteral("Stinger%1").arg(n), 0);
				return {};
			};
		t["quickplay"] = withInput([](Engine *e, Input *in, const Params &) { e->quickPlay(in); });
		t["fadetoblack"] = [](Engine *e, Input *, const Params &) -> Result {
			e->toggleFTB();
			return {};
		};
		t["setfader"] = [](Engine *e, Input *, const Params &p) -> Result {
			e->setTBar(std::clamp(p.value(QStringLiteral("Value")).toFloat() / 255.0f, 0.0f, 1.0f));
			return {};
		};
		// Media
		t["play"] = withInput([](Engine *e, Input *in, const Params &) {
			if (!playing(e, in))
				e->togglePlay(in);
		});
		t["pause"] = withInput([](Engine *e, Input *in, const Params &) {
			if (playing(e, in))
				e->togglePlay(in);
		});
		t["playpause"] = withInput([](Engine *e, Input *in, const Params &) { e->togglePlay(in); });
		t["restart"] = withInput([](Engine *e, Input *in, const Params &) { e->restart(in); });
		t["loopon"] = withInput([](Engine *e, Input *in, const Params &) { e->setLooping(in, true); });
		t["loopoff"] = withInput([](Engine *e, Input *in, const Params &) { e->setLooping(in, false); });
		t["loop"] = withInput([](Engine *e, Input *in, const Params &) { e->setLooping(in, !in->looping); });
		// List / Photos
		t["selectindex"] = [](Engine *e, Input *in, const Params &p) -> Result {
			if (!in)
				return fail(QStringLiteral("Input not found"));
			const int index = p.value(QStringLiteral("Value")).toInt() - 1; // 1-based
			if (in->photos) {
				e->photosGoTo(in, index);
				return {};
			}
			if (in->type != InputType::List || index < 0 || index >= int(in->list.size()))
				return fail(QStringLiteral("No item %1").arg(index + 1));
			e->listGoTo(in, index, e->isPlaying(in) || e->program() == in);
			return {};
		};
		t["nextitem"] = withInput([](Engine *e, Input *in, const Params &) {
			if (in->photos)
				e->photosNext(in);
			else
				e->listNext(in);
		});
		t["previousitem"] = withInput([](Engine *e, Input *in, const Params &) {
			if (in->photos)
				e->photosPrevious(in);
			else
				e->listPrevious(in);
		});
		t["nextpicture"] = t["nextitem"];
		t["previouspicture"] = t["previousitem"];
		// PowerPoint (docs/37). Without Input: the presentation on air, else the one in Preview, else the
		// first one - so a shortcut / Stream Deck key / phone button needs nothing set.
		auto withDeck = [](std::function<void(Engine *, Input *, const Params &)> body) {
			return [body](Engine *e, Input *in, const Params &p) -> Result {
				if (!in && !p.contains(QStringLiteral("Input")))
					in = slidesInput(e);
				if (!in || !in->photos)
					return fail(QStringLiteral("PowerPoint input not found"));
				body(e, in, p);
				return {};
			};
		};
		t["nextslide"] = withDeck([](Engine *e, Input *in, const Params &) { e->photosNext(in); });
		t["previousslide"] = withDeck([](Engine *e, Input *in, const Params &) { e->photosPrevious(in); });
		t["firstslide"] = withDeck([](Engine *e, Input *in, const Params &) { e->photosGoTo(in, 0); });
		t["lastslide"] = withDeck([](Engine *e, Input *in, const Params &) {
			e->photosGoTo(in, std::max(0, int(in->photos->files.size()) - 1));
		});
		t["selectslide"] = withDeck([](Engine *e, Input *in, const Params &p) {
			const int n = p.value(QStringLiteral("Value")).toInt(); // 1-based
			if (n >= 1 && n <= in->photos->files.size())
				e->photosGoTo(in, n - 1);
		});
		t["reloadslides"] = withDeck([](Engine *e, Input *in, const Params &) { e->refreshPhotos(in); });
		t["autoplaynexton"] = withInput([](Engine *e, Input *in, const Params &) { e->setListAutoNext(in, true); });
		t["autoplaynextoff"] = withInput([](Engine *e, Input *in, const Params &) { e->setListAutoNext(in, false); });
		t["autoplaynext"] = withInput([](Engine *e, Input *in, const Params &) { e->setListAutoNext(in, !in->listAutoNext); });
		// Hidden Inputs (docs/38): out of the main inputs (H1, H2...) and back.
		t["hideinput"] = withInput([](Engine *e, Input *in, const Params &) { e->setHidden(in, true); });
		t["showinput"] = withInput([](Engine *e, Input *in, const Params &) { e->setHidden(in, false); });
		// Scripts (docs/40): Value = the script's name, or the code.
		t["scriptstart"] = [](Engine *, Input *, const Params &p) -> Result {
			QString error;
			Scripts *s = Scripts::instance();
			return s && s->start(p.value(QStringLiteral("Value")), &error) ? Result() : fail(error);
		};
		t["scriptstartdynamic"] = [](Engine *, Input *, const Params &p) -> Result {
			QString error;
			Scripts *s = Scripts::instance();
			return s && s->startDynamic(p.value(QStringLiteral("Value")), &error) ? Result() : fail(error);
		};
		t["scriptstop"] = [](Engine *, Input *, const Params &p) -> Result {
			if (Scripts *s = Scripts::instance())
				s->stop(p.value(QStringLiteral("Value"))); // not running: already as asked
			return {};
		};
		t["scriptstopdynamic"] = [](Engine *, Input *, const Params &) -> Result {
			if (Scripts *s = Scripts::instance())
				s->stopDynamic();
			return {};
		};
		t["scriptstopall"] = [](Engine *, Input *, const Params &) -> Result {
			if (Scripts *s = Scripts::instance())
				s->stopAll();
			return {};
		};
		// Raffle (docs/32)
		t["raffledraw"] = [](Engine *e, Input *in, const Params &) -> Result {
			if (!in || in->type != InputType::Raffle)
				return fail(QStringLiteral("Raffle input not found"));
			QString problem;
			if (!e->raffleDraw(in, &problem))
				return fail(problem);
			return {};
		};
		t["rafflereset"] = [](Engine *e, Input *in, const Params &) -> Result {
			if (!in || in->type != InputType::Raffle)
				return fail(QStringLiteral("Raffle input not found"));
			e->raffleReset(in);
			return {};
		};
		// Titles
		t["settext"] = [](Engine *e, Input *in, const Params &p) -> Result {
			if (!in || in->type != InputType::Title)
				return fail(QStringLiteral("Title input not found"));
			const QString field = titleField(in, p, false);
			if (field.isEmpty())
				return fail(QStringLiteral("Field not found"));
			QString value = p.value(QStringLiteral("Value"));
			// "+=10" / "-=10": the number in the field changes, written as it was (docs/40).
			if (NumberText::isChange(value)) {
				QString now, error;
				if (!fieldText(e, in, field, &now))
					return fail(QStringLiteral("Field not found: %1").arg(field));
				if (!NumberText::apply(now, value, &value, &error))
					return fail(error);
			}
			e->setTitleValue(in, field, value);
			return {};
		};
		t["setimage"] = [](Engine *e, Input *in, const Params &p) -> Result {
			if (!in || in->type != InputType::Title)
				return fail(QStringLiteral("Title input not found"));
			const QString field = titleField(in, p, true);
			if (field.isEmpty())
				return fail(QStringLiteral("Field not found"));
			e->setTitleValue(in, field, p.value(QStringLiteral("Value")));
			return {};
		};
		t["titlebeginanimation"] = [](Engine *, Input *in, const Params &p) -> Result {
			if (!in || in->type != InputType::Title)
				return fail(QStringLiteral("Title input not found"));
			const QString v = p.value(QStringLiteral("Value"));
			if (v.compare(QLatin1String("TransitionOut"), Qt::CaseInsensitive) == 0)
				TitleSource::playOut(in->source);
			else
				TitleSource::playIn(in->source);
			return {};
		};
		t["startcountdown"] = [](Engine *e, Input *in, const Params &p) -> Result {
			if (!in)
				return fail(QStringLiteral("Input not found"));
			e->countdownStart(in, titleField(in, p, false));
			return {};
		};
		t["pausecountdown"] = [](Engine *e, Input *in, const Params &p) -> Result {
			if (!in)
				return fail(QStringLiteral("Input not found"));
			e->countdownPause(in, titleField(in, p, false));
			return {};
		};
		t["stopcountdown"] = [](Engine *e, Input *in, const Params &p) -> Result {
			if (!in)
				return fail(QStringLiteral("Input not found"));
			e->countdownReset(in, titleField(in, p, false));
			return {};
		};
		// Audio (Value 0-100 for volumes)
		t["audioon"] = withInput([](Engine *e, Input *in, const Params &) { e->audio()->setOn(in->source, true); });
		t["audiooff"] = withInput([](Engine *e, Input *in, const Params &) { e->audio()->setOn(in->source, false); });
		t["audio"] = withInput([](Engine *e, Input *in, const Params &) {
			e->audio()->setOn(in->source, !e->audio()->isOn(in->source));
		});
		t["setvolume"] = withInput([](Engine *e, Input *in, const Params &p) {
			e->audio()->setFader(in->source, std::clamp(p.value(QStringLiteral("Value")).toFloat() / 100.0f, 0.0f, 1.0f));
		});
		t["setmastervolume"] = [](Engine *e, Input *, const Params &p) -> Result {
			e->audio()->setMasterFader(std::clamp(p.value(QStringLiteral("Value")).toFloat() / 100.0f, 0.0f, 1.0f));
			return {};
		};
		t["masteraudioon"] = [](Engine *e, Input *, const Params &) -> Result {
			e->audio()->setMasterMuted(false);
			return {};
		};
		t["masteraudiooff"] = [](Engine *e, Input *, const Params &) -> Result {
			e->audio()->setMasterMuted(true);
			return {};
		};
		t["masteraudio"] = [](Engine *e, Input *, const Params &) -> Result {
			e->audio()->setMasterMuted(!e->audio()->masterMuted());
			return {};
		};
		// Buses (Value = M, A..G, as the reference program): on/off, sent to Master, solo, volume.
		// "M" is the Master itself where that means something (BusXAudio: Master on/off).
		auto busOf = [](const Params &p) -> int { // -1 = Master, 0..6 = A..G, -2 = not a bus
			const QString v = p.value(QStringLiteral("Value")).trimmed().toUpper();
			if (v == QLatin1String("M") || v == QLatin1String("MASTER"))
				return -1;
			if (v.size() == 1 && v[0] >= QLatin1Char('A') && v[0] < QLatin1Char('A' + AudioEngine::BusCount))
				return v[0].unicode() - 'A';
			return -2;
		};
		auto busAudio = [busOf](int mode) { // 1 on, 0 off, -1 toggle
			return [busOf, mode](Engine *e, Input *, const Params &p) -> Result {
				const int bus = busOf(p);
				if (bus == -2)
					return fail(QStringLiteral("Value must be a bus: M, A..G"));
				AudioEngine *a = e->audio();
				if (bus == -1)
					a->setMasterMuted(mode < 0 ? !a->masterMuted() : mode == 0);
				else
					a->setBusMuted(bus, mode < 0 ? !a->bus(bus).muted : mode == 0);
				return {};
			};
		};
		t["busxaudio"] = busAudio(-1);
		t["busxaudioon"] = busAudio(1);
		t["busxaudiooff"] = busAudio(0);
		auto busToMaster = [busOf](int mode) {
			return [busOf, mode](Engine *e, Input *, const Params &p) -> Result {
				const int bus = busOf(p);
				if (bus < 0)
					return fail(QStringLiteral("Value must be a bus: A..G"));
				AudioEngine *a = e->audio();
				a->setBusToMaster(bus, mode < 0 ? !a->bus(bus).toMaster : mode == 1);
				return {};
			};
		};
		t["busxsendtomaster"] = busToMaster(-1);
		t["busxsendtomasteron"] = busToMaster(1);
		t["busxsendtomasteroff"] = busToMaster(0);
		auto busSolo = [busOf](int mode) {
			return [busOf, mode](Engine *e, Input *, const Params &p) -> Result {
				const int bus = busOf(p);
				if (bus < 0)
					return fail(QStringLiteral("Value must be a bus: A..G"));
				AudioEngine *a = e->audio();
				a->setBusSolo(bus, mode < 0 ? !a->bus(bus).solo : mode == 1);
				return {};
			};
		};
		t["busxsolo"] = busSolo(-1);
		t["busxsoloon"] = busSolo(1);
		t["busxsolooff"] = busSolo(0);
		for (int b = 0; b < AudioEngine::BusCount; b++) {
			const QString letter = AudioEngine::busLetter(b).toLower();
			auto withBus = [b](auto f) {
				return [b, f](Engine *e, Input *in, Params p) -> Result {
					p.insert(QStringLiteral("Value"), AudioEngine::busLetter(b));
					return f(e, in, p);
				};
			};
			t[QStringLiteral("bus%1audio").arg(letter)] = withBus(busAudio(-1));
			t[QStringLiteral("bus%1audioon").arg(letter)] = withBus(busAudio(1));
			t[QStringLiteral("bus%1audiooff").arg(letter)] = withBus(busAudio(0));
			t[QStringLiteral("setbus%1volume").arg(letter)] = [b](Engine *e, Input *, const Params &p) -> Result {
				e->audio()->setBusFader(b, std::clamp(p.value(QStringLiteral("Value")).toFloat() / 100.0f, 0.0f, 1.0f));
				return {};
			};
		}
		// An input to a bus (Value = M, A..G; several letters at once, e.g. "AB").
		auto audioBus = [withInput](int mode) {
			return withInput([mode](Engine *e, Input *in, const Params &p) {
				const QString v = p.value(QStringLiteral("Value")).trimmed().toUpper();
				uint32_t bits = 0;
				for (QChar c : v) {
					if (c == QLatin1Char('M'))
						bits |= 1u;
					else if (c >= QLatin1Char('A') && c < QLatin1Char('A' + AudioEngine::BusCount))
						bits |= 1u << (1 + c.unicode() - 'A');
				}
				AudioEngine *a = e->audio();
				const uint32_t now = a->routing(in->source);
				a->setRouting(in->source, mode < 0 ? now ^ bits : mode == 1 ? now | bits : now & ~bits);
			});
		};
		t["audiobus"] = audioBus(-1);
		t["audiobuson"] = audioBus(1);
		t["audiobusoff"] = audioBus(0);
		// Recording / streaming (Value = stream channel 0..2; none = all enabled)
		t["startrecording"] = [](Engine *e, Input *, const Params &) -> Result {
			QString error;
			return e->startRecording(&error) ? Result() : fail(error);
		};
		t["stoprecording"] = [](Engine *e, Input *, const Params &) -> Result {
			e->stopRecording();
			return {};
		};
		t["startstoprecording"] = [](Engine *e, Input *, const Params &) -> Result {
			if (e->recording()) {
				e->stopRecording();
				return {};
			}
			QString error;
			return e->startRecording(&error) ? Result() : fail(error);
		};
		auto channelOf = [](const Params &p) {
			bool ok = false;
			const int c = p.value(QStringLiteral("Value")).toInt(&ok);
			return ok && c >= 0 && c < StreamSettings::Count ? c : -1;
		};
		t["startstreaming"] = [channelOf](Engine *e, Input *, const Params &p) -> Result {
			QString error;
			const int c = channelOf(p);
			const bool ok = c >= 0 ? e->startStream(c, &error) : e->startStreaming(&error);
			return ok ? Result() : fail(error);
		};
		t["stopstreaming"] = [channelOf](Engine *e, Input *, const Params &p) -> Result {
			const int c = channelOf(p);
			if (c >= 0)
				e->stopStream(c);
			else
				e->stopStreaming();
			return {};
		};
		t["startstopstreaming"] = [channelOf](Engine *e, Input *, const Params &p) -> Result {
			const int c = channelOf(p);
			const bool on = c >= 0 ? e->streaming(c) : e->streaming();
			if (on) {
				if (c >= 0)
					e->stopStream(c);
				else
					e->stopStreaming();
				return {};
			}
			QString error;
			const bool ok = c >= 0 ? e->startStream(c, &error) : e->startStreaming(&error);
			return ok ? Result() : fail(error);
		};
		// Inputs
		t["removeinput"] = withInput([](Engine *e, Input *in, const Params &) { e->removeInput(in); });
		t["setinputname"] = withInput([](Engine *e, Input *in, const Params &p) { e->renameInput(in, p.value(QStringLiteral("Value"))); });
		t["addinput"] = [](Engine *e, Input *, const Params &p) -> Result {
			// Value = Type|path (Video, Image, AudioFile, Title / GT, PowerPoint, VideoList with a folder), or Output
			const QString v = p.value(QStringLiteral("Value"));
			const int bar = v.indexOf(QLatin1Char('|'));
			const QString type = bar > 0 ? v.left(bar) : QString();
			const QString path = bar > 0 ? v.mid(bar + 1) : v;
			if (v.compare(QLatin1String("Output"), Qt::CaseInsensitive) == 0) // the Program as an input (docs/39)
				return e->addOutputInput() ? Result() : fail(QStringLiteral("Could not add the Output input"));
			if (type.compare(QLatin1String("NDI"), Qt::CaseInsensitive) == 0) // NDI|MACHINE (Source)
				return e->addNdiInput(path, false) ? Result() : fail(QStringLiteral("Could not add %1").arg(path));
			if (!QFileInfo::exists(path))
				return fail(QStringLiteral("File not found: %1").arg(path));
			Input *added = nullptr;
			if (type.compare(QLatin1String("Title"), Qt::CaseInsensitive) == 0 ||
			    type.compare(QLatin1String("GT"), Qt::CaseInsensitive) == 0)
				added = e->addTitleInput(path);
			else
				added = e->addFileInput(path);
			return added ? Result() : fail(QStringLiteral("Could not add %1").arg(path));
		};
		// PTZ (docs/26): Input = the camera or one of its virtual inputs; Value = speed 0-1 (default:
		// the speeds of its PTZ page).
		auto ptzCamera = [](Engine *e, Input *in) { return in ? e->ptz()->camera(in) : nullptr; };
		auto speedOr = [](const Params &p, double fallback) {
			bool ok = false;
			const double v = p.value(QStringLiteral("Value")).toDouble(&ok);
			return ok && v > 0.0 ? std::min(v, 1.0) : fallback;
		};
		const struct {
			const char *name;
			int x, y;
		} moves[] = {{"ptzmoveup", 0, 1},      {"ptzmovedown", 0, -1},     {"ptzmoveleft", -1, 0},
			     {"ptzmoveright", 1, 0},   {"ptzmoveupleft", -1, 1},   {"ptzmoveupright", 1, 1},
			     {"ptzmovedownleft", -1, -1}, {"ptzmovedownright", 1, -1}, {"ptzmovestop", 0, 0}};
		for (const auto &m : moves)
			t[m.name] = [ptzCamera, speedOr, x = m.x, y = m.y](Engine *e, Input *in, const Params &p) -> Result {
				Ptz::Camera *cam = ptzCamera(e, in);
				if (!cam)
					return fail(QStringLiteral("No PTZ camera on that input"));
				const double v = speedOr(p, cam->settings().panSpeed);
				cam->move(x * v, y * v);
				if (x || y)
					e->ptz()->movedByHand(in);
				return {};
			};
		auto drive = [ptzCamera, speedOr](bool zoom, int dir) {
			return [ptzCamera, speedOr, zoom, dir](Engine *e, Input *in, const Params &p) -> Result {
				Ptz::Camera *cam = ptzCamera(e, in);
				if (!cam)
					return fail(QStringLiteral("No PTZ camera on that input"));
				const double v = dir * speedOr(p, zoom ? cam->settings().zoomSpeed : cam->settings().focusSpeed);
				zoom ? cam->zoom(v) : cam->focus(v);
				if (dir)
					e->ptz()->movedByHand(in);
				return {};
			};
		};
		t["ptzzoomin"] = drive(true, 1);
		t["ptzzoomout"] = drive(true, -1);
		t["ptzzoomstop"] = drive(true, 0);
		t["ptzfocusfar"] = drive(false, 1);
		t["ptzfocusnear"] = drive(false, -1);
		t["ptzfocusstop"] = drive(false, 0);
		auto ptzDo = [ptzCamera](std::function<void(Ptz::Camera *)> action) {
			return [ptzCamera, action](Engine *e, Input *in, const Params &) -> Result {
				Ptz::Camera *cam = ptzCamera(e, in);
				if (!cam)
					return fail(QStringLiteral("No PTZ camera on that input"));
				action(cam);
				return {};
			};
		};
		t["ptzfocusauto"] = ptzDo([](Ptz::Camera *c) { c->setAutoFocus(true); });
		t["ptzfocusmanual"] = ptzDo([](Ptz::Camera *c) { c->setAutoFocus(false); });
		t["ptzhome"] = ptzDo([](Ptz::Camera *c) { c->home(); });
		// Saved positions (a list per camera, docs/26). Input = the camera; Value = the position's name
		// or number (1 = first). The position names (inputs elsewhere) do the same here.
		auto savePosition = withInput([](Engine *e, Input *in, const Params &) {
			e->ptz()->savePosition(in, [](const QString &, const QString &) {});
		});
		auto updatePosition = [](Engine *e, Input *in, const Params &p) -> Result {
			const QString id = in ? e->ptz()->findPosition(in, p.value(QStringLiteral("Value"))) : QString();
			if (id.isEmpty())
				return fail(QStringLiteral("Input or position not found"));
			e->ptz()->updatePosition(in, id, [](bool) {});
			return {};
		};
		auto goToPosition = [](Engine *e, Input *in, const Params &p) -> Result {
			const QString id = in ? e->ptz()->findPosition(in, p.value(QStringLiteral("Value"))) : QString();
			if (id.isEmpty())
				return fail(QStringLiteral("Input or position not found"));
			QString why;
			if (!e->ptz()->goToPosition(in, id, &why))
				return fail(why);
			return {};
		};
		t["ptzsaveposition"] = savePosition;
		t["ptzcreatevirtualinput"] = savePosition;
		t["ptzupdateposition"] = updatePosition;
		t["ptzupdatevirtualinput"] = updatePosition;
		t["ptzmovetoposition"] = goToPosition;
		t["ptzmovetovirtualinputposition"] = goToPosition;
		// Data sources: Value = "Name,Table[,row]" (table ignored: one table per source here)
		auto sourceNamed = [](Engine *e, const Params &p) -> DataSource * {
			const QString name = p.value(QStringLiteral("Value")).section(QLatin1Char(','), 0, 0).trimmed();
			for (DataSource *s : e->dataSources()->all())
				if (s->settings().name.compare(name, Qt::CaseInsensitive) == 0)
					return s;
			return nullptr;
		};
		t["datasourcenextrow"] = [sourceNamed](Engine *e, Input *, const Params &p) -> Result {
			DataSource *s = sourceNamed(e, p);
			if (!s)
				return fail(QStringLiteral("Data source not found"));
			s->next();
			return {};
		};
		t["datasourcepreviousrow"] = [sourceNamed](Engine *e, Input *, const Params &p) -> Result {
			DataSource *s = sourceNamed(e, p);
			if (!s)
				return fail(QStringLiteral("Data source not found"));
			s->previous();
			return {};
		};
		t["datasourceselectrow"] = [sourceNamed](Engine *e, Input *, const Params &p) -> Result {
			DataSource *s = sourceNamed(e, p);
			if (!s)
				return fail(QStringLiteral("Data source not found"));
			s->selectRow(p.value(QStringLiteral("Value")).section(QLatin1Char(','), 2, 2).toInt());
			return {};
		};
		return t;
	}();

	auto it = table.constFind(f.toLower());
	if (it == table.constEnd())
		return fail(QStringLiteral("Function not supported: %1").arg(f));
	Q_UNUSED(audio);
	if (!inputParam.isEmpty() && !in)
		return noInput;
	if (checkOnly)
		return checkNeeds(engine, f, in, p, noInput);
	return (*it)(engine, in, p);
}

} // namespace

Result run(Engine *engine, const QString &function, const Params &params)
{
	return dispatch(engine, function, params, false);
}

Result check(Engine *engine, const QString &function, const Params &params)
{
	return dispatch(engine, function, params, true);
}

namespace {
// -1: not read from the settings yet (UI thread only, like stateXml).
int compatible = -1;
} // namespace

bool compatibleXml()
{
	if (compatible < 0)
		compatible = QSettings().value(QStringLiteral("api/compatibleXml"), false).toBool() ? 1 : 0;
	return compatible == 1;
}

void setCompatibleXml(bool on)
{
	compatible = on ? 1 : 0;
	QSettings().setValue(QStringLiteral("api/compatibleXml"), on);
}

QString stateXml(Engine *engine, bool withHidden)
{
	// "5"; a hidden input is "H2" when asked for, else 0 (as if it were not there).
	auto number = [engine, withHidden](const Input *in) {
		return withHidden && in && in->hidden ? engine->numberText(in) : QString::number(engine->shownNumberOf(in));
	};
	QString out;
	QXmlStreamWriter x(&out);
	// Compatible: the root name and version that controllers made for the reference program look for.
	const bool legacy = compatibleXml();
	x.writeStartElement(legacy ? QStringLiteral("vmix") : QStringLiteral("obsmix"));
	x.writeTextElement(QStringLiteral("version"), legacy ? QStringLiteral("27.0.0.0") : QStringLiteral(OBSMIX_VERSION));
	x.writeTextElement(QStringLiteral("edition"), QStringLiteral("obsMix"));
	x.writeStartElement(QStringLiteral("inputs"));
	AudioEngine *audio = engine->audio();
	const auto &list = engine->inputs();
	for (size_t i = 0; i < list.size(); i++) {
		Input *in = list[i].get();
		if (in->hidden && !withHidden)
			continue; // as if it were not there (controllers number the inputs they get); Input=H1 still finds it
		const QString title = engine->inputLabel(in);
		x.writeStartElement(QStringLiteral("input"));
		x.writeAttribute(QStringLiteral("key"), keyOf(in));
		x.writeAttribute(QStringLiteral("number"), number(in));
		if (in->hidden)
			x.writeAttribute(QStringLiteral("hidden"), boolText(true));
		x.writeAttribute(QStringLiteral("type"), typeName(in));
		x.writeAttribute(QStringLiteral("title"), title);
		x.writeAttribute(QStringLiteral("shortTitle"), title);
		const bool media = in->isMedia();
		x.writeAttribute(QStringLiteral("state"), media && engine->isPlaying(in) ? QStringLiteral("Running")
							   : media ? QStringLiteral("Paused")
								   : QStringLiteral("Running"));
		const qint64 position = media ? obs_source_media_get_time(in->source) : 0;
		const qint64 duration = media ? obs_source_media_get_duration(in->source) : 0;
		x.writeAttribute(QStringLiteral("position"), QString::number(std::max<qint64>(0, position)));
		x.writeAttribute(QStringLiteral("duration"), QString::number(std::max<qint64>(0, duration)));
		x.writeAttribute(QStringLiteral("loop"), boolText(in->looping));
		if (audio->hasAudio(in->source)) {
			x.writeAttribute(QStringLiteral("muted"), boolText(!audio->isOn(in->source)));
			x.writeAttribute(QStringLiteral("volume"), QString::number(int(audio->fader(in->source) * 100.0f + 0.5f)));
			x.writeAttribute(QStringLiteral("solo"), boolText(audio->solo(in->source)));
		}
		if (in->type == InputType::List) {
			x.writeAttribute(QStringLiteral("selectedIndex"), QString::number(in->listIndex + 1));
			// Not in the usual XML (it has the AutoPlayNext activator only); read by apps that cannot
			// reach the TCP API (the user's GC app looks here first).
			x.writeAttribute(QStringLiteral("autoPlayNext"), boolText(in->listAutoNext));
		}
		else if (in->photos) {
			x.writeAttribute(QStringLiteral("selectedIndex"), QString::number(in->photos->index + 1));
			x.writeAttribute(QStringLiteral("count"), QString::number(in->photos->files.size()));
		}
		else
			x.writeAttribute(QStringLiteral("selectedIndex"), QStringLiteral("0"));
		if (in->type == InputType::Title) {
			const QHash<QString, QString> values = engine->titleValues(in);
			int textIndex = 0, imageIndex = 0;
			for (const Title::Field &field : TitleSource::fields(in->source)) {
				x.writeStartElement(field.image ? QStringLiteral("image") : QStringLiteral("text"));
				x.writeAttribute(QStringLiteral("index"), QString::number(field.image ? imageIndex++ : textIndex++));
				x.writeAttribute(QStringLiteral("name"), field.name);
				x.writeCharacters(values.value(field.name, field.value));
				x.writeEndElement();
			}
		}
		if (in->type == InputType::List) {
			x.writeStartElement(QStringLiteral("list"));
			for (size_t k = 0; k < in->list.size(); k++) {
				x.writeStartElement(QStringLiteral("item"));
				if (int(k) == in->listIndex)
					x.writeAttribute(QStringLiteral("selected"), QStringLiteral("true"));
				x.writeCharacters(QDir::toNativeSeparators(in->list[k].path));
				x.writeEndElement();
			}
			x.writeEndElement();
		}
		x.writeCharacters(title);
		x.writeEndElement();
	}
	x.writeEndElement(); // inputs
	x.writeStartElement(QStringLiteral("overlays"));
	for (int i = 0; i < Engine::OverlayCount; i++) {
		x.writeStartElement(QStringLiteral("overlay"));
		x.writeAttribute(QStringLiteral("number"), QString::number(i + 1));
		if (Input *on = engine->overlay(i))
			x.writeCharacters(number(on));
		x.writeEndElement();
	}
	x.writeEndElement();
	x.writeTextElement(QStringLiteral("preview"), number(engine->preview()));
	x.writeTextElement(QStringLiteral("active"), number(engine->program()));
	x.writeTextElement(QStringLiteral("fadeToBlack"), boolText(engine->ftbActive()));
	// obsMix's own: the frame counters (the status bar's Drops), to watch a show from outside and to
	// find what costs frames (the stress test, docs/09).
	{
		const Engine::FrameStats st = engine->frameStats();
		x.writeStartElement(QStringLiteral("frames"));
		x.writeAttribute(QStringLiteral("rendered"), QString::number(st.rendered));
		x.writeAttribute(QStringLiteral("renderLagged"), QString::number(st.renderLagged));
		x.writeAttribute(QStringLiteral("encoded"), QString::number(st.encoded));
		x.writeAttribute(QStringLiteral("encodeSkipped"), QString::number(st.encodeSkipped));
		x.writeAttribute(QStringLiteral("outputDropped"), QString::number(st.outputDropped));
		x.writeEndElement();
	}
	x.writeStartElement(QStringLiteral("transitions"));
	for (int s = 0; s < Engine::TransitionSlotCount; s++) {
		x.writeStartElement(QStringLiteral("transition"));
		x.writeAttribute(QStringLiteral("number"), QString::number(s + 1));
		x.writeAttribute(QStringLiteral("effect"), engine->slot(s).label);
		x.writeAttribute(QStringLiteral("duration"), QString::number(engine->slot(s).durationMs));
		x.writeEndElement();
	}
	x.writeEndElement();
	x.writeTextElement(QStringLiteral("recording"), boolText(engine->recording()));
	x.writeTextElement(QStringLiteral("external"), boolText(false));
	x.writeTextElement(QStringLiteral("streaming"), boolText(engine->streaming()));
	x.writeTextElement(QStringLiteral("playList"), boolText(false));
	x.writeTextElement(QStringLiteral("multiCorder"), boolText(false));
	x.writeTextElement(QStringLiteral("fullscreen"), boolText(engine->fullscreenShown()));
	x.writeStartElement(QStringLiteral("audio"));
	x.writeStartElement(QStringLiteral("master"));
	x.writeAttribute(QStringLiteral("volume"), QString::number(int(audio->masterFader() * 100.0f + 0.5f)));
	x.writeAttribute(QStringLiteral("muted"), boolText(audio->masterMuted()));
	x.writeEndElement();
	x.writeEndElement();
	x.writeEndElement(); // root
	return out;
}

QString tally(Engine *engine)
{
	QString t;
	for (const auto &in : engine->inputs()) {
		bool live = engine->program() == in.get();
		for (int i = 0; i < Engine::OverlayCount && !live; i++)
			live = engine->overlay(i) == in.get();
		t += live ? QLatin1Char('1') : engine->preview() == in.get() ? QLatin1Char('2') : QLatin1Char('0');
	}
	return t;
}

bool activator(Engine *engine, const QString &name, const QString &inputParam, QString *value)
{
	Input *in = findInput(engine, inputParam);
	const QString n = name.toLower();
	auto flag = [value](bool b) {
		*value = b ? QStringLiteral("1") : QStringLiteral("0");
		return true;
	};
	if (n == QLatin1String("recording"))
		return flag(engine->recording());
	if (n == QLatin1String("streaming"))
		return flag(engine->streaming());
	if (n == QLatin1String("fadetoblack"))
		return flag(engine->ftbActive());
	if (!in)
		return false;
	if (n == QLatin1String("input"))
		return flag(engine->program() == in);
	if (n == QLatin1String("inputpreview"))
		return flag(engine->preview() == in);
	if (n == QLatin1String("inputplaying"))
		return flag(engine->isPlaying(in));
	if (n == QLatin1String("inputaudio"))
		return flag(engine->audio()->isOn(in->source));
	if (n == QLatin1String("inputvolume")) {
		*value = QString::number(engine->audio()->fader(in->source), 'f', 2);
		return true;
	}
	if (n == QLatin1String("autoplaynext") || n == QLatin1String("autonext") || n == QLatin1String("listautonext"))
		return in->type == InputType::List && flag(in->listAutoNext);
	static const QRegularExpression overlay(QStringLiteral("^overlay([1-8])$"));
	const QRegularExpressionMatch m = overlay.match(n);
	if (m.hasMatch())
		return flag(engine->overlay(m.captured(1).toInt() - 1) == in);
	return false;
}

QJsonObject inputInfo(Engine *engine, const QString &input)
{
	Input *in = findInput(engine, input);
	if (!in)
		return {};
	const bool media = in->isMedia();
	return {{"key", in->key},
		{"number", engine->numberText(in)},
		{"title", engine->inputLabel(in)},
		{"type", typeName(in)},
		{"state", !media || engine->isPlaying(in) ? QStringLiteral("Running") : QStringLiteral("Paused")},
		{"position", media ? std::max<qint64>(0, obs_source_media_get_time(in->source)) : 0},
		{"duration", media ? std::max<qint64>(0, obs_source_media_get_duration(in->source)) : 0}};
}

bool titleText(Engine *engine, const QString &input, const QString &field, QString *text)
{
	Input *in = findInput(engine, input);
	if (!in || in->type != InputType::Title)
		return false;
	Params p;
	if (!field.isEmpty())
		p.insert(QStringLiteral("SelectedName"), field);
	return fieldText(engine, in, titleField(in, p, false), text);
}

QList<QPair<QString, QStringList>> functionGroups()
{
	QStringList overlays;
	for (int n = 1; n <= 8; n++)
		for (const char *mode : {"", "In", "Out", "Off", "Last"})
			overlays << QStringLiteral("OverlayInput%1%2").arg(n).arg(QLatin1String(mode));
	overlays << QStringLiteral("OverlayInputAllOff");
	// Every transition effect by name (Fade, Zoom, CubeZoom, Iris...) and Stinger1..4.
	QStringList effects;
	for (const TransitionEffect &effect : TransitionEffects::list())
		if (!TransitionEffects::isStinger(effect) && qstrcmp(effect.name, "Cut") != 0 && qstrcmp(effect.name, "FadeToBlack") != 0)
			effects << QString::fromLatin1(effect.name);
	for (int n = 1; n <= Engine::TransitionSlotCount; n++)
		effects << QStringLiteral("Stinger%1").arg(n);
	return {
		{QStringLiteral("Transition"),
		 QStringList{QStringLiteral("Cut"), QStringLiteral("Transition1"), QStringLiteral("Transition2"),
			     QStringLiteral("Transition3"), QStringLiteral("Transition4"), QStringLiteral("QuickPlay"),
			     QStringLiteral("CutDirect"), QStringLiteral("PreviewInput"), QStringLiteral("ActiveInput"),
			     QStringLiteral("FadeToBlack"), QStringLiteral("SetFader")} +
			 effects},
		{QStringLiteral("Overlay"), overlays},
		{QStringLiteral("Fullscreen"),
		 {QStringLiteral("Fullscreen"), QStringLiteral("FullscreenOn"), QStringLiteral("FullscreenOff"),
		  QStringLiteral("SetOutputFullscreen"), QStringLiteral("SetOutputFullscreen2")}},
		{QStringLiteral("Statistics"), {QStringLiteral("ResetDrops")}},
		{QStringLiteral("Playback"),
		 {QStringLiteral("Play"), QStringLiteral("Pause"), QStringLiteral("PlayPause"),
		  QStringLiteral("Restart"), QStringLiteral("Loop"), QStringLiteral("LoopOn"),
		  QStringLiteral("LoopOff")}},
		{QStringLiteral("List / Photos"),
		 {QStringLiteral("NextItem"), QStringLiteral("PreviousItem"), QStringLiteral("SelectIndex"),
		  QStringLiteral("NextPicture"), QStringLiteral("PreviousPicture"), QStringLiteral("AutoPlayNext"),
		  QStringLiteral("AutoPlayNextOn"), QStringLiteral("AutoPlayNextOff")}},
		{QStringLiteral("Audio"),
		 {QStringLiteral("Audio"), QStringLiteral("AudioOn"), QStringLiteral("AudioOff"),
		  QStringLiteral("SetVolume"), QStringLiteral("MasterAudio"), QStringLiteral("MasterAudioOn"),
		  QStringLiteral("MasterAudioOff"), QStringLiteral("SetMasterVolume"), QStringLiteral("AudioBus"),
		  QStringLiteral("AudioBusOn"), QStringLiteral("AudioBusOff")}},
		{QStringLiteral("Buses"),
		 {QStringLiteral("BusXAudio"), QStringLiteral("BusXAudioOn"), QStringLiteral("BusXAudioOff"),
		  QStringLiteral("BusXSendToMaster"), QStringLiteral("BusXSendToMasterOn"),
		  QStringLiteral("BusXSendToMasterOff"), QStringLiteral("BusXSolo"), QStringLiteral("BusXSoloOn"),
		  QStringLiteral("BusXSoloOff"), QStringLiteral("SetBusAVolume"), QStringLiteral("SetBusBVolume"),
		  QStringLiteral("SetBusCVolume"), QStringLiteral("SetBusDVolume"), QStringLiteral("SetBusEVolume"),
		  QStringLiteral("SetBusFVolume"), QStringLiteral("SetBusGVolume")}},
		{QStringLiteral("Title"),
		 {QStringLiteral("SetText"), QStringLiteral("SetImage"), QStringLiteral("TitleBeginAnimation"),
		  QStringLiteral("StartCountdown"), QStringLiteral("PauseCountdown"), QStringLiteral("StopCountdown")}},
		{QStringLiteral("PowerPoint"),
		 {QStringLiteral("NextSlide"), QStringLiteral("PreviousSlide"), QStringLiteral("SelectSlide"),
		  QStringLiteral("FirstSlide"), QStringLiteral("LastSlide"), QStringLiteral("ReloadSlides")}},
		{QStringLiteral("Raffle"), {QStringLiteral("RaffleDraw"), QStringLiteral("RaffleReset")}},
		{QStringLiteral("Scripting"),
		 {QStringLiteral("ScriptStart"), QStringLiteral("ScriptStop"), QStringLiteral("ScriptStopAll"),
		  QStringLiteral("ScriptStartDynamic"), QStringLiteral("ScriptStopDynamic")}},
		{QStringLiteral("Hidden Inputs"), {QStringLiteral("HideInput"), QStringLiteral("ShowInput")}},
		{QStringLiteral("Data Sources"),
		 {QStringLiteral("DataSourceNextRow"), QStringLiteral("DataSourcePreviousRow"),
		  QStringLiteral("DataSourceSelectRow")}},
		{QStringLiteral("Recording / Streaming"),
		 {QStringLiteral("StartStopRecording"), QStringLiteral("StartRecording"),
		  QStringLiteral("StopRecording"), QStringLiteral("StartStopStreaming"),
		  QStringLiteral("StartStreaming"), QStringLiteral("StopStreaming")}},
		{QStringLiteral("PTZ"),
		 {QStringLiteral("PTZMoveUp"), QStringLiteral("PTZMoveDown"), QStringLiteral("PTZMoveLeft"),
		  QStringLiteral("PTZMoveRight"), QStringLiteral("PTZMoveUpLeft"), QStringLiteral("PTZMoveUpRight"),
		  QStringLiteral("PTZMoveDownLeft"), QStringLiteral("PTZMoveDownRight"), QStringLiteral("PTZMoveStop"),
		  QStringLiteral("PTZZoomIn"), QStringLiteral("PTZZoomOut"), QStringLiteral("PTZZoomStop"),
		  QStringLiteral("PTZFocusNear"), QStringLiteral("PTZFocusFar"), QStringLiteral("PTZFocusStop"),
		  QStringLiteral("PTZFocusAuto"), QStringLiteral("PTZFocusManual"), QStringLiteral("PTZHome"),
		  QStringLiteral("PTZMoveToVirtualInputPosition")}},
	};
}

Usage usage(const QString &function)
{
	using U = Usage::InputUse;
	const QString f = function.toLower();
	const QString bus = QObject::tr("Bus: M, A..G");
	const QString busOnly = QObject::tr("Bus: A..G");
	const QString volume = QObject::tr("Volume 0-100");
	// "...On" / "...Off" / toggle, in words.
	const QString how = f.endsWith(QLatin1String("on"))	 ? QObject::tr("on")
			    : f.endsWith(QLatin1String("off")) ? QObject::tr("off")
							       : QObject::tr("on / off");
	auto is = [&f](std::initializer_list<const char *> names) {
		for (const char *n : names)
			if (f == QLatin1String(n))
				return true;
		return false;
	};
	auto family = [&f](const char *base) {
		const QString b = QLatin1String(base);
		return f == b || f == b + QLatin1String("on") || f == b + QLatin1String("off");
	};

	// Buses and Master
	if (family("busxsendtomaster"))
		return {U::None, busOnly, QObject::tr("Bus to the Master (its M button): %1").arg(how)};
	if (family("busxaudio"))
		return {U::None, bus, QObject::tr("Bus sound (M = the Master): %1").arg(how)};
	if (family("busxsolo"))
		return {U::None, busOnly, QObject::tr("Bus solo: %1").arg(how)};
	if (f.startsWith(QLatin1String("setbus")) && f.endsWith(QLatin1String("volume")))
		return {U::None, volume, QObject::tr("Volume of Bus %1").arg(function.mid(6, 1).toUpper())};
	if (f.startsWith(QLatin1String("bus")) && f.size() >= 9 && f.mid(4, 5) == QLatin1String("audio"))
		return {U::None, QString(), QObject::tr("Bus %1 sound: %2").arg(function.mid(3, 1).toUpper(), how)};
	if (family("masteraudio"))
		return {U::None, QString(), QObject::tr("Master sound: %1").arg(how)};
	if (f == QLatin1String("setmastervolume"))
		return {U::None, volume, QObject::tr("Master volume")};
	if (family("audiobus"))
		return {U::Required, QObject::tr("Buses: M, A..G (several: AB)"), QObject::tr("The input in a bus: %1").arg(how)};
	if (family("audio"))
		return {U::Required, QString(), QObject::tr("The input's sound: %1").arg(how)};
	if (f == QLatin1String("setvolume"))
		return {U::Required, volume, QObject::tr("The input's volume")};

	// Switching
	const TransitionEffect *effect = TransitionEffects::find(f);
	if (effect && !TransitionEffects::isStinger(*effect) && f != QLatin1String("fadetoblack") && f != QLatin1String("cut"))
		return {U::Optional, QString(), QObject::tr("This transition to the Preview (or to the Input, when chosen); Duration in ms")};
	if (f.startsWith(QLatin1String("stinger")) ||
	    is({"cut", "transition1", "transition2", "transition3", "transition4"}))
		return {U::Optional, QString(), QObject::tr("Transition to the Preview (or to the Input, when chosen)")};
	if (is({"cutdirect", "activeinput"}))
		return {U::Required, QString(), QObject::tr("The input straight to the Output (the Preview stays)")};
	if (f == QLatin1String("quickplay"))
		return {U::Required, QString(), QObject::tr("The input to the Output with a quick fade")};
	if (f == QLatin1String("previewinput"))
		return {U::Required, QString(), QObject::tr("The input to the Preview")};
	if (f == QLatin1String("fadetoblack"))
		return {U::None, QString(), QObject::tr("Fade to black: on / off")};
	if (f == QLatin1String("setfader"))
		return {U::None, QObject::tr("Position 0-255"), QObject::tr("The T-bar")};
	if (f == QLatin1String("overlayinputalloff"))
		return {U::None, QString(), QObject::tr("All overlays off")};
	if (f.startsWith(QLatin1String("overlayinput"))) {
		const QString n = function.mid(12, 1);
		if (f.endsWith(QLatin1String("out")) || f.endsWith(QLatin1String("off"))) {
			Usage u{U::Optional, QString(),
				f.endsWith(QLatin1String("out"))
					? QObject::tr("Overlay %1 out with its transition (an Input: only if that input is on it)").arg(n)
					: QObject::tr("Overlay %1 off at once, no transition (an Input: only if that input is on it)").arg(n)};
			u.anyInput = true;
			return u;
		}
		if (f.endsWith(QLatin1String("last")))
			return {U::None, QString(), QObject::tr("Overlay %1: the last input again, on / off").arg(n)};
		return {U::Required, QString(), QObject::tr("The input on Overlay %1%2").arg(n, f.endsWith(QLatin1String("in")) ? QString() : QObject::tr(", on / off"))};
	}
	if (f.startsWith(QLatin1String("setoutputfullscreen")) || f.startsWith(QLatin1String("setoutputfullsceen"))) {
		return {U::Optional, QStringLiteral("Input, Output, Preview, MultiView"),
			QObject::tr(
				"What Fullscreen %1 shows: the input (Value empty or Input), Output, Preview or MultiView")
				.arg(f.endsWith(QLatin1Char('2')) ? 2 : 1)};
	}
	if (family("fullscreen"))
		return {U::None, QString(), QObject::tr("Fullscreen output: %1").arg(how)};
	if (is({"resetdrops", "resetstatistics"}))
		return {U::None, QString(), QObject::tr("Frames lost (Drops) count again from zero")};

	// PowerPoint
	if (is({"nextslide", "previousslide", "firstslide", "lastslide"}))
		return {U::Optional, QString(), QObject::tr("PowerPoint: that slide (no Input: the one on air, else in Preview)")};
	if (f == QLatin1String("selectslide"))
		return {U::Optional, QObject::tr("Slide number (1 = the first)"), QObject::tr("PowerPoint: go to that slide")};
	if (f == QLatin1String("reloadslides"))
		return {U::Optional, QString(), QObject::tr("PowerPoint: read the file again (after saving it)")};

	// Media
	if (is({"play", "pause", "playpause", "restart"}))
		return {U::Required, QString(), QObject::tr("Play / pause the input's video")};
	if (family("loop"))
		return {U::Required, QString(), QObject::tr("The input's Loop: %1").arg(how)};
	if (is({"nextitem", "previousitem"}))
		return {U::Required, QString(), QObject::tr("Next / previous item of a List")};
	if (f == QLatin1String("selectindex"))
		return {U::Required, QObject::tr("Item number (1 = first)"), QObject::tr("An item of a List / Photos")};
	if (is({"nextpicture", "previouspicture"}))
		return {U::Required, QString(), QObject::tr("Next / previous photo")};
	if (family("autoplaynext"))
		return {U::Required, QString(), QObject::tr("A List's Auto Next: %1").arg(how)};

	// Titles, raffle, data
	if (f == QLatin1String("settext"))
		return {U::Required, QObject::tr("The text, or +=10 / -=10"),
			QObject::tr("The title's text (its first text field); += and -= change the number in it")};
	if (is({"scriptstart", "scriptstop"}))
		return {U::None, QObject::tr("Script name"), f == QLatin1String("scriptstart") ? QObject::tr("Starts a script (Settings > Scripting)")
												: QObject::tr("Stops a script"), true};
	if (f == QLatin1String("scriptstartdynamic"))
		return {U::None, QObject::tr("JavaScript code"), QObject::tr("Runs this code as a script")};
	if (f.startsWith(QLatin1String("scriptstop")))
		return {U::None, QString(), f == QLatin1String("scriptstopall") ? QObject::tr("Stops every script") : QObject::tr("Stops the dynamic script")};
	if (f == QLatin1String("setimage"))
		return {U::Required, QObject::tr("Image file"), QObject::tr("The title's picture")};
	if (f == QLatin1String("titlebeginanimation"))
		return {U::Required, QObject::tr("TransitionIn / TransitionOut / Change"), QObject::tr("Plays a title animation")};
	if (f.contains(QLatin1String("countdown")))
		return {U::Required, QString(), QObject::tr("The title's countdown")};
	if (f.startsWith(QLatin1String("raffle")))
		return {U::Required, QString(), f == QLatin1String("raffledraw") ? QObject::tr("Draws") : QObject::tr("Starts the raffle again")};
	if (f.startsWith(QLatin1String("datasource")))
		return {U::None, QObject::tr("Data source name[,table[,row]]"), QObject::tr("Data source row")};

	// Recording / streaming
	if (f.contains(QLatin1String("recording")))
		return {U::None, QString(), QObject::tr("Recording")};
	if (f.contains(QLatin1String("streaming")))
		return {U::None, QObject::tr("Channel 0-2 (empty = all)"), QObject::tr("Streaming")};

	// PTZ
	if (f.startsWith(QLatin1String("ptzmoveto")))
		return {U::Required, QObject::tr("Position name or number"), QObject::tr("The PTZ camera to a saved position")};
	if (f.startsWith(QLatin1String("ptz")))
		return {U::Required, QString(), QObject::tr("PTZ camera")};
	return {U::Optional, QObject::tr("(if the function uses one)"), QString()};
}

QByteArray functionsJson()
{
	QJsonArray groups;
	for (const auto &[group, names] : functionGroups()) {
		QJsonArray functions;
		for (const QString &name : names) {
			const Usage u = usage(name);
			functions.append(QJsonObject{
				{QStringLiteral("name"), name},
				{QStringLiteral("input"), u.input == Usage::InputUse::None       ? QStringLiteral("none")
							  : u.input == Usage::InputUse::Optional ? QStringLiteral("optional")
												 : QStringLiteral("required")},
				{QStringLiteral("value"), u.value},
				{QStringLiteral("text"), u.text},
			});
		}
		groups.append(QJsonObject{{QStringLiteral("group"), group}, {QStringLiteral("functions"), functions}});
	}
	return QJsonDocument(groups).toJson(QJsonDocument::Compact);
}

} // namespace ApiFunctions
