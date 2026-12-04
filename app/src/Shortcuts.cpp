#include "Shortcuts.hpp"
#include "ShortcutsWindow.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "TitleDesigner.hpp"

#include <obs.h>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>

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
		window = createShortcutsWindow(engine, this, parent);
		window->setAttribute(Qt::WA_DeleteOnClose);
	}
	window->show();
	window->raise();
	window->activateWindow();
}
