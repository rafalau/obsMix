#pragma once

#include "Ptz.hpp"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QUrl>

#include <functional>
#include <map>
#include <memory>

class Engine;
class QImage;
class QThread;
struct Input;
struct obs_source;
typedef struct obs_source obs_source_t;

// PTZ for the inputs (docs/26). Any input can control a PTZ camera (Input Settings > PTZ): its
// settings are kept in the input's source settings ("obsmix_ptz"), so they are saved, cloned and
// reopened with the project.
//
// Each camera keeps a list of saved positions ("obsmix_ptz_positions": where it points, its zoom and
// focus, a small picture), shown in the Positions window (Save Position / Manage under the monitors)
// and on the PTZ page. Going to one moves the camera; when the camera is on air only if the operator
// allowed it for that camera ("Move the camera even when it is on air").
//
// Older projects had positions as inputs (InputType::Ptz): they are turned into the camera's list
// when opened, and those inputs removed.
class PtzManager : public QObject {
	Q_OBJECT

public:
	struct SavedPosition {
		QString id;   // stays the same while it is renamed / updated
		QString name;
		Ptz::Position position;
		QByteArray picture; // JPEG
	};

	explicit PtzManager(Engine *engine);
	~PtzManager() override;

	Ptz::Settings settings(const Input *input) const;
	void setSettings(Input *input, const Ptz::Settings &settings);
	// The camera an input controls. nullptr = none.
	Ptz::Camera *camera(const Input *input) const;
	// A guess for the camera's IP: the address of an NDI input's sender.
	QString suggestedHost(const Input *input) const;
	// Add Input: an NDI or RTSP camera gets its PTZ control by itself, with no trip to the PTZ page. NDI: the
	// sender's own NDI PTZ once the connection says it offers it; else (and for RTSP) VISCA at the camera's
	// address - over IP (Sony), TCP, UDP - the first that answers stays. Nothing answers: PTZ stays off.
	void autoConnect(Input *input);
	// The camera's own web page (Web Controller): its address, or the bridge's port for it (docs/49). Empty: none known.
	QUrl webPage(const Input *input) const;
	static QUrl webPage(const QString &host, int bridgeCamera);

	// --- Saved positions --------------------------------------------------------------------------
	QList<SavedPosition> positions(const Input *cameraInput) const;
	// Reads where the camera is and takes its picture; added at the end of the list as "Position N".
	void savePosition(Input *cameraInput, std::function<void(const QString &id, const QString &error)> done);
	// The position keeps where the camera is now (and a new picture).
	void updatePosition(Input *cameraInput, const QString &id, std::function<void(bool ok)> done);
	void renamePosition(Input *cameraInput, const QString &id, const QString &name);
	void removePosition(Input *cameraInput, const QString &id);
	// Sends the camera there. On air only when moveOnAir() allows it; false and why when it did not move.
	bool goToPosition(Input *cameraInput, const QString &id, QString *why = nullptr);
	// The position the camera was sent to last (empty once it was moved by hand).
	QString currentPosition(const Input *cameraInput) const;
	// A position by stable id, name or number in the list (1 = first), for the API. Empty = none.
	QString findPosition(const Input *cameraInput, const QString &nameOrNumber) const;
	bool moveOnAir(const Input *cameraInput) const;
	void setMoveOnAir(Input *cameraInput, bool on);
	bool cameraOnAir(const Input *cameraInput) const;

	// A camera of its own on the PTZ thread (the picture page talks VISCA to a camera set up for NDI).
	std::unique_ptr<Ptz::Camera> makeCamera(const Ptz::Settings &settings);

	// While the operator drives the camera by hand, it is at no saved position any more.
	void movedByHand(const Input *input);

signals:
	void changed();                                   // a camera's connection
	void positionsChanged(const QString &cameraKey); // its saved positions (list, names, pictures, on air)

private:
	void sync();           // cameras for the inputs (inputs added / removed / loaded)
	void followSwitcher(); // tally
	void migrateOldPositions();
	QJsonObject positionsJson(const Input *cameraInput) const;
	void setPositionsJson(Input *cameraInput, const QJsonObject &json);
	int freeNdiPreset(const Input *cameraInput) const;
	Input *inputByKey(const QString &key) const;
	// NDI's own PTZ: used only when the camera answers no VISCA (NDI PTZ moves are less precise).
	void waitForNdiPtz(const QString &key, int triesLeft);
	void ndiThenVisca(const QString &key, int triesLeft); // an NDI input: its sender's address, then VISCA
	// `bridgeCamera`: the camera's number on a PTZ bridge at `host` (docs/49): its VISCA ports there.
	// `ndiAfter`: no VISCA answer -> the NDI input's own PTZ.
	void probeVisca(const QString &key, const QString &host, int step, int bridgeCamera = 0, bool ndiAfter = false);
	// Where the camera is and its picture now; `done` on the UI thread (picture may be empty).
	void readCamera(Input *cameraInput, int ndiPreset,
			std::function<void(const Ptz::Position &position, const QByteArray &jpeg)> done);

	Engine *engine;
	QThread *thread;
	obs_source_t *snapper = nullptr;                          // takes the pictures (PtzView, never shown)
	std::map<QString, std::unique_ptr<Ptz::Camera>> cameras; // by the input's key
	std::map<QString, std::unique_ptr<Ptz::Camera>> probes; // autoConnect: a VISCA try per input key
	QHash<QString, QString> atPosition;                       // camera key -> position id it was sent to
	bool migrating = false;
};
