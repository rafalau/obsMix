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

// Add / edit one shortcut: the key (press it), the function, the input and the value.
class ShortcutEditor : public QDialog {
public:
	ShortcutEditor(Engine *engine, Shortcuts *shortcuts, const Shortcut &start, QWidget *parent)
		: QDialog(parent), engine(engine), shortcuts(shortcuts)
	{
		setWindowTitle(tr("Shortcut"));
		setStyleSheet(Theme::styleSheet());
		auto *l = new QVBoxLayout(this);
		auto *form = new QFormLayout;
		// Press or Release: set by Find / Learn from what arrived, or chosen here.
		when = new QComboBox(this);
		when->addItem(tr("Press"), false);
		when->addItem(tr("Release"), true);
		when->setCurrentIndex(start.onRelease ? 1 : 0);
		key = new QKeySequenceEdit(start.key, this);

		key->setMaximumSequenceLength(1);
		form->addRow(tr("Key (press it)"), key);
		// MIDI: Learn listens to every controller; the next button / fader moved is this shortcut's.
		midi = start;
		auto *midiRow = new QHBoxLayout;
		midiLabel = new QLabel(this);
		learn = new QPushButton(tr("Learn"), this);
		learn->setCheckable(true);
		auto *clear = new QPushButton(tr("Clear"), this);
		midiRow->addWidget(midiLabel, 1);
		midiRow->addWidget(learn);
		midiRow->addWidget(clear);
		form->addRow(tr("MIDI"), midiRow);
		showMidi();
		connect(learn, &QPushButton::toggled, this, [this](bool on) {
			this->shortcuts->setLearning(on);
			if (on)
				midiLabel->setText(tr("Press a button or move a fader on the MIDI controller (for its release: "
						      "hold the button, click Learn, let go)..."));
			else
				showMidi();
		});
		connect(clear, &QPushButton::clicked, this, [this] {
			learn->setChecked(false);
			midi.midiKind = 0;
			midi.midiPort.clear();
			showMidi();
		});
		connect(shortcuts, &Shortcuts::learned, this, [this](const MidiInput::Message &m) {
			if (!learn->isChecked())
				return;
			// What arrived first: the press, or, with the button already held when Learn was
			// clicked, its release.
			setState(Shortcuts::isRelease(m));
			midi.midiPort = m.port;
			midi.midiKind = m.kind;
			midi.midiChannel = m.channel;
			midi.midiNumber = m.number;
			learn->setChecked(false); // shows it
		});
		// Stream Deck: Find waits for a key with the obsMix "Shortcut" action to be pressed.
		deck = start;
		auto *deckRow = new QHBoxLayout;
		deckLabel = new QLabel(this);
		find = new QPushButton(tr("Find"), this);
		find->setCheckable(true);
		auto *deckClear = new QPushButton(tr("Clear"), this);
		deckRow->addWidget(deckLabel, 1);
		deckRow->addWidget(find);
		deckRow->addWidget(deckClear);
		form->addRow(tr("Stream Deck"), deckRow);
		showDeck();
		connect(find, &QPushButton::toggled, this, [this](bool on) {
			this->shortcuts->setDeckFinding(on);
			if (on)
				deckLabel->setText(tr("Press a Stream Deck key that has the obsMix Shortcut action (for its release: "
						      "hold the key, click Find, let go)..."));
			else
				showDeck();
		});
		connect(deckClear, &QPushButton::clicked, this, [this] {
			find->setChecked(false);
			deck.deckKey.clear();
			deck.deckLabel.clear();
			showDeck();
		});
		connect(shortcuts, &Shortcuts::deckFound, this, [this](const QString &key, const QString &label, bool released) {
			if (!find->isChecked())
				return;
			setState(released); // the press, or the release of a key held when Find was clicked
			deck.deckKey = key;
			deck.deckLabel = label;
			find->setChecked(false); // shows it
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
		form->addRow(tr("When"), when);
		connect(when, &QComboBox::currentIndexChanged, this, [this] {
			showMidi();
			showDeck();
		});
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
		buttons->addWidget(ok);
		buttons->addWidget(cancel);
		l->addLayout(buttons);
		connect(test, &QPushButton::clicked, this, [this] {
			QString error;
			if (!this->shortcuts->run(result(), &error))
				showMessage(this, tr("Shortcut"), error);
		});
		connect(ok, &QPushButton::clicked, this, [this] {
			if (function->function().isEmpty()) {
				showMessage(this, tr("Shortcut"), tr("Choose a function in the list."));
				return;
			}
			if (key->keySequence().isEmpty() && !midi.midiKind && deck.deckKey.isEmpty()) {
				showMessage(this, tr("Shortcut"),
					    tr("Press a key for this shortcut, Learn a MIDI button / fader or Find a Stream Deck key."));
				return;
			}
			accept();
		});
		connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		resize(760, 680);
	}

	~ShortcutEditor() override
	{
		shortcuts->setLearning(false);
		shortcuts->setDeckFinding(false);
	}

	Shortcut result() const
	{
		Shortcut s;
		s.key = key->keySequence();
		s.midiPort = midi.midiPort;
		s.midiKind = midi.midiKind;
		s.midiChannel = midi.midiChannel;
		s.midiNumber = midi.midiNumber;
		s.deckKey = deck.deckKey;
		s.deckLabel = deck.deckLabel;
		s.function = function->function();
		const ApiFunctions::Usage u = ApiFunctions::usage(s.function);
		s.input = u.input == ApiFunctions::Usage::InputUse::None ? QString() : input->currentData().toString();
		s.value = u.value.isEmpty() ? QString() : value->text().trimmed();
		s.description = description->text().trimmed();
		s.onRelease = when->currentData().toBool();
		return s;
	}

private:
	void showMidi()
	{
		const QString text = Shortcuts::midiText(midi);
		midiLabel->setText(text.isEmpty() ? tr("(none)") : text + QStringLiteral("  ·  ") + when->currentText());
	}

	void showDeck()
	{
		deckLabel->setText(deck.deckKey.isEmpty() ? tr("(none)")
							  : deck.deckLabel + QStringLiteral("  ·  ") + when->currentText());
	}

	// Press / Release, as Find or Learn caught it (or chosen in When, for a keyboard key).
	void setState(bool released) { when->setCurrentIndex(released ? 1 : 0); }

	Shortcut midi; // only its MIDI fields are used
	Shortcut deck; // only its Stream Deck fields are used
	QLabel *deckLabel = nullptr;
	QPushButton *find = nullptr;
	QLabel *midiLabel = nullptr;
	QPushButton *learn = nullptr;
	Engine *engine;
	Shortcuts *shortcuts;
	QKeySequenceEdit *key = nullptr;
	FunctionPicker *function = nullptr;
	QComboBox *input = nullptr;
	QLineEdit *value = nullptr;
	QLineEdit *description = nullptr;
	QComboBox *when = nullptr;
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
		tree->setColumnCount(8);
		tree->setHeaderLabels({tr("Key"), tr("MIDI"), tr("Stream Deck"), tr("When"), tr("Function"), tr("Input"), tr("Value"), tr("Description")});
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
				{s.key.toString(QKeySequence::NativeText), Shortcuts::midiText(s), s.deckKey.isEmpty() ? QString() : s.deckLabel,
				 Shortcuts::stateText(s), s.function, inputLabel(engine, s.input), s.value, s.description}));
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
			const QString what = sameKey ? s.key.toString(QKeySequence::NativeText) : sameMidi ? Shortcuts::midiText(s) : s.deckLabel;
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
			o["streamDeck"] = QJsonObject{{"key", s.deckKey}, {"label", s.deckLabel}};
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
		const QString tally = live ? QStringLiteral("program") : in && engine->preview() == in ? QStringLiteral("preview") : QString();
		QString title = s.description;
		if (title.isEmpty())
			title = in ? QStringLiteral("%1\n%2").arg(s.function, in->name) : s.function;
		keys.insert(s.deckKey, QJsonObject{{"title", title}, {"tally", tally}});
	}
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
