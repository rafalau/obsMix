// obsMix Controller: a page of widgets (buttons, title texts, score, timer, lists, volume, T-Bar) that
// drives obsMix through its API (docs/44). A program of its own: it runs on this computer or another.
#include "ControllerWindow.hpp"
#include "NetFinder.hpp"
#include "Theme.hpp"

#include <QApplication>
#include <QEvent>
#include <QIcon>

namespace {

// No tooltips anywhere (as in obsMix).
class NoToolTips : public QObject {
protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (event->type() == QEvent::ToolTip)
			return true;
		return QObject::eventFilter(watched, event);
	}
};

} // namespace

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QApplication::setApplicationName(QStringLiteral("obsMix Controller"));
	QApplication::setOrganizationName(QStringLiteral("obsMix"));
	QApplication::setStyle(QStringLiteral("Fusion"));
	app.setStyleSheet(Theme::styleSheet());
	app.installEventFilter(new NoToolTips);
	QApplication::setWindowIcon(QIcon(QStringLiteral(":/controller/logo.svg")));

	NetFinder::instance(); // listens for obsMix computers from the start (their RTSP Outputs, docs/44)
	ControllerWindow window;
	// A page given on the command line (a double click on a .obsmixctl file).
	const QStringList args = QApplication::arguments();
	if (args.size() > 1 && args.last().endsWith(QLatin1String(".obsmixctl"), Qt::CaseInsensitive))
		window.openPage(args.last());
	window.placeWindow();
	window.show();
	return app.exec();
}
