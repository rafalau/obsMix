#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>
#include <QWidget>

class QSvgRenderer;

// Startup splash: logo, name and a progress bar that follows the real startup steps
// (graphics, every plugin loaded, audio). Repaints synchronously because startup
// runs on the GUI thread.
class SplashScreen : public QWidget {
	Q_OBJECT

public:
	SplashScreen();
	~SplashScreen() override;

	void setProgress(int percent, const QString &status);

	// The logo, rendered from the SVG resource (used for the splash and the window icon).
	static QPixmap logo(int size, qreal devicePixelRatio = 1.0);
	static QIcon appIcon();
	// Writes a multi-size Windows .ico (PNG entries) of the logo.
	static bool writeIco(const QString &path);

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	int percent = 0;
	QString status;
};
