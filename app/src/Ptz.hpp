#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

#include <obs.hpp>

#include <functional>
#include <memory>

class QThread;
class QTimer;

// PTZ camera control (docs/26). A camera is driven over the network, never on the UI / video /
// audio threads: VISCA commands go out from a thread of their own ("PTZ thread"), NDI PTZ through
// the NDI input's receive thread. Protocols:
//   - VISCA over IP (Sony):   UDP 52381, Sony's header (most PTZ cameras: Sony, PTZOptics, NewTek...)
//   - VISCA over UDP:         UDP 1259, plain VISCA
//   - VISCA over TCP:         TCP 5678, plain VISCA (PTZOptics, many Chinese PTZ cameras)
//   - NDI:                    the NDI input's own connection (cameras offering NDI PTZ)
namespace Ptz {

enum class Protocol { None, ViscaSony, ViscaUdp, ViscaTcp, Ndi };
QString protocolName(Protocol protocol);
int defaultPort(Protocol protocol);

struct Settings {
	Protocol protocol = Protocol::None;
	QString host;
	int port = 52381;
	double panSpeed = 0.5;      // pan / tilt buttons, 0..1
	double zoomSpeed = 0.5;     // 0..1
	double focusSpeed = 0.3;    // 0..1
	double positionSpeed = 0.8; // going to a saved position (virtual inputs), 0..1
	bool tally = false;         // the camera's tally lamp lights while it is on air

	bool sameConnection(const Settings &o) const { return protocol == o.protocol && host == o.host && port == o.port; }
	QJsonObject toJson() const;
	static Settings fromJson(const QJsonObject &json);
};

// A camera position kept by a virtual input. VISCA: the absolute pan / tilt / zoom (and focus when it
// is manual) read from the camera. NDI has no way to read them: a preset slot in the camera instead.
struct Position {
	bool valid = false;
	int pan = 0, tilt = 0;            // raw VISCA values (as many hex digits as the camera answered)
	int panDigits = 4, tiltDigits = 4;
	int zoom = 0;
	int focus = -1;                   // -1 = auto focus
	int preset = -1;                  // NDI: the camera's preset slot (0..99)

	QJsonObject toJson() const;
	static Position fromJson(const QJsonObject &json);
};

// One camera. Lives on the UI thread; all its calls return at once (the network work is queued).
class Camera : public QObject {
	Q_OBJECT

public:
	enum class State { Off, Connecting, Connected, NoAnswer };

	// `thread`: the PTZ thread (VISCA). `ndiSource`: the NDI input, for Protocol::Ndi.
	Camera(QThread *thread, const Settings &settings, obs_source_t *ndiSource, QObject *parent = nullptr);
	~Camera() override;

	const Settings &settings() const { return current; }
	// Speeds and tally apply at once; a new address / protocol reconnects.
	void setSettings(const Settings &settings, obs_source_t *ndiSource);
	void reconnect();
	State state() const { return linkState; }
	QString stateText() const;
	bool autoFocus() const { return focusAuto; }

	// Continuous movement until stopped: pan -1 (left) .. 1 (right), tilt -1 (down) .. 1 (up).
	// 0, 0 stops. The same for zoom (+ in, - out) and focus (+ far, - near).
	void move(double pan, double tilt);
	void zoom(double speed);
	void focus(double speed);
	void stop(); // everything
	void setAutoFocus(bool on);
	void home();
	void setTally(bool on);

	// Where the camera is now; `done` runs on the UI thread (invalid if the camera did not answer).
	// NDI: stores the position in preset `ndiPreset` instead.
	void readPosition(int ndiPreset, std::function<void(const Position &)> done);
	void goTo(const Position &position);

	// Picture settings (PtzPicture.cpp): a VISCA command as is, and an inquiry whose answer comes
	// back on the UI thread (empty: no answer / not known by this camera). VISCA only.
	bool speaksVisca() const { return current.protocol != Protocol::Ndi && current.protocol != Protocol::None; }
	void command(const QByteArray &visca);
	void inquire(const QByteArray &visca, std::function<void(const QByteArray &reply)> done);

signals:
	void stateChanged();

private:
	class Link;
	struct Owner;
	void openLink();
	void toLink(std::function<void(Link *)> work);
	obs_source_t *ndi() const; // a new reference, or nullptr

	QThread *thread;
	Link *link = nullptr; // on the PTZ thread (VISCA)
	std::shared_ptr<Owner> owner; // lets the link reach this camera while it exists
	Settings current;
	OBSWeakSourceAutoRelease ndiSource;
	State linkState = State::Off;
	bool focusAuto = true;
	bool tallyOn = false;
	QTimer *ndiCheck = nullptr;
};

} // namespace Ptz
