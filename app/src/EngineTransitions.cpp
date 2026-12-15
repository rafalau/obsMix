// The transition buttons' effects (docs/36): which effect each button runs, a stinger's video, and the
// API's Fade / Zoom / CubeZoom... run even when no button has that effect.

#include "Engine.hpp"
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
	OBSSourceAutoRelease fresh =
		TransitionEffects::create(*effect, QStringLiteral("Transition %1").arg(i + 1), s.stinger);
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

void Engine::setSlotStinger(int i, const StingerSettings &stinger)
{
	if (i < 0 || i >= TransitionSlotCount)
		return;
	TransitionSlot &s = transitionSlots[size_t(i)];
	const bool sameFile = s.stinger.path == stinger.path;
	s.stinger = stinger;
	if (!sameFile)
		s.stingerLengthMs = -1;
	setSlotType(i, QStringLiteral("Stinger"));
	if (sameFile || stinger.path.isEmpty())
		return;
	// The video's length decides how long the button runs: read it off the GUI thread.
	std::thread([alive = engineAlive, engine = this, i, path = stinger.path] {
		const qint64 length = MediaProbe::durationMs(path);
		if (!alive->load())
			return;
		QMetaObject::invokeMethod(
			engine,
			[engine, i, path, length] {
				TransitionSlot &s = engine->transitionSlots[size_t(i)];
				if (s.stinger.path == path) {
					s.stingerLengthMs = length;
					emit engine->stateChanged();
				}
			},
			Qt::QueuedConnection);
	}).detach();
}

void Engine::removeSlotStinger(int i)
{
	if (i < 0 || i >= TransitionSlotCount)
		return;
	TransitionSlot &s = transitionSlots[size_t(i)];
	s.stinger = {};
	s.stingerLengthMs = -1;
	if (s.typeId == QLatin1String("Stinger"))
		setSlotType(i, QStringLiteral("Fade"));
	else
		emit stateChanged();
}

int Engine::slotRunMs(int i) const
{
	const TransitionSlot &s = transitionSlots[size_t(i)];
	if (s.typeId == QLatin1String("Stinger") && s.stingerLengthMs > 0)
		return int(s.stingerLengthMs) + 250; // as OBS's stinger: its video plus a quarter second
	return s.durationMs;
}

void Engine::transitionEffect(const QString &effectName, int durationMs)
{
	if (!previewInput || tbarRunning)
		return;
	const TransitionEffect *effect = TransitionEffects::find(effectName);
	if (!effect)
		return;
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
