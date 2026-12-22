#include "SupportWindow.hpp"

#include "Widgets.hpp"

#include <qrcodegen.hpp>

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDesktopServices>
#include <QDialog>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>

namespace {

// What the last manifest brought; before any (first start, no network) what the installer brought: support.json next
// to obsmix.exe, written from release.local.json.
QString supportValue(const QString &key)
{
	QSettings settings;
	const QString saved = QStringLiteral("support/") + key;
	if (settings.contains(saved))
		return settings.value(saved).toString().trimmed();
	QFile f(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("support.json")));
	if (!f.open(QIODevice::ReadOnly)) // a few hundred bytes, read when the menu opens
		return {};
	return QJsonDocument::fromJson(f.readAll()).object().value(key).toString().trimmed();
}

QString pixCode()
{
	return supportValue(QStringLiteral("pix"));
}

QString paypalLink()
{
	return supportValue(QStringLiteral("paypal"));
}

// The QR code, black on white with its quiet zone, `side` pixels square.
QPixmap qrPicture(const QString &text, int side)
{
	const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
	const int n = qr.getSize() + 8; // four modules of quiet zone on each side
	QImage image(n, n, QImage::Format_RGB32);
	image.fill(Qt::white);
	for (int y = 0; y < qr.getSize(); y++)
		for (int x = 0; x < qr.getSize(); x++)
			if (qr.getModule(x, y))
				image.setPixel(x + 4, y + 4, qRgb(0, 0, 0));
	// Whole pixels per module: a sharp code any phone reads.
	const int scale = std::max(1, side / n);
	return QPixmap::fromImage(image.scaled(n * scale, n * scale, Qt::IgnoreAspectRatio, Qt::FastTransformation));
}

} // namespace

namespace SupportWindow {

bool available()
{
	return !pixCode().isEmpty() || !paypalLink().isEmpty();
}

void show(QWidget *parent)
{
	QDialog dialog(parent);
	dialog.setWindowTitle(QObject::tr("Support obsMix"));
	dialog.setStyleSheet(QStringLiteral("QLabel { background: transparent; }")); // not the page look of Settings
	auto *l = new QVBoxLayout(&dialog);
	l->setContentsMargins(28, 22, 28, 22);
	l->setSpacing(10);
	auto *title = new QLabel(QObject::tr("Support obsMix"), &dialog);
	title->setStyleSheet(QStringLiteral("font-size: 16pt; font-weight: bold;"));
	l->addWidget(title);
	auto *text = new QLabel(QObject::tr("obsMix is free and always will be. If it helps your work, any amount helps "
					    "keep it going. Thank you!"),
				&dialog);
	text->setWordWrap(true);
	text->setMinimumWidth(380);
	l->addWidget(text);

	const QString pix = pixCode();
	if (!pix.isEmpty()) {
		l->addSpacing(8);
		auto *pixTitle = new QLabel(QObject::tr("PIX (Brazil): scan it with your bank's app"), &dialog);
		pixTitle->setStyleSheet(QStringLiteral("font-weight: 600;"));
		l->addWidget(pixTitle);
		auto *code = new QLabel(&dialog);
		code->setPixmap(qrPicture(pix, 260));
		code->setAlignment(Qt::AlignCenter);
		l->addWidget(code);
		auto *copy = new QPushButton(QObject::tr("Copy PIX code (copy and paste)"), &dialog);
		auto *copied = new QLabel(&dialog);
		copied->setObjectName(QStringLiteral("hint"));
		copied->setAlignment(Qt::AlignCenter);
		QObject::connect(copy, &QPushButton::clicked, &dialog, [pix, copied] {
			QApplication::clipboard()->setText(pix);
			copied->setText(QObject::tr("Copied: paste it in your bank's app (PIX > Copy and paste)."));
		});
		l->addWidget(copy);
		l->addWidget(copied);
	}

	const QString paypal = paypalLink();
	if (!paypal.isEmpty()) {
		l->addSpacing(8);
		auto *donate = new QPushButton(QObject::tr("Donate with PayPal (any country)"), &dialog);
		QObject::connect(donate, &QPushButton::clicked, &dialog, [paypal] { QDesktopServices::openUrl(QUrl(paypal)); });
		l->addWidget(donate);
	}

	l->addSpacing(8);
	auto *buttons = new QHBoxLayout;
	buttons->addStretch(1);
	auto *close = new QPushButton(QObject::tr("Close"), &dialog);
	close->setDefault(true);
	QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
	buttons->addWidget(close);
	l->addLayout(buttons);
	dialog.exec();
}

} // namespace SupportWindow
