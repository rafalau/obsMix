#pragma once

class QLabel;

#include "ControlWidget.hpp"

#include <QJsonArray>
#include <QString>
#include <QVector>

class QComboBox;
class QWidget;

// Choosers for the properties windows, filled from what obsMix has now.
namespace Pickers {

// The inputs (number and title); titlesOnly: only Title inputs. One that is gone stays in the list, marked.
QComboBox *input(Connection *c, const InputRef &current, bool titlesOnly, bool allowNone, QWidget *parent);
InputRef pickedInput(const QComboBox *box);
// A title's text fields, refilled when the input changes; typing a name is allowed.
QComboBox *field(Connection *c, QComboBox *inputBox, const QString &current, QWidget *parent);
QString pickedField(const QComboBox *box);
// obsMix's API functions by group (GET /api/functions); typing a name is allowed.
QComboBox *function(Connection *c, const QString &current, QWidget *parent);
QString pickedFunction(const QComboBox *box);

} // namespace Pickers

// One API call a button makes (docs/15): Function, Input, Value, a title's field, then a wait.
struct ControllerAction {
	QString function;
	InputRef input;
	QString value;
	QString field; // SelectedName
	int delayMs = 0; // waited before this one

	QJsonObject save() const;
	static ControllerAction load(const QJsonValue &v);
};

// A grey line at the top of a Properties page saying what the page is for.
QLabel *pageIntro(const QString &text, QWidget *parent);

namespace Actions {
void run(Connection *c, const QVector<ControllerAction> &actions);
QJsonArray save(const QVector<ControllerAction> &actions);
QVector<ControllerAction> load(const QJsonValue &v);
// "When pressed": one row per action and "+ Add another action"; the result is read on OK.
QWidget *editor(Connection *c, const QVector<ControllerAction> &actions, std::function<QVector<ControllerAction>()> *read,
		QWidget *parent);
} // namespace Actions

// The widget kinds (Widgets*.cpp).
ControlWidget *makeButtonWidget(Connection *c, QWidget *parent);
ControlWidget *makeTextWidget(Connection *c, QWidget *parent);
ControlWidget *makeLabelWidget(Connection *c, QWidget *parent);
ControlWidget *makeScoreWidget(Connection *c, QWidget *parent);
ControlWidget *makeTimerWidget(Connection *c, QWidget *parent);
ControlWidget *makeVolumeWidget(Connection *c, QWidget *parent);
ControlWidget *makeTBarWidget(Connection *c, QWidget *parent);
ControlWidget *makeListWidget(Connection *c, QWidget *parent);
ControlWidget *makeInputsWidget(Connection *c, QWidget *parent);
ControlWidget *makeMediaListWidget(Connection *c, QWidget *parent);
ControlWidget *makeReturnWidget(Connection *c, QWidget *parent);
