#pragma once

#include <QColor>
#include <QFrame>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <functional>

#include <QKeySequence>
#include <vector>

class Connection;
class FormPage;
class QLabel;
class QVBoxLayout;
struct ControllerInput;

// An obsMix input as a widget remembers it: the key finds it while it exists, the title after obsMix
// was reopened (keys are per input, titles are what the operator sees).
struct InputRef {
	QString key, title; // key "#3": whatever input is number 3 now (State::find)

	bool isEmpty() const { return key.isEmpty() && title.isEmpty(); }
	QString apiValue(const Connection *c) const; // what goes in Input=
	const ControllerInput *resolve(const Connection *c) const;
	QJsonObject save() const;
	static InputRef load(const QJsonValue &v);
};

using ApplyList = std::vector<std::function<void()>>;

// A widget on the controller's page, drawn like an obsMix input tile: a coloured header with its name
// (green in Preview, red on air when it follows an input) over a dark card. In edit mode a cover on top
// takes the mouse: drag to move, the corner to resize, double click for its properties.
class ControlWidget : public QFrame {
	Q_OBJECT

public:
	enum class Kind { Button, Text, Label, Score, Timer, Volume, TBar, List, Inputs, MediaList, Return };
	static const std::vector<Kind> &kinds();
	static QString kindName(Kind kind);
	static QString kindId(Kind kind);
	static bool kindFromId(const QString &id, Kind *kind);
	static ControlWidget *create(Kind kind, Connection *connection, QWidget *parent);

	Kind kind() const { return widgetKind; }
	QString id() const { return widgetId; } // stays with the widget (saved): Stream Deck keys find it by this

	// Stream Deck (DeckServer, the plugin's "obsMix Controller" action): what a key can do with this widget
	// (id, name), and doing it. Empty: no key for it.
	struct DeckAction {
		QString id, name;
	};
	virtual QVector<DeckAction> deckActions() const { return {}; }
	virtual void deckPress(const QString &action) { Q_UNUSED(action); }
	// A Stream Deck key linked to this widget from the Controller (Properties > Stream Deck key > Find), as
	// obsMix's Shortcuts do: "<device>:<column>,<row>" and "Key 5 (Stream Deck)"; empty = none.
	QString deckKey() const { return linkedKey; }
	// A keyboard key that presses it too (in the Controller's window, not while typing in a text box).
	QKeySequence keyboardKey() const;
	void setKeyboardKey(const QKeySequence &key);
	QString deckKeyLabel() const { return linkedLabel; }
	void clearDeckKey();
	// While a Find waits, the next Stream Deck key pressed goes to it (DeckServer asks).
	using DeckFinder = std::function<void(const QString &key, const QString &label)>;
	static void setDeckFinder(DeckFinder finder);
	static const DeckFinder &deckFinder();
	int tallyState() const { return std::max(0, tallyShown); }
	QString caption() const { return name; }
	void setCaption(const QString &text);

	QJsonObject save() const;
	void load(const QJsonObject &o);
	virtual QSize defaultSize() const { return {220, 120}; }
	// A Button shows its name on itself: no name bar, and no option for one.
	virtual bool offersNameBar() const { return true; }
	// The name bar on top (a Button shows its name on itself and has none by default).
	void setHeaderShown(bool on);
	bool headerShown() const { return showHeader; }
	// Without the box: no card, no name bar, only the control on the page (a knob, a row of buttons).
	void setBoxless(bool on);
	bool boxless() const { return noBox; }

	// Properties window: the common rows (name, colour) then the widget's own; `apply` runs on OK.
	// More pages (left menu of the Properties window) asked by the widget: title + page.
	using PageList = QVector<QPair<QString, FormPage *>>;
	void buildProperties(FormPage *page, ApplyList &apply, PageList &more);

	void setEditing(bool on);
	bool editing() const { return editMode; }
	void setSelected(bool on);

signals:
	void moveRequested(ControlWidget *w, const QPoint &globalStart, bool resize);
	void dragMoved(const QPoint &globalPos);
	void dragEnded();
	void propertiesRequested(ControlWidget *w);
	void duplicateRequested(ControlWidget *w);
	void removeRequested(ControlWidget *w);
	void menuRequested(ControlWidget *w, const QPoint &globalPos);
	void changed(); // something saved changed (the page is saved again)

protected:
	ControlWidget(Kind kind, Connection *connection, QWidget *parent);

	virtual void saveOwn(QJsonObject &o) const = 0;
	virtual void loadOwn(const QJsonObject &o) = 0;
	virtual void ownProperties(FormPage *page, ApplyList &apply) = 0;
	virtual void refresh() {} // obsMix's state changed
	// The input whose tally colours the header (none: the widget's own colour).
	virtual InputRef tallyInput() const { return {}; }
	// The tally the widget shows (a Button lit only on air drops Preview): 2 on air, 1 Preview, 0 neither.
	virtual int litTally(int tally) const { return tally; }
	virtual void boxlessChanged() {} // the widget shows its name some other way, if it wants

	QVBoxLayout *bodyLayout() const { return content; }
	Connection *connection;

	void resizeEvent(QResizeEvent *event) override;

private:
	void applyLook();

	Kind widgetKind;
	QString widgetId;
	QString name;
	QColor colour;
	QWidget *header;
	QLabel *nameLabel;
	QVBoxLayout *content;
	QWidget *cover;
	bool showHeader = true;
	bool noBox = false;
	bool editMode = false;
	bool selected = false;
	int tallyShown = -1;
	QString linkedKey, linkedLabel;
	class QShortcut *keyShortcut = nullptr;

protected:
	// A page of its own in the Properties window (e.g. a Button's "When pressed"), while it is being built.
	FormPage *addPropertiesPage(const QString &title);
	QColor customColour() const { return colour; } // invalid: the default look
	// For widgets that colour more than the header (a Button): 2 on air, 1 Preview, 0 neither.
	int tallyNow() const { return tallyShown; }
	virtual void tallyChanged() {}

private:
	QColor headerColourShown;
	PageList *pagesBeingBuilt = nullptr;
};
