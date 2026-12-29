// The transition buttons' effects (docs/36): which effect each button runs, Stinger 1-4 (a video or a title each),
// and the API's Fade / Zoom / CubeZoom / Stinger1... run even when no button has that effect.

#include "Engine.hpp"
#include "Stinger.hpp"
#include "TitleAnim.hpp"
#include "MediaProbe.hpp"

#include <thread>

namespace {
constexpr uint32_t ProgramChannel = 0; // as Engine.cpp: the Output's libobs channel
}

void Engine::setSlotType(int i, const QString &effectName)
{
	if (i < 0 || i >= TransitionSlotCount)
		return;
	const TransitionEffect *effect = TransitionEffects::find(effectName);
	if (!effect)
		effect = &TransitionEffects::list().front();

	TransitionSlot &s = transitionSlots[size_t(i)];
	const int bank = TransitionEffects::stingerIndex(QString::fromLatin1(effect->name));
	if (bank >= 0) {
		s.stinger = stingerBanks[size_t(bank)];
		s.stingerLengthMs = stingerBankLengths[size_t(bank)];
	}
	OBSSourceAutoRelease fresh = TransitionEffects::create(*effect, QStringLiteral("Transition %1").arg(i + 1),
							       resolvedStingerSettings(s.stinger));
	if (!fresh)
		return;

	// The button on air keeps the picture: the new transition takes over what the old one showed.
	if (s.transition && s.transition == activeTransition) {
		obs_transition_set(fresh, programInput ? programInput->sceneSource() : nullptr);
		obs_set_output_source(ProgramChannel, fresh);
		activeTransition = fresh;
	}

	s.typeId = QString::fromLatin1(effect->name);
	s.label = QString::fromLatin1(effect->label);
	s.transition = std::move(fresh);
	emit stateChanged();
}

void Engine::setSlotDuration(int i, int durationMs)
{
	if (i < 0 || i >= TransitionSlotCount)
		return;
	transitionSlots[size_t(i)].durationMs = durationMs;
	emit stateChanged();
}

void Engine::setStingerBank(int number, const StingerSettings &settings)
{
	if (number < 0 || number >= int(stingerBanks.size())) {
		return;
	}
	const bool sameFile = stingerBanks[size_t(number)].path == settings.path;
	stingerBanks[size_t(number)] = settings;
	if (!sameFile)
		stingerBankLengths[size_t(number)] = -1;
	effectTransitions.erase(QStringLiteral("Stinger%1").arg(number + 1)); // the API's: made again when run
	// The buttons that run it: their transition again (emptied: back to Fade).
	for (int i = 0; i < TransitionSlotCount; i++) {
		if (TransitionEffects::stingerIndex(transitionSlots[size_t(i)].typeId) == number) {
			setSlotType(i, settings.path.isEmpty() ? QStringLiteral("Fade")
							       : transitionSlots[size_t(i)].typeId);
		}
	}
	emit stateChanged();
	if (sameFile || settings.path.isEmpty()) {
		return;
	}
	// How long it runs (a video's length, a title's TransitionIn + Out): read off the GUI thread.
	std::thread([alive = engineAlive, engine = this, number, path = settings.path] {
		qint64 length = -1;
		if (Stinger::isTitle(path)) {
			Title::Document doc;
			QString error;
			if (Title::load(path, &doc, &error)) {
				const TitleAnim::Plan plan(doc);
				length = qint64(std::lround((plan.inLength() + plan.outLength()) * 1000.0));
			}
		} else {
			length = MediaProbe::durationMs(path);
		}
		if (!alive->load())
			return;
		QMetaObject::invokeMethod(
			engine,
			[engine, number, path, length] {
				if (engine->stingerBanks[size_t(number)].path != path) {
					return;
				}
				engine->stingerBankLengths[size_t(number)] = length;
				for (auto &slot : engine->transitionSlots) {
					if (TransitionEffects::stingerIndex(slot.typeId) == number) {
						slot.stingerLengthMs = length;
					}
				}
				emit engine->stateChanged();
			},
			Qt::QueuedConnection);
	}).detach();
}

// A button's stinger (older projects, the API's StingerSettings): the Stinger it runs, or its own number's.
void Engine::setSlotStinger(int i, const StingerSettings &settings)
{
	if (i < 0 || i >= TransitionSlotCount) {
		return;
	}
	int bank = TransitionEffects::stingerIndex(transitionSlots[size_t(i)].typeId);
	if (bank < 0) {
		bank = i;
	}
	setStingerBank(bank, settings);
	setSlotType(i, bank == 0 ? QStringLiteral("Stinger") : QStringLiteral("Stinger%1").arg(bank + 1));
}

void Engine::removeSlotStinger(int i)
{
	if (i < 0 || i >= TransitionSlotCount)
		return;
	// The Stinger it runs (or its own number's, as setSlotStinger) emptied: the buttons running it go to Fade.
	TransitionSlot &s = transitionSlots[size_t(i)];
	int bank = TransitionEffects::stingerIndex(s.typeId);
	if (bank < 0)
		bank = i;
	s.stinger = {};
	s.stingerLengthMs = -1;
	setStingerBank(bank, {});
}

int Engine::slotRunMs(int i) const
{
	const TransitionSlot &s = transitionSlots[size_t(i)];
	if (TransitionEffects::stingerIndex(s.typeId) >= 0 &&
	    s.stingerLengthMs > 0) { // a video: plus a quarter second, as OBS's
		return int(s.stingerLengthMs) + (Stinger::isTitle(s.stinger.path) ? 0 : 250);
	}
	return s.durationMs;
}

void Engine::transitionEffect(const QString &effectName, int durationMs)
{
	if (!previewInput || tbarRunning)
		return;
	const TransitionEffect *effect = TransitionEffects::find(effectName);
	if (!effect)
		return;
	// Stinger1..4: that Stinger, run by any button or none.
	const int bank = TransitionEffects::stingerIndex(effectName);
	if (bank >= 0) {
		const StingerSettings &settings = stingerBanks[size_t(bank)];
		if (settings.path.isEmpty()) {
			return;
		}
		const QString key = QStringLiteral("Stinger%1").arg(bank + 1);
		const StingerSettings resolved = resolvedStingerSettings(settings);
		OBSSourceAutoRelease &transition = effectTransitions[key];
		if (!transition) {
			transition = TransitionEffects::create(*effect, key, resolved);
		}
		if (!transition) {
			return;
		}
		Stinger::setTitleValues(transition, resolved.values);
		int ms = int(stingerBankLengths[size_t(bank)]);
		if (ms <= 0) {
			ms = std::max(1000, settings.pointMs + 500); // its length not read yet
		}
		if (!Stinger::isTitle(settings.path)) {
			ms += 250;
		}
		Input *dest = previewInput;
		runTransition(transition, ms, dest);
		finishSwap(dest, ms);
		return;
	}
	// A button with that effect: that button (its duration and, for a stinger, its video).
	for (int s = 0; s < TransitionSlotCount; s++)
		if (transitionSlots[size_t(s)].typeId == QLatin1String(effect->name)) {
			if (durationMs > 0 && !TransitionEffects::isStinger(*effect)) {
				Input *dest = previewInput;
				runTransition(transitionSlots[size_t(s)].transition, durationMs, dest);
				finishSwap(dest, durationMs);
			} else {
				transition(s);
			}
			return;
		}
	if (TransitionEffects::isStinger(*effect))
		return; // a stinger needs its video: only from a button
	OBSSourceAutoRelease &tr = effectTransitions[QString::fromLatin1(effect->name)];
	if (!tr)
		tr = TransitionEffects::create(*effect, QStringLiteral("API %1").arg(QLatin1String(effect->label)));
	if (!tr)
		return;
	const int ms = durationMs > 0 ? durationMs : 1000;
	Input *dest = previewInput;
	runTransition(tr, ms, dest);
	finishSwap(dest, ms);
}
