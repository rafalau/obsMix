#include "SplashScreen.hpp"
#include "Version.hpp"

#include <obs.h>

#include <QBuffer>
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSvgRenderer>

#include <algorithm>
#include <vector>

namespace {

constexpr int SplashWidth = 640;
constexpr int SplashHeight = 340;
constexpr int Margin = 40;
const char *LogoResource = ":/obsmix/logo.svg";

} // namespace

SplashScreen::SplashScreen() : QWidget(nullptr, Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
{
	setAttribute(Qt::WA_TranslucentBackground);
	setFixedSize(SplashWidth, SplashHeight);
	setWindowIcon(appIcon());
	if (QScreen *screen = QGuiApplication::primaryScreen())
		move(screen->availableGeometry().center() - rect().center());
}

SplashScreen::~SplashScreen() = default;

QPixmap SplashScreen::logo(int size, qreal dpr)
{
	QPixmap pm(QSize(size, size) * dpr);
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);
	QSvgRenderer renderer(QString::fromLatin1(LogoResource));
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	renderer.render(&p, QRectF(0, 0, size, size));
	return pm;
}

QIcon SplashScreen::appIcon()
{
	QIcon icon;
	for (int size : {16, 24, 32, 48, 64, 128, 256})
		icon.addPixmap(logo(size));
	return icon;
}

bool SplashScreen::writeIco(const QString &path)
{
	// ICO with PNG-compressed entries (supported since Windows Vista).
	const std::vector<int> sizes = {16, 20, 24, 32, 40, 48, 64, 128, 256};
	std::vector<QByteArray> images;
	for (int size : sizes) {
		QByteArray png;
		QBuffer buffer(&png);
		buffer.open(QIODevice::WriteOnly);
		logo(size).toImage().save(&buffer, "PNG");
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
		out << dim << dim << quint8(0) << quint8(0) << quint16(1) << quint16(32) << quint32(images[i].size())
		    << offset;
		offset += quint32(images[i].size());
	}
	for (const QByteArray &png : images)
		out.writeRawData(png.constData(), int(png.size()));
	return out.status() == QDataStream::Ok;
}

void SplashScreen::setProgress(int value, const QString &text)
{
	percent = std::clamp(value, 0, 100);
	status = text;
	repaint();
	// Startup runs on this thread: let the splash paint without accepting user input.
	QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void SplashScreen::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);

	// Card
	const QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
	QLinearGradient bg(card.topLeft(), card.bottomRight());
	bg.setColorAt(0.0, QColor(0x24, 0x2A, 0x31));
	bg.setColorAt(1.0, QColor(0x16, 0x18, 0x1D));
	p.setPen(QPen(QColor(0x34, 0x3D, 0x46), 1));
	p.setBrush(bg);
	p.drawRoundedRect(card, 16, 16);

	// Logo
	const int logoSize = 176;
	p.drawPixmap(Margin, 42, logo(logoSize, devicePixelRatioF()));

	// Wordmark: "obs" light + "Mix" bold
	const int textX = Margin + logoSize + 34;
	QFont light(QStringLiteral("Segoe UI"));
	light.setPixelSize(64);
	light.setWeight(QFont::Light);
	QFont bold = light;
	bold.setWeight(QFont::Bold);
	const int baseline = 128;
	p.setFont(light);
	p.setPen(QColor(0xB4, 0xBE, 0xC8));
	p.drawText(textX, baseline, QStringLiteral("obs"));
	const int obsWidth = QFontMetrics(light).horizontalAdvance(QStringLiteral("obs"));
	p.setFont(bold);
	p.setPen(Qt::white);
	p.drawText(textX + obsWidth, baseline, QStringLiteral("Mix"));

	QFont small(QStringLiteral("Segoe UI"));
	small.setPixelSize(16);
	p.setFont(small);
	p.setPen(QColor(0x9A, 0xA6, 0xB2));
	p.drawText(textX + 4, baseline + 34, tr("Live production switcher"));
	small.setPixelSize(13);
	p.setFont(small);
	p.setPen(QColor(0x6E, 0x7A, 0x86));
	// Only "32.2.2" from a build string like "32.2.2-2-gc59f629".
	const QString libobs = QString::fromUtf8(obs_get_version_string()).section(QLatin1Char('-'), 0, 0);
	p.drawText(textX + 4, baseline + 60, tr("version %1  ·  libobs %2").arg(QStringLiteral(OBSMIX_VERSION), libobs));

	// Progress bar
	const QRectF bar(Margin, height() - 52, width() - 2 * Margin, 8);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0x16, 0x18, 0x1D));
	p.drawRoundedRect(bar.adjusted(-1, -1, 1, 1), 5, 5);
	if (percent > 0) {
		QRectF fill = bar;
		fill.setWidth(bar.width() * percent / 100.0);
		QLinearGradient g(bar.topLeft(), bar.topRight());
		g.setColorAt(0.0, QColor(0xFF, 0x8C, 0x00));
		g.setColorAt(1.0, QColor(0x1D, 0xB9, 0x54));
		p.setBrush(g);
		p.drawRoundedRect(fill, 4, 4);
	}

	small.setPixelSize(13);
	p.setFont(small);
	p.setPen(QColor(0x9A, 0xA6, 0xB2));
	const QRectF statusRect(Margin, height() - 82, width() - 2 * Margin, 22);
	const QString elided = QFontMetrics(small).elidedText(status, Qt::ElideRight, int(statusRect.width()) - 60);
	p.drawText(statusRect, Qt::AlignLeft | Qt::AlignVCenter, elided);
	p.drawText(statusRect, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1%").arg(percent));
}
