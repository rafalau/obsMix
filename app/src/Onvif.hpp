#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <functional>

// Finds IP cameras on the network (ONVIF; docs/28): a WS-Discovery probe on every IPv4 interface,
// then each camera is asked for its name and RTSP streams (GetDeviceInformation, GetCapabilities,
// GetProfiles, GetStreamUri). Asynchronous (Qt network, UI thread, nothing blocks); the result
// comes back once, after ~3 s plus the cameras' answers.
namespace Onvif {

struct Camera {
	QString name;    // "PTZ_CAMERA_1"
	QString address; // "192.168.1.4"
	struct Stream {
		QString profile; // "MainProfile"
		QString url;     // rtsp://192.168.1.4:554/stream1
	};
	QVector<Stream> streams;
	QString error; // why the streams could not be read (e.g. a user and password are needed)
};

// `user` / `password`: for cameras that ask for them (WS-Security UsernameToken); empty = none.
void discover(const QString &user, const QString &password, QObject *context,
	      std::function<void(const QVector<Camera> &)> done);

} // namespace Onvif
