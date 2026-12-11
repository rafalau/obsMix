#pragma once

#include <QByteArray>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

// obsMix as the controller last read it (GET /api: the state XML, docs/15).
struct ControllerInput {
	QString key, number, title, type, state;
	bool hidden = false;
	bool hasAudio = false, muted = false;
	bool loop = false, autoPlayNext = false;
	int volume = 0; // 0-100
	int selectedIndex = 0;
	qint64 position = 0, duration = 0;
	QVector<QPair<QString, QString>> texts; // a title's text fields: name ("Name.Text") and value now
	QStringList listItems;

	QString text(const QString &field) const;
	QString label() const { return number + QStringLiteral("  ") + title; }
};

struct ControllerState {
	QVector<ControllerInput> inputs;
	QString preview, active; // input numbers
	QStringList overlays;    // per overlay 1..: the number on it, empty = off
	bool recording = false, streaming = false, fadeToBlack = false, fullscreen = false;
	int masterVolume = 100;
	bool masterMuted = false;

	bool parse(const QByteArray &xml);
	// By key first (it stays the same while the input exists), then by title. A key "#3" is not an input of its
	// own but whatever input is number 3 now (a switcher's row of buttons 1-8).
	const ControllerInput *find(const QString &key, const QString &title = QString()) const;
	// 2 = Program, 1 = Preview, 0 = neither (overlays on air count as Program).
	int tally(const ControllerInput *in) const;
};
