#pragma once

// What the Shortcuts (docs/27) need from the program they run in: obsMix (its Engine and API) or the obsMix
// Controller (obsMix through the network, docs/44). The window, the editor, MIDI and the Stream Deck keys are
// the same code in both; only this changes.

#include "ApiFunctions.hpp"

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

class QWidget;

class ShortcutHost {
public:
	struct InputInfo {
		QString key;   // the input's key (UUID)
		QString label; // "3 · Camera 2"
		QString name;  // "Camera 2"
		int tally = 0; // 2 on air, 1 Preview, 0 neither
	};

	virtual ~ShortcutHost() = default;
	// The program's host (the function pickers use it); set once when the program starts its shortcuts.
	static ShortcutHost *current();
	static void setCurrent(ShortcutHost *host);

	virtual QVector<InputInfo> inputs() const = 0;
	virtual QList<QPair<QString, QStringList>> functionGroups() const = 0;
	virtual ApiFunctions::Usage usage(const QString &function) const = 0;
	virtual QStringList scriptNames() const { return {}; }
	// Function=<name> with Input / Value. The Controller sends it to obsMix and does not wait (ok: sent).
	virtual ApiFunctions::Result run(const QString &function, const QMap<QString, QString> &params) = 0;
	// Keys go to this window, not to the shortcuts (obsMix's Title Designer).
	virtual bool keysBlockedIn(QWidget *window) const
	{
		(void)window;
		return false;
	}
	// A settings window: there letters and arrows are its own (only F-keys and Ctrl / Alt combinations are shortcuts).
	virtual bool isDialog(QWidget *window) const;

	// Stream Deck keys showing an input's live picture (obsMix only): the inputs wanted now, and the newest
	// JPEG (base64) of one with a number that changes with each new picture.
	virtual bool hasDeckPictures() const { return false; }
	virtual void setDeckPicturesWanted(const QVector<QPair<QString, int>> &keyAndTally) { (void)keyAndTally; }
	virtual QByteArray deckPicture(const QString &inputKey, quint64 *serial) const
	{
		(void)inputKey;
		(void)serial;
		return {};
	}

	// "3 · Camera 2", Preview, Output; "(input removed)".
	QString inputLabel(const QString &input) const;
	const InputInfo *findInput(const QVector<InputInfo> &all, const QString &key) const;
};
