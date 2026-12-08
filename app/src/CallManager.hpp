#pragma once

#include <QWidget>

class CallCameraPanel;
class CallStatsPanel;
class Engine;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
struct Input;

// Call Manager (docs/25): one window for the Video Call inputs - which call (top), the guest's state
// and statistics, full control of the guest (microphone, camera, devices, picture size, frame rate,
// bitrate, audio processing, locking their own controls), the return feed (Output, audio mix,
// quality, peer to peer only) and the chat. Every change is a setting of the input, applied by the
// call at once and kept in the project. Refreshed twice a second.
class CallManager : public QWidget {
	Q_OBJECT

public:
	static void showFor(Engine *engine, Input *input, QWidget *parent);

private:
	CallManager(Engine *engine, QWidget *parent);
	void select(Input *input);
	void refresh();
	Input *current() const;
	void fillCalls();

	Engine *engine;
	int inputId = 0;
	bool updating = false;
	QComboBox *calls = nullptr;
	QLabel *state = nullptr, *link = nullptr;
	CallStatsPanel *stats = nullptr; // the connection: bandwidth, loss, delay
	QPushButton *mic = nullptr, *cam = nullptr, *selfView = nullptr; // selfView: the guest's own picture
	QComboBox *camDevice = nullptr, *micDevice = nullptr, *size = nullptr, *fps = nullptr, *guestKbps = nullptr;
	QCheckBox *agc = nullptr, *ns = nullptr, *ec = nullptr, *locked = nullptr, *p2p = nullptr,
		  *autoReconnect = nullptr;
	QComboBox *selfCorner = nullptr;
	CallCameraPanel *cameraPanel = nullptr; // the guest's webcam controls
	QComboBox *videoSource = nullptr, *audioSource = nullptr, *quality = nullptr;
	QListWidget *chat = nullptr;
	QLineEdit *chatText = nullptr;
	int chatShown = 0;
};
