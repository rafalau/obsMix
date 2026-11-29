#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>

#include <deque>

class Engine;
struct Input;
struct InputTrigger;

// Runs the inputs' triggers (Input Settings > Triggers, docs/35): Engine::inputEvent -> each trigger
// of that input for that event runs its API function (ApiFunctions, as a shortcut does), after its
// delay, on the interface thread. Never inside the cut / overlay that caused it (always queued).
// Triggers firing each other in a circle are stopped: at most 30 runs in any 2 seconds.
class InputTriggers : public QObject {
	Q_OBJECT

public:
	explicit InputTriggers(Engine *engine, QObject *parent = nullptr);
	~InputTriggers() override;
	static InputTriggers *instance() { return current; }

	// The events, in the order the editor lists them; which ones `input` can have.
	static QStringList events();
	static QString eventText(const QString &event); // "goes to the Output"...
	// Runs one now (the editor's Test); false + why when the function failed.
	bool run(const Input *owner, const InputTrigger &trigger, QString *error = nullptr);

private:
	void onEvent(Input *input, const QString &event);

	static InputTriggers *current;
	Engine *engine;
	std::deque<qint64> recentRuns; // ms since epoch, for the circle guard
};
