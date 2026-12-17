// obsMix Controller: a page of widgets (buttons, title texts, score, timer, lists, volume, T-Bar) that
// drives obsMix through its API (docs/44). A program of its own: it runs on this computer or another.
#include "ControllerWindow.hpp"
#include "Language.hpp"
#include "NetFinder.hpp"
#include "Theme.hpp"
#if !defined(_WIN32) && !defined(__APPLE__)
#include "LinuxWindows.hpp"
#endif

#include <QApplication>
#include <QBuffer>
#include <QDataStream>
#include <QEvent>
#include <QFile>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

#include <vector>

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

// Developer tool: the Windows icon from the logo (resources/controller.ico), PNG entries as obsMix's.
bool writeIco(const QString &path)
{
	QSvgRenderer svg(QStringLiteral(":/controller/logo.svg"));
	const std::vector<int> sizes = {16, 20, 24, 32, 40, 48, 64, 128, 256};
	std::vector<QByteArray> images;
	for (int size : sizes) {
		QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);
		QPainter p(&image);
		p.setRenderHint(QPainter::Antialiasing);
		svg.render(&p);
		p.end();
		QByteArray png;
		QBuffer buffer(&png);
		buffer.open(QIODevice::WriteOnly);
		image.save(&buffer, "PNG");
		images.push_back(png);
	}
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly))
		return false;
	QDataStream out(&file);
	out.setByteOrder(QDataStream::LittleEndian);
	out << quint16(0) << quint16(1) << quint16(sizes.size());
	quint32 offset = 6 + 16 * quint32(sizes.size());
	for (size_t i = 0; i < sizes.size(); i++) {
		const quint8 dim = sizes[i] >= 256 ? 0 : quint8(sizes[i]);
		out << dim << dim << quint8(0) << quint8(0) << quint16(1) << quint16(32) << quint32(images[i].size()) << offset;
		offset += quint32(images[i].size());
	}
	for (const QByteArray &png : images)
		out.writeRawData(png.constData(), int(png.size()));
	return out.status() == QDataStream::Ok;
}

} // namespace

int main(int argc, char **argv)
{
#if !defined(_WIN32) && !defined(__APPLE__)
	// Linux: through XWayland like obsMix. As a native Wayland window on GNOME, Qt drew its own frame
	// around it (a white border on the left, a title bar unlike every other window).
	if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
		qputenv("QT_QPA_PLATFORM", "xcb");
#endif
	QApplication app(argc, argv);
#if !defined(_WIN32) && !defined(__APPLE__)
	LinuxWindows::install(app); // no false "not responding" from GNOME over XWayland
#endif
	// --write-icon <file.ico>: regenerate the Windows icon from the logo (developer tool).
	const QStringList given = QApplication::arguments();
	const qsizetype iconArg = given.indexOf(QStringLiteral("--write-icon"));
	if (iconArg >= 0 && iconArg + 1 < given.size())
		return writeIco(given[iconArg + 1]) ? 0 : 1;
	QApplication::setApplicationName(QStringLiteral("obsMix Controller"));
	QApplication::setOrganizationName(QStringLiteral("obsMix"));
	Language::install(&app); // the language chosen in obsMix's Settings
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
