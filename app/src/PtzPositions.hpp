#pragma once

#include <QHash>
#include <QPixmap>
#include <QWidget>

class Engine;
class QListWidget;
struct Input;

// A camera's saved PTZ positions as picture cards (docs/26): a click sends the camera there.
// Used by the Positions window (a wrapping grid) and the PTZ page (one row).
class PtzPositionsView : public QWidget {
	Q_OBJECT

public:
	PtzPositionsView(Engine *engine, int cameraInputId, bool row, QWidget *parent = nullptr);
	void setCamera(int cameraInputId);
	QString selected() const; // the selected position's id
	void refresh();

signals:
	void message(const QString &text, bool error); // what a click did ("on air: not moved"...)
	void selectionChanged();

private:
	void decode(const QString &id, const QByteArray &jpeg);

	Engine *engine;
	int cameraId;
	QListWidget *list;
	QString shown;                         // what the cards show, to rebuild only on a change
	QHash<QString, QPixmap> pictures;      // decoded, by position id + picture hash
};

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

// The PTZ positions panel (docs/26): a tab beside List and Audio Mixer (can float, can be closed;
// Manage under the monitors opens it again). Camera chooser, Save Current Position, the cards,
// Update / Rename / Delete, and whether a click may move the camera while it is on air.
class PtzPositionsPanel : public QWidget {
	Q_OBJECT

public:
	PtzPositionsPanel(Engine *engine, QWidget *parent = nullptr);
	void setCamera(Input *cameraInput);

signals:
	void closeRequested();

private:
	Input *camera() const;
	void fillCameras();
	void say(const QString &text, bool error);
	void refresh();

	Engine *engine;
	int cameraId = 0;
	QComboBox *cameras = nullptr;
	PtzPositionsView *view = nullptr;
	QCheckBox *onAirAllowed = nullptr;
	QLabel *onAir = nullptr;
	QLabel *note = nullptr;
	QPushButton *save = nullptr, *update = nullptr, *rename = nullptr, *remove = nullptr;
};
