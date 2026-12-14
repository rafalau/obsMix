#include "InputTriggers.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"

#include <obs-module.h>

#include <QMap>
#include <QPointer>
#include <QTimer>

namespace {
constexpr int GuardWindowMs = 2000;
constexpr int GuardMaxRuns = 30;
} // namespace

InputTriggers *InputTriggers::current = nullptr;

InputTriggers::~InputTriggers()
{
	if (current == this)
		current = nullptr;
}

InputTriggers::InputTriggers(Engine *engine, QObject *parent) : QObject(parent), engine(engine)
{
	current = this;
	connect(engine, &Engine::inputEvent, this, &InputTriggers::onEvent);
}

QStringList InputTriggers::events()
{
	QStringList list{QStringLiteral("OnTransitionIn"), QStringLiteral("OnTransitionOut"), QStringLiteral("OnCompletion")};
	for (int i = 1; i <= 4; i++)
		list << QStringLiteral("OnOverlay%1In").arg(i) << QStringLiteral("OnOverlay%1Out").arg(i);
	return list;
}

QString InputTriggers::eventText(const QString &event)
{
	if (event == QLatin1String("OnTransitionIn"))
		return tr("goes to the Output");
	if (event == QLatin1String("OnTransitionOut"))
		return tr("leaves the Output");
	if (event == QLatin1String("OnCompletion"))
		return tr("video ends (List: the last item)");
	if (event.startsWith(QLatin1String("OnOverlay")) && event.size() >= 11) {
		const QString n = event.mid(9, 1);
		return event.endsWith(QLatin1String("In")) ? tr("goes on Overlay %1").arg(n) : tr("leaves Overlay %1").arg(n);
	}
	return event;
}

bool InputTriggers::run(const Input *owner, const InputTrigger &t, QString *error)
{
	QMap<QString, QString> params;
	// "(this input)" is the trigger's own input - except for a function where no Input means
	// "whatever is there" (OverlayInputXOut / Off).
	const bool own = owner && !ApiFunctions::usage(t.function).anyInput;
	const QString input = t.input.isEmpty() && own ? owner->key : t.input;
	if (!input.isEmpty())
		params.insert(QStringLiteral("Input"), input);
	if (!t.value.isEmpty())
		params.insert(QStringLiteral("Value"), t.value);
	const ApiFunctions::Result result = ApiFunctions::run(engine, t.function, params);
	blog(result.ok ? LOG_INFO : LOG_WARNING, "[obsMix trigger] '%s' %s: %s %s: %s",
	     owner ? owner->name.toUtf8().constData() : "", t.event.toUtf8().constData(), t.function.toUtf8().constData(),
	     t.value.toUtf8().constData(), result.text.toUtf8().constData());
	if (!result.ok && error)
		*error = result.text;
	return result.ok;
}

void InputTriggers::onEvent(Input *input, const QString &event)
{
	if (!input || input->triggers.isEmpty())
		return;
	const QString ownerKey = input->key;
	for (const InputTrigger &t : input->triggers) {
		if (t.event != event)
			continue;
		// Always later, never inside the cut / overlay change that caused it.
		QTimer::singleShot(std::max(0, t.delayMs), this, [this, ownerKey, t] {
			const qint64 now = QDateTime::currentMSecsSinceEpoch();
			while (!recentRuns.empty() && now - recentRuns.front() > GuardWindowMs)
				recentRuns.pop_front();
			if (int(recentRuns.size()) >= GuardMaxRuns) {
				blog(LOG_WARNING, "[obsMix trigger] %s %s not run: triggers are firing each other in a circle",
				     t.event.toUtf8().constData(), t.function.toUtf8().constData());
				return;
			}
			recentRuns.push_back(now);
			const Input *owner = nullptr;
			for (const auto &in : engine->inputs())
				if (in->key == ownerKey)
					owner = in.get();
			if (owner) // removed in the meantime: nothing to do
				run(owner, t);
		});
	}
}
