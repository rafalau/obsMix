#include "Placeholder.hpp"

#include "Engine.hpp"
#include "Icons.hpp"
#include "VideoCall.hpp"

#include <QConicalGradient>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>

namespace Placeholder {

Kind kindOf(const Input *in)
{
	if (!in)
		return Kind::None;
	// Slides being made, then read (until the first one is on screen).
	if (in->photos && (in->photos->converting ||
			   (in->type == InputType::Slides && in->photos->scanning && in->photos->files.isEmpty())))
		return Kind::Loading;
	if (in->deviceMissing || in->released)
		return in->type == InputType::AudioInput ? Kind::OfflineAudio : Kind::OfflineVideo;
	if (in->type == InputType::AudioInput)
		return Kind::Microphone;
	if (in->type == InputType::Call && !VideoCall::guestConnected(in->source))
		return Kind::Call;
	if (in->type == InputType::Video) {
		if (in->audioFile)
			return Kind::Music;
		OBSDataAutoRelease settings = obs_source_get_settings(in->source);
		if (Engine::isAudioFile(QString::fromUtf8(obs_data_get_string(settings, "local_file"))))
			return Kind::Music;
	}
	if (in->type == InputType::List && !in->list.empty() &&
	    std::all_of(in->list.begin(), in->list.end(), [](const ListItem &item) { return Engine::isAudioFile(item.path); }))
		return Kind::Music;
	return Kind::None;
}

namespace {

QImage draw(Kind kind)
{
	const int w = 960, h = 540;
	QImage image(w, h, QImage::Format_RGBA8888_Premultiplied);
	QPainter p(&image);
	p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);

	const bool offline = kind == Kind::OfflineVideo || kind == Kind::OfflineAudio;
	// Deep blue-violet, lighter in the middle (red when the device is not connected).
	const QColor accent = kind == Kind::Loading ? QColor(0x8B, 0x6C, 0xFF)
			      : offline ? QColor(0xE0, 0x30, 0x30)
				      : kind == Kind::Microphone ? QColor(0x2E, 0x6B, 0xFF)
				      : kind == Kind::Call	 ? QColor(0x1F, 0xA8, 0x9A)
								 : QColor(0x9B, 0x4D, 0xFF);
	QLinearGradient base(0, 0, w, h);
	base.setColorAt(0.0, QColor(0x0B, 0x10, 0x1C));
	base.setColorAt(1.0, QColor(0x14, 0x0F, 0x24));
	p.fillRect(image.rect(), base);
	QRadialGradient glow(QPointF(w / 2.0, h / 2.0), h * 0.62);
	QColor inner = accent;
	inner.setAlpha(110);
	QColor outer = accent;
	outer.setAlpha(0);
	glow.setColorAt(0.0, inner);
	glow.setColorAt(1.0, outer);
	p.fillRect(image.rect(), glow);

	QFont font(QStringLiteral("Segoe UI"));
	font.setPixelSize(26);
	font.setWeight(QFont::DemiBold);
	font.setLetterSpacing(QFont::AbsoluteSpacing, 6);
	if (kind == Kind::Loading) {
		// Only the label: the spinner turns above it (spinner()).
		p.setFont(font);
		p.setPen(QColor(255, 255, 255, 210));
		p.drawText(QRectF(0, h - 112, w, 40), Qt::AlignCenter, QStringLiteral("LOADING SLIDES"));
		return image;
	}

	// Sound waves: rings around the icon, fading outwards.
	const QPointF centre(w / 2.0, h / 2.0 - 10);
	for (int i = 0; i < 4; i++) {
		QColor ring(255, 255, 255, 60 - i * 13);
		p.setPen(QPen(ring, 3.0 - i * 0.5));
		p.setBrush(Qt::NoBrush);
		const double r = 118 + i * 46;
		p.drawEllipse(centre, r, r);
	}
	// A disc behind the icon.
	QRadialGradient disc(centre, 100);
	disc.setColorAt(0.0, QColor(255, 255, 255, 40));
	disc.setColorAt(1.0, QColor(255, 255, 255, 12));
	p.setPen(QPen(QColor(255, 255, 255, 90), 2));
	p.setBrush(disc);
	p.drawEllipse(centre, 96, 96);

	const double size = 120;
	const Icons::Glyph glyph = (kind == Kind::OfflineVideo || kind == Kind::Call)        ? Icons::Glyph::Camera
				   : (kind == Kind::Microphone || kind == Kind::OfflineAudio) ? Icons::Glyph::Microphone
											      : Icons::Glyph::Headphones;
	Icons::paint(p, glyph, QRectF(centre.x() - size / 2, centre.y() - size / 2, size, size), Qt::white);
	if (offline) {
		// Struck through: not connected.
		p.setPen(QPen(QColor(0xFF, 0x45, 0x45), 12, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(centre + QPointF(-78, -78), centre + QPointF(78, 78));
	}

	// Label under it, spaced out.
	p.setFont(font);
	p.setPen(QColor(255, 255, 255, 200));
	if (offline) {
		font.setPixelSize(40);
		font.setWeight(QFont::Bold);
		p.setFont(font);
		p.setPen(QColor(0xFF, 0x55, 0x55));
		p.drawText(QRectF(0, h - 112, w, 50), Qt::AlignCenter, QStringLiteral("OFFLINE"));
		font.setPixelSize(22);
		font.setWeight(QFont::DemiBold);
		font.setLetterSpacing(QFont::AbsoluteSpacing, 3);
		p.setFont(font);
		p.setPen(QColor(255, 255, 255, 190));
		p.drawText(QRectF(0, h - 62, w, 34), Qt::AlignCenter, QStringLiteral("DEVICE NOT CONNECTED"));
	} else {
		p.drawText(QRectF(0, h - 92, w, 40), Qt::AlignCenter,
			   kind == Kind::Microphone ? QStringLiteral("AUDIO INPUT")
			   : kind == Kind::Call     ? QStringLiteral("WAITING FOR GUEST")
						    : QStringLiteral("MUSIC"));
	}
	return image;
}

} // namespace

const QImage &image(Kind kind)
{
	static const QImage microphone = draw(Kind::Microphone);
	static const QImage music = draw(Kind::Music);
	static const QImage call = draw(Kind::Call);
	static const QImage offlineVideo = draw(Kind::OfflineVideo);
	static const QImage offlineAudio = draw(Kind::OfflineAudio);
	static const QImage loading = draw(Kind::Loading);
	static const QImage none;
	switch (kind) {
	case Kind::Microphone:
		return microphone;
	case Kind::Music:
		return music;
	case Kind::Call:
		return call;
	case Kind::OfflineVideo:
		return offlineVideo;
	case Kind::OfflineAudio:
		return offlineAudio;
	case Kind::Loading:
		return loading;
	default:
		return none;
	}
}

const QImage &spinner()
{
	static const QImage ring = [] {
		const int size = 200;
		QImage image(size, size, QImage::Format_RGBA8888_Premultiplied);
		image.fill(Qt::transparent);
		QPainter p(&image);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF circle(20, 20, size - 40, size - 40);
		p.setPen(QPen(QColor(255, 255, 255, 40), 12));
		p.drawEllipse(circle);
		// A bright arc fading into its tail (the image turns clockwise).
		QConicalGradient arc(circle.center(), 90);
		arc.setColorAt(0.0, QColor(0xB9, 0xA8, 0xFF, 255));
		arc.setColorAt(0.3, QColor(0x8B, 0x6C, 0xFF, 0));
		arc.setColorAt(1.0, QColor(0x8B, 0x6C, 0xFF, 0));
		p.setPen(QPen(QBrush(arc), 12, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(circle, 90 * 16, 110 * 16);
		return image;
	}();
	return ring;
}

} // namespace Placeholder
