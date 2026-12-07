#pragma once

#include <QGroupBox>
#include <QJsonObject>
#include <QMap>

class QCheckBox;
class QLabel;
class QSlider;
class QTimer;
class QVBoxLayout;

// Call Manager > Guest Camera (docs/25): the guest's webcam controls, set from obsMix - white balance, exposure,
// focus (automatic or a fixed value), brightness, contrast, saturation, sharpness, zoom. Only the controls the
// guest's camera and browser offer appear (the page reports them). Each change goes to the input's settings
// ("call_camera", kept in the project) and the page applies it at once, and again whenever the camera reopens.
class CallCameraPanel : public QGroupBox {
	Q_OBJECT

public:
	explicit CallCameraPanel(QWidget *parent = nullptr);
	// caps / now: what the page reports (camCaps, camNow); wanted: the input's call_camera.
	void show(const QJsonObject &caps, const QJsonObject &now, const QJsonObject &wanted);

signals:
	void changed(const QJsonObject &wanted);

private:
	struct Row {
		QCheckBox *automatic = nullptr; // the pair's mode key ('manual' when off)
		QSlider *slider = nullptr;
		QLabel *value = nullptr;
		QString modeKey, valueKey;
		double min = 0, max = 1, step = 1;
	};
	void rebuild(const QJsonObject &caps);
	void addRow(const QJsonObject &caps, const QString &title, const QString &modeKey, const QString &valueKey);
	double valueOf(const Row &row) const;
	void showValue(Row &row, double v);
	void emitSoon();

	QVBoxLayout *rows = nullptr;
	QLabel *none = nullptr;
	QString shownCaps;
	QList<Row> list;
	QJsonObject wanted;
	QTimer *send = nullptr;
	bool updating = false;
};
