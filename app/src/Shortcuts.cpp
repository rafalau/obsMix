#include "Shortcuts.hpp"
#include "AppWindow.hpp"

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

#include <algorithm>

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

// Keys a settings window uses itself (typing, ticking a box, moving in a list). Function keys and Ctrl / Alt
// combinations are still shortcuts there.
bool usedByDialogs(const QKeyEvent *key)
{
	if (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
		return false;
	return key->key() < Qt::Key_F1 || key->key() > Qt::Key_F35;
}

// One of its keys is this one.
bool has(const Shortcut &s, const ShortcutTrigger &t)
{
	return s.enabled && (t.sameAs(s) || std::any_of(s.also.begin(), s.also.end(),
							[&t](const ShortcutTrigger &a) { return t.sameAs(a); }));
}

QJsonObject triggerJson(const ShortcutTrigger &t)
{
	QJsonObject o{{"key", t.key.toString(QKeySequence::PortableText)}};
	if (t.midiKind)
		o["midi"] = QJsonObject{{"port", t.midiPort}, {"kind", t.midiKind}, {"channel", t.midiChannel}, {"number", t.midiNumber}};
	if (!t.deckKey.isEmpty())
		o["streamDeck"] = QJsonObject{{"key", t.deckKey}, {"label", t.deckLabel}};
	return o;
}

// An old project may have a key, a MIDI control and a Stream Deck key in one: one trigger each.
QVector<ShortcutTrigger> triggersFrom(const QJsonObject &o)
{
	QVector<ShortcutTrigger> list;
	ShortcutTrigger key, midi, deck;
	key.key = QKeySequence(o["key"].toString(), QKeySequence::PortableText);
	const QJsonObject m = o["midi"].toObject();
	midi.midiPort = m["port"].toString();
	midi.midiKind = m["kind"].toInt();
	midi.midiChannel = m["channel"].toInt();
	midi.midiNumber = m["number"].toInt();
	const QJsonObject d = o["streamDeck"].toObject();
	deck.deckKey = d["key"].toString();
	deck.deckLabel = d["label"].toString();
	if (!deck.deckLabel.contains(QLatin1Char(' ')))
		deck.deckLabel.replace(QLatin1Char('+'), QLatin1Char(' ')); // "Key+3+(Stream+Deck)", from the plugin up to 1.0.1
	for (const ShortcutTrigger &t : {key, midi, deck})
		if (!t.empty())
			list.push_back(t);
	return list;
}

} // namespace

bool ShortcutTrigger::sameAs(const ShortcutTrigger &o) const
{
	return (!key.isEmpty() && key == o.key) || (!deckKey.isEmpty() && deckKey == o.deckKey) ||
	       (midiKind && midiKind == o.midiKind && midiPort == o.midiPort && midiChannel == o.midiChannel && midiNumber == o.midiNumber);
}

QVector<ShortcutTrigger> Shortcut::triggers() const
{
	QVector<ShortcutTrigger> all;
	if (!empty())
		all.push_back(*this);
	for (const ShortcutTrigger &t : also)
		if (!t.empty())
			all.push_back(t);
	return all;
}

void Shortcut::setTriggers(const QVector<ShortcutTrigger> &all)
{
	static_cast<ShortcutTrigger &>(*this) = all.value(0);
	also = all.mid(1);
}

QVector<ShortcutAction> Shortcut::actions() const
{
	return QVector<ShortcutAction>{*this} + then;
}

void Shortcut::setActions(const QVector<ShortcutAction> &all)
{
	static_cast<ShortcutAction &>(*this) = all.value(0);
	then = all.mid(1);
}

QString Shortcut::functionText() const
{
	QStringList names;
	for (const ShortcutAction &a : actions())
		names << a.function;
	return names.join(QStringLiteral(" + "));
}

Shortcuts::Shortcuts(Engine *engine, QObject *parent) : QObject(parent), engine(engine)
{
	current = this;
	qApp->installEventFilter(this);
	connect(&midiInput, &MidiInput::message, this, &Shortcuts::onMidi);
}

QString Shortcuts::midiText(const ShortcutTrigger &s)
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

QString Shortcuts::keyText(const ShortcutTrigger &t)
{
	return !t.key.isEmpty() ? t.key.toString(QKeySequence::NativeText) : t.midiKind ? midiText(t) : t.deckLabel;
}

QString Shortcuts::triggerText(const Shortcut &s)
{
	QStringList parts;
	for (const ShortcutTrigger &t : s.triggers())
		parts << keyText(t);
	return parts.isEmpty() ? QString() : parts.join(QStringLiteral(" / ")) + QStringLiteral(" ") + stateText(s);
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
	ShortcutTrigger moved;
	moved.midiPort = m.port;
	moved.midiKind = m.kind;
	moved.midiChannel = m.channel;
	moved.midiNumber = m.number;
	if (ownUse(moved).isEmpty()) {
		if (m.kind == MidiInput::Message::Note ? m.value > 0 : before < 64 && m.value >= 64)
			pressGuests(moved);
		return;
	}
	for (const Shortcut &s : items) {
		if (!has(s, moved))
			continue;
		if (m.kind == MidiInput::Message::Note) {
			if ((m.value == 0) == s.onRelease)
				run(s);
			continue;
		}
		// A fader / knob on a volume, with no Value: its position is the value (0-100, SetFader 0-255).
		// Else it is a button: pressed on the way up, released on the way down.
		const bool asButton = s.onRelease ? before >= 64 && m.value < 64 : before < 64 && m.value >= 64;
		const QString trigger = triggerText(s);
		for (ShortcutAction a : s.actions()) {
			const bool isFader = a.function.compare(QLatin1String("SetFader"), Qt::CaseInsensitive) == 0;
			const bool isLevel = isFader || a.function.compare(QLatin1String("SetVolume"), Qt::CaseInsensitive) == 0 ||
					     a.function.compare(QLatin1String("SetMasterVolume"), Qt::CaseInsensitive) == 0;
			if (isLevel && a.value.isEmpty()) {
				a.value = QString::number((m.value * (isFader ? 255 : 100) + 63) / 127);
				runAction(trigger, a, nullptr, false);
			} else if (asButton) {
				runAction(trigger, a);
			}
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
	openMidi();
	emit changed();
}

void Shortcuts::openMidi()
{
	// Only the controllers used are opened (Windows lets one program have each).
	QSet<QString> ports;
	for (const ShortcutGuest *g : std::as_const(guests))
		ports += g->midiPorts();
	for (const Shortcut &s : items)
		for (const ShortcutTrigger &t : s.triggers())
			if (t.midiKind)
				ports.insert(t.midiPort);
	midiInput.setWanted(ports);
}

void Shortcuts::addGuest(ShortcutGuest *guest)
{
	guests.push_back(guest);
	openMidi();
}

void Shortcuts::removeGuest(ShortcutGuest *guest)
{
	guests.removeAll(guest);
	openMidi();
}

bool Shortcuts::pressGuests(const ShortcutTrigger &key)
{
	return std::any_of(guests.begin(), guests.end(), [&key](ShortcutGuest *g) { return g->press(key); });
}

QString Shortcuts::ownUse(const ShortcutTrigger &key) const
{
	for (const Shortcut &s : items)
		if (has(s, key))
			return QStringLiteral("obsMix (%1)").arg(s.functionText());
	return {};
}

QString Shortcuts::guestUse(const ShortcutTrigger &key) const
{
	for (const ShortcutGuest *g : guests)
		if (const QString use = g->usedFor(key); !use.isEmpty())
			return use;
	return {};
}

QString Shortcuts::usedFor(const ShortcutTrigger &key) const
{
	const QString own = ownUse(key);
	return own.isEmpty() ? guestUse(key) : own;
}

QJsonObject Shortcuts::triggerToJson(const ShortcutTrigger &key)
{
	return triggerJson(key);
}

QVector<ShortcutTrigger> Shortcuts::triggersFromJson(const QJsonObject &o)
{
	return triggersFrom(o);
}

QJsonArray Shortcuts::toJson() const
{
	QJsonArray array;
	for (const Shortcut &s : items) {
		QJsonObject o = triggerJson(s); // the first key where it always was: an older obsMix still reads it
		o["function"] = s.function; // the first action too
		o["input"] = s.input;
		o["value"] = s.value;
		QJsonArray then;
		for (const ShortcutAction &a : s.then)
			then.append(QJsonObject{{"function", a.function}, {"input", a.input}, {"value", a.value}});
		if (!then.isEmpty())
			o["then"] = then;
		o["description"] = s.description;
		QJsonArray also;
		for (const ShortcutTrigger &t : s.also)
			also.append(triggerJson(t));
		if (!also.isEmpty())
			o["also"] = also;
		if (s.onRelease)
			o["release"] = true;
		if (!s.enabled) {
			o["enabled"] = false;
		}
		if (s.deckPicture)
			o["deckPicture"] = true;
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
		QVector<ShortcutTrigger> triggers = triggersFrom(o);
		for (const QJsonValue &t : o["also"].toArray())
			triggers += triggersFrom(t.toObject());
		s.setTriggers(triggers);
		s.function = o["function"].toString();
		s.input = o["input"].toString();
		s.value = o["value"].toString();
		for (const QJsonValue &a : o["then"].toArray())
			if (!a["function"].toString().isEmpty())
				s.then.push_back({a["function"].toString(), a["input"].toString(), a["value"].toString()});
		s.description = o["description"].toString();
		s.deckPicture = o["deckPicture"].toBool() || o["streamDeck"]["picture"].toBool(); // the second: older projects
		s.onRelease = o["release"].toBool();
		s.enabled = o["enabled"].toBool(true);
		if (!s.empty() && !s.function.isEmpty())
			list.push_back(s);
	}
	setList(list);
}

bool Shortcuts::run(const Shortcut &shortcut, QString *error)
{
	const QString trigger = triggerText(shortcut);
	const QVector<ShortcutAction> all = shortcut.actions();
	QStringList errors;
	for (const ShortcutAction &a : all) {
		QString why;
		if (!runAction(trigger, a, &why))
			errors << (all.size() > 1 ? QStringLiteral("%1: %2").arg(a.function, why) : why);
	}
	if (error)
		*error = errors.join(QLatin1Char('\n'));
	return errors.isEmpty();
}

bool Shortcuts::runAction(const QString &trigger, const ShortcutAction &action, QString *error, bool log)
{
	QMap<QString, QString> params;
	if (!action.input.isEmpty())
		params.insert(QStringLiteral("Input"), action.input);
	if (!action.value.isEmpty())
		params.insert(QStringLiteral("Value"), action.value);
	const ApiFunctions::Result result = ApiFunctions::run(engine, action.function, params);
	if (!result.ok && error)
		*error = result.text;
	if (log || !result.ok) // a fader moving runs it many times a second
		blog(result.ok ? LOG_INFO : LOG_WARNING, "[obsMix shortcut] %s %s: %s", trigger.toUtf8().constData(),
		     action.function.toUtf8().constData(), result.text.toUtf8().constData());
	return result.ok;
}

bool Shortcuts::eventFilter(QObject *watched, QEvent *event)
{
	const bool press = event->type() == QEvent::KeyPress, release = event->type() == QEvent::KeyRelease;
	if ((!press && !release) || (items.isEmpty() && guests.isEmpty()))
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
		ShortcutTrigger held;
		held.key = QKeySequence(QKeyCombination::fromCombined(keysDown.take(k)));
		for (const Shortcut &s : items)
			if (s.onRelease && has(s, held))
				run(s);
		return true;
	}
	if (qobject_cast<TitleDesigner *>(QApplication::activeWindow()))
		return QObject::eventFilter(watched, event);
	if (AppWindow::isDialog(QApplication::activeWindow()) && usedByDialogs(key))
		return QObject::eventFilter(watched, event);
	if (k == Qt::Key_Shift || k == Qt::Key_Control || k == Qt::Key_Alt || k == Qt::Key_Meta || k == Qt::Key_unknown)
		return QObject::eventFilter(watched, event);
	ShortcutTrigger pressed;
	pressed.key = QKeySequence(key->keyCombination());
	const QWidget *modal = QApplication::activeModalWidget();
	const bool inText = typing(QApplication::focusWidget());
	if (ownUse(pressed).isEmpty()) {
		// A plugin's: F1-F35 run in a text box too (nothing is typed with them: its panel is mostly fields),
		// and in a question of the plugin that takes them ("pluginShortcuts").
		const bool functionKey = k >= Qt::Key_F1 && k <= Qt::Key_F35;
		if ((inText && !functionKey) || (modal && !modal->property("pluginShortcuts").toBool()) || !pressGuests(pressed))
			return QObject::eventFilter(watched, event);
		keysDown.insert(k, key->keyCombination().toCombined());
		return true;
	}
	if (inText || modal)
		return QObject::eventFilter(watched, event);
	bool mine = false;
	for (const Shortcut &s : items)
		if (has(s, pressed)) {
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
	ShortcutTrigger pressed;
	pressed.deckKey = key;
	if (!released && ownUse(pressed).isEmpty())
		pressGuests(pressed);
	for (const Shortcut &s : items)
		if (s.onRelease == released && has(s, pressed))
			run(s);
}

QByteArray Shortcuts::deckState() const
{
	// Each Stream Deck key with a shortcut: its title (the Description, else the function and the
	// input) and its tally (an input of its own: red on air, green in Preview). With several actions, the
	// first one that has an input of its own gives them.
	QJsonObject keys;
	QVector<DeckPictures::Wanted> wanted;
	for (const Shortcut &s : items) {
		QStringList deckKeys;
		for (const ShortcutTrigger &t : s.triggers())
			if (!t.deckKey.isEmpty() && !(s.onRelease && keys.contains(t.deckKey)))
				deckKeys << t.deckKey; // a key with a press and a release shortcut shows the press one
		if (deckKeys.isEmpty())
			continue;
		Input *in = nullptr;
		QString function = s.function;
		for (const ShortcutAction &a : s.actions()) {
			for (const auto &candidate : engine->inputs())
				if (!a.input.isEmpty() && candidate->key == a.input)
					in = candidate.get();
			if (in) {
				function = a.function;
				break;
			}
		}
		bool live = in && engine->program() == in;
		for (int i = 0; in && i < Engine::OverlayCount && !live; i++)
			live = engine->overlay(i) == in;
		const bool preview = in && engine->preview() == in;
		const QString tally = live ? QStringLiteral("program") : preview ? QStringLiteral("preview") : QString();
		QString title = s.description;
		if (title.isEmpty()) {
			title = in ? QStringLiteral("%1\n%2").arg(function, in->name) : function;
			if (!s.then.isEmpty())
				title += QStringLiteral("\n+%1").arg(s.then.size());
		}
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
		for (const QString &deckKey : std::as_const(deckKeys))
			keys.insert(deckKey, key);
	}
	pictures->setWanted(wanted);
	for (const ShortcutGuest *g : guests)
		g->deckKeys(keys);
	return QJsonDocument(QJsonObject{{"keys", keys}, {"finding", deckFinding}}).toJson(QJsonDocument::Compact);
}

