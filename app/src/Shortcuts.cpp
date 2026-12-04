#include "Shortcuts.hpp"
#include "FunctionPicker.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "Theme.hpp"
#include "TitleDesigner.hpp"
#include "Widgets.hpp"

#include <obs.h>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTextEdit>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

Shortcuts *Shortcuts::current = nullptr;

namespace {

// Typing goes to the text box, not to a shortcut (a "1" in a title's text must not cut).
bool typing(QWidget *focus)
{
	if (!focus)
		return false;
	if (qobject_cast<QLineEdit *>(focus) || qobject_cast<QTextEdit *>(focus) || qobject_cast<QPlainTextEdit *>(focus) ||
	    qobject_cast<QAbstractSpinBox *>(focus) || qobject_cast<QKeySequenceEdit *>(focus))
		return true;
	if (auto *combo = qobject_cast<QComboBox *>(focus))
		return combo->isEditable();
	return false;
}

QString inputLabel(Engine *engine, const QString &input)
{
	if (input.isEmpty())
		return QString();
	if (input == QLatin1String("0"))
		return QObject::tr("Preview");
	if (input == QLatin1String("-1"))
		return QObject::tr("Output");
	for (const auto &in : engine->inputs())
		if (in->key == input)
			return QStringLiteral("%1  %2").arg(engine->numberOf(in.get())).arg(in->name);
	return QObject::tr("(input removed)");
}

// The shortcut's trigger, one field for everything: click it, then use a keyboard key, a MIDI button / fader
// or a Stream Deck key (obsMix Shortcut action). It keeps the last thing that came in: pressed and held,
// the press; pressed and let go, the release (hold to talk: one shortcut on the press, one on the release).
// It listens until it is clicked again or something else is clicked.
class TriggerField : public QPushButton {
public:
	TriggerField(Shortcuts *shortcuts, const Shortcut &start, QWidget *parent) : QPushButton(parent), shortcuts(shortcuts)
	{
		trigger = start;
		setCheckable(true);
		setFocusPolicy(Qt::StrongFocus);
		setMinimumHeight(44);
		connect(this, &QPushButton::toggled, this, [this](bool on) {
			this->shortcuts->setLearning(on);
			this->shortcuts->setDeckFinding(on);
			refresh();
		});
		connect(shortcuts, &Shortcuts::learned, this, [this](const MidiInput::Message &m) {
			if (!isChecked())
				return;
			clearTrigger();
			trigger.midiPort = m.port;
			trigger.midiKind = m.kind;
			trigger.midiChannel = m.channel;
			trigger.midiNumber = m.number;
			trigger.onRelease = Shortcuts::isRelease(m);
			refresh();
		});
		connect(shortcuts, &Shortcuts::deckFound, this, [this](const QString &key, const QString &label, bool released) {
			if (!isChecked())
				return;
			clearTrigger();
			trigger.deckKey = key;
			trigger.deckLabel = label;
			trigger.onRelease = released;
			refresh();
		});
		refresh();
	}

	~TriggerField() override { stop(); }

	// Only the trigger's fields (key, MIDI, Stream Deck, onRelease) are used.
	const Shortcut &value() const { return trigger; }
	bool empty() const { return trigger.key.isEmpty() && !trigger.midiKind && trigger.deckKey.isEmpty(); }
	void stop() { setChecked(false); }
	void clear()
	{
		clearTrigger();
		trigger.onRelease = false;
		refresh();
	}

protected:
	bool event(QEvent *e) override
	{
		// While listening, every key is the shortcut's: Tab, Enter, Esc and Space too.
		if (isChecked() && (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease)) {
			auto *k = static_cast<QKeyEvent *>(e);
			const int key = k->key();
			const bool modifier = key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt ||
					      key == Qt::Key_Meta || key == Qt::Key_unknown;
			if (!k->isAutoRepeat() && !modifier) {
				if (e->type() == QEvent::KeyPress) {
					clearTrigger();
					trigger.key = QKeySequence(k->keyCombination());
					trigger.onRelease = false;
					pressedKey = key;
					refresh();
				} else if (key == pressedKey) {
					trigger.onRelease = true;
					refresh();
				}
			}
			e->accept();
			return true;
		}
		return QPushButton::event(e);
	}

	void focusOutEvent(QFocusEvent *e) override
	{
		stop();
		QPushButton::focusOutEvent(e);
	}

private:
	void clearTrigger()
	{
		trigger.key = QKeySequence();
		trigger.midiKind = 0;
		trigger.midiPort.clear();
		trigger.deckKey.clear();
		trigger.deckLabel.clear();
	}

	void refresh()
	{
		const QString text = Shortcuts::triggerText(trigger);
		if (isChecked())
			setText(text.isEmpty() ? tr("Press a key, a MIDI button or a Stream Deck key... (click to stop)")
					       : text + QStringLiteral("   -   ") + tr("listening (click to stop)"));
		else
			setText(text.isEmpty() ? tr("(none) - click, then press a key, a MIDI button or a Stream Deck key") : text);
	}

	Shortcuts *shortcuts;
	Shortcut trigger;
	int pressedKey = 0;
};

// Add / edit one shortcut: the trigger (one field), the function, the input and the value.
class ShortcutEditor : public QDialog {
public:
	ShortcutEditor(Engine *engine, Shortcuts *shortcuts, const Shortcut &start, QWidget *parent)
		: QDialog(parent), engine(engine), shortcuts(shortcuts)
	{
		setWindowTitle(tr("Shortcut"));
		setStyleSheet(Theme::styleSheet());
		auto *l = new QVBoxLayout(this);
		auto *form = new QFormLayout;
		auto *triggerRow = new QHBoxLayout;
		trigger = new TriggerField(shortcuts, start, this);
		auto *clear = new QPushButton(tr("Clear"), this);
		triggerRow->addWidget(trigger, 1);
		triggerRow->addWidget(clear);
		form->addRow(tr("Shortcut"), triggerRow);
		auto *how = new QLabel(tr("Click the field and use the key: let go, it keeps the release; to keep the press, hold the key "
					  "and click the field again. Hold to talk: one shortcut on the press (AudioOn), one on the "
					  "release (AudioOff)."),
				       this);
		how->setWordWrap(true);
		how->setStyleSheet(QStringLiteral("color: #9AA5B1;"));
		form->addRow(QString(), how);
		connect(clear, &QPushButton::clicked, this, [this] {
			trigger->stop();
			trigger->clear();
		});
		function = new FunctionPicker(start.function, this);
		form->addRow(tr("Function"), function);
		auto *does = new QLabel(this);
		does->setWordWrap(true);
		does->setStyleSheet(QStringLiteral("color: #7EC8FF;"));
		form->addRow(QString(), does);
		input = new QComboBox(this);
		input->addItem(tr("(none)"), QString());
		input->addItem(tr("Preview"), QStringLiteral("0"));
		input->addItem(tr("Output"), QStringLiteral("-1"));
		for (const auto &in : engine->inputs())
			input->addItem(QStringLiteral("%1  %2").arg(engine->numberOf(in.get())).arg(in->name), in->key);
		input->setCurrentIndex(std::max(0, input->findData(start.input)));
		form->addRow(tr("Input"), input);
		value = new QLineEdit(start.value, this);
		form->addRow(tr("Value"), value);
		// Input and Value only when the function uses them.
		auto showUsage = [this, form, does] {
			const ApiFunctions::Usage u = ApiFunctions::usage(function->function());
			does->setText(function->function().isEmpty() ? tr("Choose a function in the list.") : u.text);
			form->setRowVisible(input, u.input != ApiFunctions::Usage::InputUse::None);
			form->setRowVisible(value, !u.value.isEmpty());
			value->setPlaceholderText(u.value);
		};
		showUsage();
		connect(function, &FunctionPicker::changed, this, showUsage);
		picture = new QCheckBox(tr("The Stream Deck key shows the input's live picture (tally as a red / green border)"), this);
		picture->setChecked(start.deckPicture);
		form->addRow(tr("Key shows"), picture);
		description = new QLineEdit(start.description, this);
		description->setPlaceholderText(tr("Optional: your own note to find it in the list"));
		form->addRow(tr("Description"), description);
		l->addLayout(form);

		auto *buttons = new QHBoxLayout;
		auto *test = new QPushButton(tr("Test"), this);
		buttons->addWidget(test);
		buttons->addStretch();
		auto *ok = new QPushButton(tr("OK"), this);
		auto *cancel = new QPushButton(tr("Cancel"), this);
		ok->setAutoDefault(false);
		cancel->setAutoDefault(false);
		test->setAutoDefault(false);
		buttons->addWidget(ok);
		buttons->addWidget(cancel);
		l->addLayout(buttons);
		connect(test, &QPushButton::clicked, this, [this] {
			QString error;
			if (!this->shortcuts->run(result(), &error))
				showMessage(this, tr("Shortcut"), error);
		});
		connect(ok, &QPushButton::clicked, this, [this] {
			trigger->stop();
			if (function->function().isEmpty()) {
				showMessage(this, tr("Shortcut"), tr("Choose a function in the list."));
				return;
			}
			if (trigger->empty()) {
				showMessage(this, tr("Shortcut"), tr("Click the Shortcut field, then press a key, a MIDI button or a Stream Deck key."));
				return;
			}
			accept();
		});
		connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		resize(760, 600);
		if (trigger->empty())
			QTimer::singleShot(0, trigger, [t = trigger] {
				t->setFocus();
				t->setChecked(true); // a new shortcut listens at once
			});
	}

	Shortcut result() const
	{
		Shortcut s = trigger->value();
		s.function = function->function();
		const ApiFunctions::Usage u = ApiFunctions::usage(s.function);
		s.input = u.input == ApiFunctions::Usage::InputUse::None ? QString() : input->currentData().toString();
		s.value = u.value.isEmpty() ? QString() : value->text().trimmed();
		s.description = description->text().trimmed();
		s.deckPicture = picture->isChecked();
		return s;
	}

private:
	Engine *engine;
	Shortcuts *shortcuts;
	TriggerField *trigger = nullptr;
	QCheckBox *picture = nullptr;
	FunctionPicker *function = nullptr;
	QComboBox *input = nullptr;
	QLineEdit *value = nullptr;
	QLineEdit *description = nullptr;
};

// The list: Key, Function, Input, Value; Add, Edit, Remove.
class ShortcutsWindow : public QDialog {
public:
	ShortcutsWindow(Engine *engine, Shortcuts *shortcuts, QWidget *parent) : QDialog(parent), engine(engine), shortcuts(shortcuts)
	{
		setWindowTitle(tr("Shortcuts"));
		setStyleSheet(Theme::styleSheet() + QStringLiteral("QTreeWidget { background: #0A0F14; border: 1px solid #404B56; }"));
		auto *l = new QVBoxLayout(this);
		tree = new QTreeWidget(this);
		tree->setColumnCount(5);
		tree->setHeaderLabels({tr("Shortcut"), tr("Function"), tr("Input"), tr("Value"), tr("Description")});
		tree->setRootIsDecorated(false);
		tree->header()->setSectionResizeMode(QHeaderView::Stretch);
		l->addWidget(tree, 1);
		auto *buttons = new QHBoxLayout;
		auto *add = new QPushButton(tr("Add"), this);
		auto *editButton = new QPushButton(tr("Edit"), this);
		auto *remove = new QPushButton(tr("Remove"), this);
		auto *close = new QPushButton(tr("Close"), this);
		buttons->addWidget(add);
		buttons->addWidget(editButton);
		buttons->addWidget(remove);
		buttons->addStretch();
		buttons->addWidget(close);
		l->addLayout(buttons);
		connect(add, &QPushButton::clicked, this, [this] { edit(-1); });
		connect(editButton, &QPushButton::clicked, this, [this] { edit(tree->indexOfTopLevelItem(tree->currentItem())); });
		connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) { edit(tree->indexOfTopLevelItem(item)); });
		connect(remove, &QPushButton::clicked, this, [this] {
			const int row = tree->indexOfTopLevelItem(tree->currentItem());
			if (row < 0)
				return;
			QVector<Shortcut> list = this->shortcuts->list();
			list.removeAt(row);
			this->shortcuts->setList(list);
		});
		connect(close, &QPushButton::clicked, this, &QDialog::close);
		connect(shortcuts, &Shortcuts::changed, this, &ShortcutsWindow::refresh);
		refresh();
		resize(760, 460);
	}

private:
	void refresh()
	{
		const int row = tree->indexOfTopLevelItem(tree->currentItem());
		tree->clear();
		for (const Shortcut &s : shortcuts->list())
			tree->addTopLevelItem(new QTreeWidgetItem(
				{Shortcuts::triggerText(s), s.function, inputLabel(engine, s.input), s.value, s.description}));
		if (row >= 0 && row < tree->topLevelItemCount())
			tree->setCurrentItem(tree->topLevelItem(row));
		else if (tree->topLevelItemCount())
			tree->setCurrentItem(tree->topLevelItem(0));
	}

	void edit(int row)
	{
		QVector<Shortcut> list = shortcuts->list();
		if (row >= list.size())
			return;
		ShortcutEditor editor(engine, shortcuts, row >= 0 ? list[row] : Shortcut(), this);
		if (editor.exec() != QDialog::Accepted)
			return;
		const Shortcut s = editor.result();
		// One key / MIDI control, one shortcut for its press and one for its release: the same one
		// elsewhere is replaced.
		for (int i = 0; i < list.size(); i++) {
			if (list[i].onRelease != s.onRelease)
				continue;
			const bool sameKey = !s.key.isEmpty() && list[i].key == s.key;
			const bool sameMidi = s.midiKind && list[i].midiKind == s.midiKind && list[i].midiPort == s.midiPort &&
					      list[i].midiChannel == s.midiChannel && list[i].midiNumber == s.midiNumber;
			const bool sameDeck = !s.deckKey.isEmpty() && list[i].deckKey == s.deckKey;
			if (i == row || (!sameKey && !sameMidi && !sameDeck))
				continue;
			const QString what = Shortcuts::triggerText(s);
			if (!confirmDestructive(this, tr("Shortcuts"), tr("%1 is already %2. Replace it?").arg(what, list[i].function),
						tr("Replace")))
				return;
			list.removeAt(i);
			if (row > i)
				row--;
			i--;
		}
		if (row >= 0)
			list[row] = s;
		else
			list.push_back(s);
		shortcuts->setList(list);
	}

	Engine *engine;
	Shortcuts *shortcuts;
	QTreeWidget *tree = nullptr;
};

} // namespace

Shortcuts::Shortcuts(Engine *engine, QObject *parent) : QObject(parent), engine(engine)
{
	current = this;
	qApp->installEventFilter(this);
	connect(&midiInput, &MidiInput::message, this, &Shortcuts::onMidi);
}

QString Shortcuts::midiText(const Shortcut &s)
{
	if (!s.midiKind)
		return QString();
	return QStringLiteral("%1 %2 ch %3 (%4)")
		.arg(s.midiKind == MidiInput::Message::Note ? tr("Note") : tr("Control"))
		.arg(s.midiNumber)
		.arg(s.midiChannel)
		.arg(s.midiPort);
}

QString Shortcuts::stateText(const Shortcut &s)
{
	return s.onRelease ? tr("Release") : tr("Press");
}

QString Shortcuts::triggerText(const Shortcut &s)
{
	QStringList parts;
	if (!s.key.isEmpty())
		parts << s.key.toString(QKeySequence::NativeText);
	if (s.midiKind)
		parts << midiText(s);
	if (!s.deckKey.isEmpty())
		parts << s.deckLabel;
	if (parts.isEmpty())
		return QString();
	return parts.join(QStringLiteral(" / ")) + QStringLiteral(" ") + stateText(s);
}

void Shortcuts::setLearning(bool on)
{
	if (learning == on)
		return;
	learning = on;
	midiInput.setListenAll(on);
}

void Shortcuts::onMidi(const MidiInput::Message &m)
{
	if (learning) {
		emit learned(m);
		return;
	}
	const QString id = QStringLiteral("%1/%2/%3").arg(m.port).arg(m.channel).arg(m.number);
	const int before = lastCc.value(id, 0);
	if (m.kind == MidiInput::Message::Control)
		lastCc.insert(id, m.value);
	for (const Shortcut &s : items) {
		if (s.midiKind != m.kind || s.midiPort != m.port || s.midiChannel != m.channel || s.midiNumber != m.number)
			continue;
		if (m.kind == MidiInput::Message::Note) {
			if ((m.value == 0) == s.onRelease)
				run(s);
			continue;
		}
		// A fader / knob on a volume, with no Value: its position is the value (0-100, SetFader 0-255).
		const bool level = s.function.compare(QLatin1String("SetVolume"), Qt::CaseInsensitive) == 0 ||
				   s.function.compare(QLatin1String("SetMasterVolume"), Qt::CaseInsensitive) == 0 ||
				   s.function.compare(QLatin1String("SetFader"), Qt::CaseInsensitive) == 0;
		if (level && s.value.isEmpty()) {
			Shortcut moved = s;
			const int top = s.function.compare(QLatin1String("SetFader"), Qt::CaseInsensitive) == 0 ? 255 : 100;
			moved.value = QString::number((m.value * top + 63) / 127);
			run(moved, nullptr, false);
		} else if (!s.onRelease && before < 64 && m.value >= 64) {
			run(s); // a control change used as a button: pressed on the way up...
		} else if (s.onRelease && before >= 64 && m.value < 64) {
			run(s); // ...released on the way down
		}
	}
}

Shortcuts::~Shortcuts()
{
	if (current == this)
		current = nullptr;
}

void Shortcuts::setList(const QVector<Shortcut> &list)
{
	items = list;
	// Only the controllers used are opened (Windows lets one program have each).
	QSet<QString> ports;
	for (const Shortcut &s : items)
		if (s.midiKind)
			ports.insert(s.midiPort);
	midiInput.setWanted(ports);
	emit changed();
}

QJsonArray Shortcuts::toJson() const
{
	QJsonArray array;
	for (const Shortcut &s : items) {
		QJsonObject o{{"key", s.key.toString(QKeySequence::PortableText)},
			      {"function", s.function},
			      {"input", s.input},
			      {"value", s.value},
			      {"description", s.description}};
		if (s.midiKind)
			o["midi"] = QJsonObject{{"port", s.midiPort}, {"kind", s.midiKind}, {"channel", s.midiChannel}, {"number", s.midiNumber}};
		if (s.onRelease)
			o["release"] = true;
		if (!s.deckKey.isEmpty())
			o["streamDeck"] = QJsonObject{{"key", s.deckKey}, {"label", s.deckLabel}, {"picture", s.deckPicture}};
		array.append(o);
	}
	return array;
}

void Shortcuts::fromJson(const QJsonArray &array)
{
	QVector<Shortcut> list;
	for (const QJsonValue &v : array) {
		const QJsonObject o = v.toObject();
		Shortcut s;
		s.key = QKeySequence(o["key"].toString(), QKeySequence::PortableText);
		s.function = o["function"].toString();
		s.input = o["input"].toString();
		s.value = o["value"].toString();
		s.description = o["description"].toString();
		const QJsonObject midi = o["midi"].toObject();
		s.midiPort = midi["port"].toString();
		s.midiKind = midi["kind"].toInt();
		s.midiChannel = midi["channel"].toInt();
		s.midiNumber = midi["number"].toInt();
		const QJsonObject deck = o["streamDeck"].toObject();
		s.deckKey = deck["key"].toString();
		s.deckLabel = deck["label"].toString();
		s.deckPicture = deck["picture"].toBool();
		s.onRelease = o["release"].toBool();
		if ((!s.key.isEmpty() || s.midiKind || !s.deckKey.isEmpty()) && !s.function.isEmpty())
			list.push_back(s);
	}
	setList(list);
}

bool Shortcuts::run(const Shortcut &shortcut, QString *error, bool log)
{
	QMap<QString, QString> params;
	if (!shortcut.input.isEmpty())
		params.insert(QStringLiteral("Input"), shortcut.input);
	if (!shortcut.value.isEmpty())
		params.insert(QStringLiteral("Value"), shortcut.value);
	const ApiFunctions::Result result = ApiFunctions::run(engine, shortcut.function, params);
	if (!result.ok && error)
		*error = result.text;
	if (log || !result.ok) // a fader moving runs it many times a second
		blog(result.ok ? LOG_INFO : LOG_WARNING, "[obsMix shortcut] %s%s%s %s: %s", shortcut.key.toString().toUtf8().constData(),
		     midiText(shortcut).toUtf8().constData(), shortcut.deckKey.isEmpty() ? "" : shortcut.deckLabel.toUtf8().constData(), shortcut.function.toUtf8().constData(), result.text.toUtf8().constData());
	return result.ok;
}

bool Shortcuts::eventFilter(QObject *watched, QEvent *event)
{
	const bool press = event->type() == QEvent::KeyPress, release = event->type() == QEvent::KeyRelease;
	if ((!press && !release) || items.isEmpty())
		return QObject::eventFilter(watched, event);
	auto *key = static_cast<QKeyEvent *>(event);
	// Each key event reaches the filter once per widget on its way up: act on the first only.
	QWidget *focus = QApplication::focusWidget();
	if (key->isAutoRepeat() || !watched->isWidgetType() || (focus && watched != focus))
		return QObject::eventFilter(watched, event);
	const int k = key->key();
	if (release) {
		// The release of a key whose press was a shortcut's, wherever the focus went meanwhile.
		if (!keysDown.contains(k))
			return QObject::eventFilter(watched, event);
		const QKeySequence held(QKeyCombination::fromCombined(keysDown.take(k)));
		for (const Shortcut &s : items)
			if (s.onRelease && s.key == held)
				run(s);
		return true;
	}
	if (typing(QApplication::focusWidget()) || QApplication::activeModalWidget() ||
	    qobject_cast<TitleDesigner *>(QApplication::activeWindow()))
		return QObject::eventFilter(watched, event);
	if (k == Qt::Key_Shift || k == Qt::Key_Control || k == Qt::Key_Alt || k == Qt::Key_Meta || k == Qt::Key_unknown)
		return QObject::eventFilter(watched, event);
	const QKeySequence pressed(key->keyCombination());
	bool mine = false;
	for (const Shortcut &s : items)
		if (!s.key.isEmpty() && s.key == pressed) {
			mine = true;
			if (!s.onRelease)
				run(s);
		}
	if (!mine)
		return QObject::eventFilter(watched, event);
	keysDown.insert(k, key->keyCombination().toCombined());
	return true; // the key is the shortcut's, not the widget's
}

void Shortcuts::deckPressed(const QString &key, const QString &label, bool released)
{
	if (deckFinding) {
		emit deckFound(key, label, released);
		return;
	}
	for (const Shortcut &s : items)
		if (!s.deckKey.isEmpty() && s.deckKey == key && s.onRelease == released)
			run(s);
}

QByteArray Shortcuts::deckState() const
{
	// Each Stream Deck key with a shortcut: its title (the Description, else the function and the
	// input) and its tally (an input of its own: red on air, green in Preview).
	QJsonObject keys;
	QVector<DeckPictures::Wanted> wanted;
	for (const Shortcut &s : items) {
		if (s.deckKey.isEmpty() || (s.onRelease && keys.contains(s.deckKey)))
			continue; // a key with a press and a release shortcut shows the press one
		Input *in = nullptr;
		if (!s.input.isEmpty() && s.input != QLatin1String("0") && s.input != QLatin1String("-1"))
			for (const auto &candidate : engine->inputs())
				if (candidate->key == s.input)
					in = candidate.get();
		bool live = in && engine->program() == in;
		for (int i = 0; in && i < Engine::OverlayCount && !live; i++)
			live = engine->overlay(i) == in;
		const bool preview = in && engine->preview() == in;
		const QString tally = live ? QStringLiteral("program") : preview ? QStringLiteral("preview") : QString();
		QString title = s.description;
		if (title.isEmpty())
			title = in ? QStringLiteral("%1\n%2").arg(s.function, in->name) : s.function;
		QJsonObject key{{"title", title}, {"tally", tally}};
		if (s.deckPicture && in) {
			// The picture (JPEG, base64; the tally is its border) and a number that changes with each one,
			// so the plugin only sends a key a new picture. No title over it.
			wanted.push_back({in->key, OBSGetWeakRef(in->sceneSource()),
					  live ? DeckPictures::Program : preview ? DeckPictures::Preview : DeckPictures::Idle});
			quint64 serial = 0;
			const QByteArray jpeg = pictures->picture(in->key, &serial);
			if (!jpeg.isEmpty()) {
				key.insert("picture", QString::fromLatin1(jpeg));
				key.insert("pictureId", QString::number(serial));
				key.insert("title", QString());
			}
		}
		keys.insert(s.deckKey, key);
	}
	pictures->setWanted(wanted);
	return QJsonDocument(QJsonObject{{"keys", keys}, {"finding", deckFinding}}).toJson(QJsonDocument::Compact);
}

void Shortcuts::showWindow(QWidget *parent)
{
	if (!window) {
		window = new ShortcutsWindow(engine, this, parent);
		window->setAttribute(Qt::WA_DeleteOnClose);
	}
	window->show();
	window->raise();
	window->activateWindow();
}
