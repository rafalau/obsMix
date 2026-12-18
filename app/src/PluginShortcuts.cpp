#include "PluginShortcuts.hpp"

#include "ShortcutTriggerCard.hpp"
#include "ShortcutsLook.hpp"
#include "Widgets.hpp"

#include <QApplication>
#include <QDialog>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include <obs.h>

using namespace ShortcutsLook;

namespace {

// Asks for one key (it listens at once) and, for an action that takes one, its number first. removed: Remove.
bool askKey(PluginShortcuts *all, PluginShortcuts::Binding &b, bool *removed, QWidget *parent)
{
	Shortcuts *shortcuts = Shortcuts::instance();
	const obsmix::PluginAction *action = all->action(b.action);
	if (!shortcuts || !action)
		return false;
	const ShortcutTrigger before = b.key;
	QDialog dialog(parent);
	dialog.setWindowTitle(QObject::tr("Shortcut: %1").arg(action->name));
	// The plugin's own style sheet reaches this window too (its buttons' height would flatten the box).
	dialog.setStyleSheet(windowStyle() + QStringLiteral("QPushButton#trigger { min-height: 84px; }"));
	dialog.resize(800, action->number ? 270 : 200);
	auto *root = new QVBoxLayout(&dialog);
	root->setContentsMargins(20, 18, 20, 16);
	root->setSpacing(16);
	QLineEdit *number = nullptr;
	if (action->number) {
		auto *box = new QVBoxLayout;
		box->setSpacing(6);
		box->addWidget(fieldLabel(QObject::tr("Value (10 adds, -10 takes away)"), &dialog));
		number = new QLineEdit(b.number ? QString::number(b.number) : QString(), &dialog);
		number->setValidator(new QIntValidator(-9999999, 9999999, number));
		number->setPlaceholderText(QStringLiteral("10"));
		box->addWidget(number);
		root->addLayout(box);
	}
	auto *card = new TriggerCard(shortcuts, b.key, &dialog);
	card->setAutoDefault(false); // Enter in the value is not a click on it
	root->addWidget(card);
	root->addStretch(1);
	auto *row = new QHBoxLayout;
	row->setSpacing(10);
	if (!before.empty()) {
		auto *remove = button(QObject::tr("Remove"), "secondary", &dialog);
		row->addWidget(remove);
		QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
			*removed = true;
			dialog.accept();
		});
	}
	row->addStretch(1);
	auto *cancel = button(QObject::tr("Cancel"), "secondary", &dialog);
	auto *save = button(QObject::tr("Save"), "primary", &dialog);
	row->addWidget(cancel);
	row->addWidget(save);
	root->addLayout(row);
	QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
	QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
		card->stop();
		if (number && !number->text().toInt()) {
			showMessage(&dialog, dialog.windowTitle(), QObject::tr("Type the value first."));
			number->setFocus();
			return;
		}
		const ShortcutTrigger t = card->value();
		if (t.empty()) {
			showMessage(&dialog, dialog.windowTitle(), QObject::tr("Click the box, then press a key, a MIDI button or a Stream Deck key."));
			return;
		}
		// Each key does one thing: in this list, in obsMix's shortcuts and in the other plugins'.
		const QString taken = t.sameAs(before) ? QString() : shortcuts->usedFor(t);
		if (!taken.isEmpty()) {
			showMessage(&dialog, dialog.windowTitle(), QObject::tr("%1 is already used by %2.").arg(Shortcuts::keyText(t), taken));
			return;
		}
		dialog.accept();
	});
	if (number && number->text().isEmpty()) {
		number->setFocus();
		QObject::connect(number, &QLineEdit::returnPressed, card, [card] {
			QTimer::singleShot(0, card, [card] { card->listen(); }); // the value, Enter, the key
		});
	} else {
		QTimer::singleShot(0, card, [card] { card->listen(); });
	}
	if (dialog.exec() != QDialog::Accepted)
		return false;
	b.key = card->value();
	b.number = number ? number->text().toInt() : 0;
	return true;
}

// The page: the actions by group, each with its keys (click one to change it) and + Key.
class Page : public QWidget {
public:
	Page(PluginShortcuts *all, QWidget *parent) : QWidget(parent), all(all)
	{
		setObjectName(QStringLiteral("shortcutsPage"));
		setStyleSheet(QStringLiteral(R"(
QWidget#shortcutsPage, QWidget#shortcutsBody, QScrollArea { background: transparent; border: none; }
QLabel { background: transparent; }
QLabel#group { color: #9AA3B2; font-size: 8pt; font-weight: 700; padding: 10px 2px 4px 2px; }
QFrame#odd, QFrame#even { border: none; border-radius: 6px; }
QFrame#odd { background: #2A2E37; }
QFrame#even { background: #1F2229; }
QLabel#name { color: #FFFFFF; font-weight: 600; }
QLabel#pageHint { color: #9AA3B2; font-size: 9pt; }
QPushButton#key { background: #1B1D23; border: 1px solid #6A7285; border-bottom: 3px solid #6A7285; border-radius: 6px; color: #FFFFFF;
	font-weight: 700; padding: 2px 12px; min-height: 18px; }
QPushButton#key:hover { border-color: #8B6CFF; }
QPushButton#clash { background: #3A2320; border: 1px solid #FFB020; border-bottom: 3px solid #FFB020; border-radius: 6px; color: #FFB020;
	font-weight: 700; padding: 2px 12px; min-height: 18px; }
QPushButton#addKey { background: transparent; border: 1px dashed #565D6E; border-radius: 6px; color: #A3ABBA; padding: 3px 12px; min-height: 18px; }
QPushButton#addKey:hover { border-color: #8B6CFF; color: #FFFFFF; }
)"));
		auto *root = new QVBoxLayout(this);
		root->setContentsMargins(0, 0, 0, 0);
		root->setSpacing(10);
		scroll = new QScrollArea(this);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		root->addWidget(scroll, 1);
		auto *hint = new QLabel(tr("Keyboard, MIDI or a Stream Deck key with the obsMix Shortcut action. These shortcuts are only this "
					   "plugin's: they are not in obsMix's Shortcuts and stay the same in every preset. F1-F24 also work while "
					   "you type in a field."),
					this);
		hint->setObjectName(QStringLiteral("pageHint"));
		hint->setWordWrap(true);
		root->addWidget(hint);
		connect(all, &PluginShortcuts::changed, this, &Page::fill, Qt::QueuedConnection); // not in a key's own click
		fill();
	}

private:
	void fill()
	{
		const int at = scroll->verticalScrollBar()->value();
		auto *body = new QWidget;
		body->setObjectName(QStringLiteral("shortcutsBody"));
		auto *l = new QVBoxLayout(body);
		l->setContentsMargins(0, 0, 8, 0);
		l->setSpacing(2);
		QString group;
		int line = 0;
		for (const obsmix::PluginAction &a : all->actions()) {
			if (a.group != group) {
				group = a.group;
				line = 0;
				auto *g = new QLabel(group.toUpper(), body);
				g->setObjectName(QStringLiteral("group"));
				l->addWidget(g);
			}
			const QVector<PluginShortcuts::Binding> &list = all->bindings();
			if (a.number) {
				// A line for each number chosen, and the one that adds another.
				for (int i = 0; i < list.size(); i++)
					if (list[i].action == a.id)
						addKey(addRow(l, all->nameOf(list[i]), line++), i, list);
				QHBoxLayout *r = addRow(l, tr("%1: any value").arg(a.name), line++);
				addButton(r, QStringLiteral("+  ") + a.name, a.id);
				continue;
			}
			QHBoxLayout *r = addRow(l, a.name, line++);
			for (int i = 0; i < list.size(); i++)
				if (list[i].action == a.id)
					addKey(r, i, list);
			addButton(r, QStringLiteral("+  ") + tr("Key"), a.id);
		}
		l->addStretch(1);
		scroll->setWidget(body);
		QTimer::singleShot(0, scroll, [s = scroll, at] { s->verticalScrollBar()->setValue(at); });
	}

	QHBoxLayout *addRow(QVBoxLayout *to, const QString &text, int line)
	{
		auto *row = new QFrame(to->parentWidget());
		row->setObjectName(line % 2 ? QStringLiteral("even") : QStringLiteral("odd"));
		auto *r = new QHBoxLayout(row);
		r->setContentsMargins(14, 6, 10, 6);
		r->setSpacing(8);
		auto *name = new QLabel(text, row);
		name->setObjectName(QStringLiteral("name"));
		r->addWidget(name, 1);
		to->addWidget(row);
		return r;
	}

	// The key given: click to change it.
	void addKey(QHBoxLayout *row, int index, const QVector<PluginShortcuts::Binding> &list)
	{
		// A preset may bring a shortcut of obsMix with the same key: that one runs, and it is shown here.
		const bool clash = Shortcuts::instance() && !Shortcuts::instance()->ownUse(list[index].key).isEmpty();
		const Look look = lookOf(list[index].key);
		QString text = look.source == Source::Keyboard ? look.cap : look.title;
		if (clash)
			text += QStringLiteral("  ·  ") + tr("used by obsMix");
		auto *key = button(text, clash ? "clash" : "key", row->parentWidget());
		connect(key, &QPushButton::clicked, this, [this, index, id = list[index].action] { edit(index, id); });
		row->addWidget(key);
	}

	void addButton(QHBoxLayout *row, const QString &text, const QString &id)
	{
		auto *add = button(text, "addKey", row->parentWidget());
		connect(add, &QPushButton::clicked, this, [this, id] { edit(-1, id); });
		row->addWidget(add);
	}

	void edit(int index, const QString &action)
	{
		QVector<PluginShortcuts::Binding> list = all->bindings();
		PluginShortcuts::Binding b{{}, action};
		if (index >= 0 && index < list.size())
			b = list[index];
		bool removed = false;
		if (!askKey(all, b, &removed, window()))
			return;
		if (index < 0)
			list.push_back(b);
		else if (removed)
			list.removeAt(index);
		else
			list[index] = b;
		all->setBindings(list);
	}

	PluginShortcuts *all;
	QScrollArea *scroll;
};

} // namespace

PluginShortcuts::PluginShortcuts(const QString &name, const QString &file, const QList<obsmix::PluginAction> &actions,
				 std::function<void(const QString &id, int number)> run, std::function<obsmix::KeyFace(const QString &id, int number)> face)
	: name(name), file(file), known(actions), runAction(std::move(run)), faceOf(std::move(face))
{
	disk.setMaxThreadCount(1);
	if (Shortcuts *s = Shortcuts::instance())
		s->addGuest(this);
	QPointer<PluginShortcuts> self(this);
	disk.start([self, file] {
		QFile f(file);
		const QVector<Binding> read = f.open(QIODevice::ReadOnly) ? fromJson(f.readAll()) : QVector<Binding>();
		QMetaObject::invokeMethod(qApp, [self, read] {
			if (self && !self->edited)
				self->use(read);
		}, Qt::QueuedConnection);
	});
}

PluginShortcuts::~PluginShortcuts()
{
	if (Shortcuts *s = Shortcuts::instance())
		s->removeGuest(this);
	disk.waitForDone();
}

void PluginShortcuts::use(const QVector<Binding> &bindings)
{
	list = bindings;
	if (Shortcuts *s = Shortcuts::instance())
		s->guestsChanged();
	emit changed();
}

void PluginShortcuts::setBindings(const QVector<Binding> &bindings)
{
	edited = true;
	use(bindings);
	disk.start([path = file, json = toJson(bindings)] {
		QSaveFile f(path);
		if (!f.open(QIODevice::WriteOnly) || f.write(json) != json.size() || !f.commit())
			blog(LOG_WARNING, "[plugin] shortcuts not saved: %s", f.errorString().toUtf8().constData());
	});
}

const obsmix::PluginAction *PluginShortcuts::action(const QString &id) const
{
	for (const obsmix::PluginAction &a : known)
		if (a.id == id)
			return &a;
	return nullptr;
}

QString PluginShortcuts::nameOf(const Binding &b) const
{
	const obsmix::PluginAction *a = action(b.action);
	const QString text = a ? a->name : b.action;
	return a && a->number ? QStringLiteral("%1 %2%3").arg(text, b.number > 0 ? QStringLiteral("+") : QString()).arg(b.number) : text;
}

QWidget *PluginShortcuts::page(QWidget *parent)
{
	return new Page(this, parent);
}

QString PluginShortcuts::usedFor(const ShortcutTrigger &key) const
{
	for (const Binding &b : list)
		if (b.key.sameAs(key))
			return QStringLiteral("%1 (%2)").arg(name, nameOf(b));
	return {};
}

bool PluginShortcuts::press(const ShortcutTrigger &key)
{
	for (const Binding &b : list) {
		if (!b.key.sameAs(key))
			continue;
		blog(LOG_INFO, "[plugin] shortcut %s: %s", Shortcuts::keyText(b.key).toUtf8().constData(), b.action.toUtf8().constData());
		// Later, not inside the key's event or the Stream Deck's request: an action may open a window.
		QMetaObject::invokeMethod(this, [this, id = b.action, number = b.number] { runAction(id, number); }, Qt::QueuedConnection);
		return true;
	}
	return false;
}

void PluginShortcuts::deckKeys(QJsonObject &keys) const
{
	for (const Binding &b : list) {
		if (b.key.deckKey.isEmpty() || keys.contains(b.key.deckKey))
			continue;
		const obsmix::KeyFace face = faceOf ? faceOf(b.action, b.number) : obsmix::KeyFace{nameOf(b), false};
		keys.insert(b.key.deckKey, QJsonObject{{"title", face.title}, {"tally", face.on ? QStringLiteral("program") : QString()}});
	}
}

QSet<QString> PluginShortcuts::midiPorts() const
{
	QSet<QString> ports;
	for (const Binding &b : list)
		if (b.key.midiKind)
			ports.insert(b.key.midiPort);
	return ports;
}

QByteArray PluginShortcuts::toJson(const QVector<Binding> &bindings)
{
	QJsonArray array;
	for (const Binding &b : bindings) {
		QJsonObject o = Shortcuts::triggerToJson(b.key);
		o["action"] = b.action;
		if (b.number)
			o["number"] = b.number;
		array.append(o);
	}
	return QJsonDocument(QJsonObject{{"version", 1}, {"shortcuts", array}}).toJson();
}

QVector<PluginShortcuts::Binding> PluginShortcuts::fromJson(const QByteArray &json)
{
	QVector<Binding> list;
	for (const QJsonValue &v : QJsonDocument::fromJson(json).object()["shortcuts"].toArray())
		for (const ShortcutTrigger &t : Shortcuts::triggersFromJson(v.toObject()))
			if (!v["action"].toString().isEmpty())
				list.push_back({t, v["action"].toString(), v["number"].toInt()});
	return list;
}
