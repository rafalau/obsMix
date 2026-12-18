#pragma once

// The shortcuts of a plugin (docs/47): a list of its own, kept in the plugin's folder (shortcuts.json) and not in
// the preset, with only the plugin's own actions. The keys come from where obsMix's shortcuts get theirs
// (keyboard, MIDI, a Stream Deck key with the obsMix Shortcut action); a key obsMix itself uses stays obsMix's.

#include "PluginApi.hpp"
#include "Shortcuts.hpp"

#include <QThreadPool>

class QWidget;

class PluginShortcuts : public QObject, public ShortcutGuest {
	Q_OBJECT

public:
	struct Binding {
		ShortcutTrigger key;
		QString action; // a PluginAction's id
		int number = 0; // for an action that takes one
	};

	PluginShortcuts(const QString &name, const QString &file, const QList<obsmix::PluginAction> &actions,
			std::function<void(const QString &id, int number)> run, std::function<obsmix::KeyFace(const QString &id, int number)> face);
	~PluginShortcuts() override; // what was being written is written

	const QList<obsmix::PluginAction> &actions() const { return known; }
	const QVector<Binding> &bindings() const { return list; }
	void setBindings(const QVector<Binding> &bindings); // saved at once, on a worker thread
	const obsmix::PluginAction *action(const QString &id) const;
	QString nameOf(const Binding &b) const; // "Bid +10"

	// Its page for the plugin's settings window: a row for each action, with its keys.
	QWidget *page(QWidget *parent);

	// ShortcutGuest
	QString usedFor(const ShortcutTrigger &key) const override;
	bool press(const ShortcutTrigger &key) override;
	void deckKeys(QJsonObject &keys) const override;
	QSet<QString> midiPorts() const override;

	static QByteArray toJson(const QVector<Binding> &bindings);
	static QVector<Binding> fromJson(const QByteArray &json);

signals:
	void changed();

private:
	void use(const QVector<Binding> &bindings);

	QString name, file;
	QList<obsmix::PluginAction> known;
	std::function<void(const QString &, int)> runAction;
	std::function<obsmix::KeyFace(const QString &, int)> faceOf;
	QVector<Binding> list;
	QThreadPool disk; // one thread: what is written last is what stays
	bool edited = false; // changed before the file was read: the file does not come over it
};
