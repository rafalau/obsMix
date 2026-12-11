#include "ShortcutsLook.hpp"

#include "Engine.hpp"
#include "Theme.hpp"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace ShortcutsLook {

namespace {
// Line icons of the three kinds of trigger, drawn (no image files).
void drawSource(QPainter &p, Source s, const QRectF &r)
{
	p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 3, 3);
	const qreal x = r.x(), y = r.y(), w = r.width(), h = r.height();
	if (s == Source::Keyboard) {
		for (int row = 0; row < 2; row++)
			for (int i = 0; i < 5; i++)
				p.drawLine(QPointF(x + w * (0.16 + i * 0.16), y + h * (0.3 + row * 0.22)),
					   QPointF(x + w * (0.22 + i * 0.16), y + h * (0.3 + row * 0.22)));
		p.drawLine(QPointF(x + w * 0.3, y + h * 0.74), QPointF(x + w * 0.7, y + h * 0.74));
	} else if (s == Source::Midi) {
		for (int i = 0; i < 3; i++)
			p.drawEllipse(QPointF(x + w * (0.26 + i * 0.24), y + h * 0.34), h * 0.12, h * 0.12);
		for (int i = 0; i < 4; i++)
			p.drawLine(QPointF(x + w * (0.2 + i * 0.2), y + h * 0.6), QPointF(x + w * (0.2 + i * 0.2), y + h * 0.84));
	} else if (s == Source::Deck) {
		const qreal k = h * 0.26;
		for (int row = 0; row < 2; row++)
			for (int i = 0; i < 3; i++)
				p.drawRoundedRect(QRectF(x + w * (0.15 + i * 0.27), y + h * (0.18 + row * 0.36), k, k), 1, 1);
	}
}

} // namespace

QString windowStyle()
{
	return Theme::styleSheet() + QStringLiteral(R"(
QDialog { background: #1B1D23; }
QWidget#body, QScrollArea#scroll, QScrollArea#scroll > QWidget > QWidget { background: #1B1D23; }
QWidget#header, QWidget#footer { background: #23262E; }
QWidget#header { border-bottom: 1px solid #3A4050; }
QWidget#footer { border-top: 1px solid #3A4050; }
QLabel, QWidget#row { background: transparent; }
QLabel#title { font-size: 13pt; font-weight: 600; color: #FFFFFF; }
QLabel#subtitle, QLabel#hint { color: #A3ABBA; font-size: 9pt; }
QLabel#badge { background: #8B6CFF; color: #FFFFFF; border-radius: 11px; font-weight: 700; font-size: 9pt; }
QLabel#step { color: #FFFFFF; font-weight: 600; font-size: 9pt; }
QLabel#field { color: #8E99A4; font-size: 8pt; font-weight: 600; }
QLabel#does { background: #23262E; border-radius: 8px; padding: 10px 14px; color: #A3ABBA; }
QLineEdit, QComboBox { background: #16181D; border: 1px solid #565D6E; border-radius: 6px; padding: 6px 10px; min-height: 20px; }
QLineEdit:focus, QComboBox:focus { border-color: #8B6CFF; }
QComboBox::drop-down { border: none; width: 28px; }
QComboBox::down-arrow { image: url(:/obsmix/chevron.svg); width: 12px; height: 12px; }
QComboBox QAbstractItemView { background: #23262E; selection-background-color: #4B3A99; }
QPushButton#primary { background: #8B6CFF; color: #FFFFFF; font-weight: 600; border-radius: 6px; padding: 8px 22px; }
QPushButton#primary:hover { background: #A994FF; }
QPushButton#primary:pressed { background: #7458F0; }
QPushButton#secondary { background: #343945; border: 1px solid #565D6E; border-radius: 6px; padding: 8px 16px; }
QPushButton#secondary:hover { border-color: #6F7A85; background: #323A43; }
QPushButton#trigger { background: #16181D; border: 1px solid #565D6E; border-radius: 10px; padding: 0; }
QPushButton#trigger:hover { border-color: #8B6CFF; background: #0E151C; }
QPushButton#trigger:checked { background: #2A2445; border: 2px dashed #8B6CFF; }
QLabel#triggerTitle { color: #FFFFFF; font-size: 13pt; font-weight: 600; }
QLabel#triggerDetail { color: #A3ABBA; }
QLabel#triggerState { color: #B9A8FF; font-size: 9pt; }
QFrame#segments { background: #16181D; border: 1px solid #565D6E; border-radius: 8px; }
QPushButton#segment { background: transparent; color: #A3ABBA; border: none; border-radius: 6px; padding: 6px 18px; }
QPushButton#segment:hover { color: #FFFFFF; }
QPushButton#segment:checked { background: #8B6CFF; color: #FFFFFF; font-weight: 600; }
QPushButton#chip { background: #23262E; border: 1px solid #565D6E; border-radius: 13px; padding: 4px 12px; color: #C8C8C8; }
QPushButton#chip:hover { border-color: #6F7A85; color: #FFFFFF; }
QPushButton#chip:checked { background: #2A2445; border-color: #8B6CFF; color: #FFFFFF; }
QPushButton#option { background: #16181D; border: 2px solid #3A4050; border-radius: 10px; padding: 0; }
QPushButton#option:hover { border-color: #565D6E; }
QPushButton#option:checked { background: #2A2445; border-color: #8B6CFF; }
QLabel#optionTitle { color: #FFFFFF; font-weight: 600; }
QLabel#optionDetail { color: #A3ABBA; font-size: 9pt; }
QTreeWidget { background: #16181D; border: 1px solid #3A4050; border-radius: 8px; outline: none; }
QTreeWidget::item { padding: 3px 0; }
QTreeWidget::item:selected { background: #4B3A99; color: #FFFFFF; }
QTreeWidget::item:hover:!selected { background: #161D25; }
QHeaderView::section { background: #1B1D23; color: #8E99A4; border: none; border-bottom: 1px solid #3A4050; padding: 6px 10px; font-size: 8pt; font-weight: 600; }
QLabel#keycap { background: #23262E; border: 1px solid #565D6E; border-bottom: 3px solid #565D6E; border-radius: 6px; color: #FFFFFF; font-weight: 700; padding: 2px 8px; }
QLabel#rowSource { color: #FFFFFF; }
QPushButton#rowButton { background: transparent; border: 1px solid #565D6E; border-radius: 5px; padding: 3px 10px; color: #C8C8C8; font-size: 9pt; }
QPushButton#rowButton:hover { border-color: #8B6CFF; color: #FFFFFF; }
QPushButton#rowButton, QPushButton#primary, QWidget#footer QPushButton { min-width: 0; min-height: 0; }
QLabel#emptyTitle { color: #FFFFFF; font-size: 14pt; font-weight: 600; }
)");
}

QString inputLabel(Engine *engine, const QString &input)
{
	if (input.isEmpty())
		return QString();
	if (input == QLatin1String("0"))
		return QObject::tr("Preview");
	if (input == QLatin1String("-1"))
		return QObject::tr("Output");
	for (const auto &in : engine->inputs())
		if (in->key == input)
			return QStringLiteral("%1 · %2").arg(engine->numberText(in.get())).arg(in->name);
	return QObject::tr("(input removed)");
}

Look lookOf(const ShortcutTrigger &s)
{
	Look l;
	if (!s.deckKey.isEmpty()) {
		// "Key 2 (Stream Deck Original)"
		static const QRegularExpression re(QStringLiteral("^(.*?)\\s*\\((.*)\\)$"));
		const auto m = re.match(s.deckLabel);
		const QString key = m.hasMatch() ? m.captured(1) : s.deckLabel;
		l.source = Source::Deck;
		l.cap = QString(key).remove(QRegularExpression(QStringLiteral("[^0-9]")));
		if (l.cap.isEmpty())
			l.cap = key;
		l.kind = QObject::tr("Stream Deck");
		l.title = QStringLiteral("%1 · %2").arg(l.kind, key);
		l.detail = m.hasMatch() ? m.captured(2) : QString();
	} else if (s.midiKind) {
		const bool note = s.midiKind == MidiInput::Message::Note;
		l.source = Source::Midi;
		l.cap = QString::number(s.midiNumber);
		l.kind = note ? QObject::tr("MIDI · Note") : QObject::tr("MIDI · Control");
		l.title = QStringLiteral("%1 %2").arg(l.kind).arg(s.midiNumber);
		l.detail = QObject::tr("Channel %1 · %2").arg(s.midiChannel).arg(s.midiPort);
	} else if (!s.key.isEmpty()) {
		l.source = Source::Keyboard;
		l.cap = s.key.toString(QKeySequence::NativeText);
		l.kind = QObject::tr("Keyboard");
		l.title = l.cap;
		l.detail = l.kind;
	}
	return l;
}

QPixmap sourcePixmap(const QVector<Source> &sources, const QColor &colour)
{
	const qreal dpr = qApp->devicePixelRatio();
	const int w = 34, h = 24, gap = 18;
	const int total = int(sources.size()) * w + (int(sources.size()) - 1) * gap;
	QPixmap pm(QSize(total, h) * dpr);
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(colour, 1.6));
	p.setBrush(Qt::NoBrush);
	for (int i = 0; i < sources.size(); i++)
		drawSource(p, sources[i], QRectF(i * (w + gap), 0, w, h));
	return pm;
}

// The two looks of a Stream Deck key: its name with the tally colour, or the input's picture in a red border.
QPixmap keyPixmap(bool picture)
{
	const qreal dpr = qApp->devicePixelRatio();
	const int s = 56;
	QPixmap pm(QSize(s, s) * dpr);
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	QPainterPath key;
	key.addRoundedRect(QRectF(0, 0, s, s), 7, 7);
	if (picture) {
		QLinearGradient sky(0, 0, s * 0.4, s);
		sky.setColorAt(0, QColor(0x6C, 0x8F, 0xB3));
		sky.setColorAt(0.55, QColor(0x2C, 0x3E, 0x50));
		sky.setColorAt(1, QColor(0x1A, 0x25, 0x30));
		p.fillPath(key, sky);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x14, 0x1C, 0x24));
		p.drawEllipse(QPointF(s * 0.5, s * 0.62), s * 0.16, s * 0.16); // a person
		p.drawRoundedRect(QRectF(s * 0.26, s * 0.76, s * 0.48, s * 0.3), 8, 8);
	} else {
		p.fillPath(key, Qt::black);
		p.setPen(Qt::white);
		QFont f = p.font();
		f.setPixelSize(10);
		f.setBold(true);
		p.setFont(f);
		p.drawText(QRectF(0, 0, s, s), Qt::AlignCenter, QStringLiteral("CAM 2"));
	}
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(0xE3, 0x16, 0x13), 4));
	p.drawRoundedRect(QRectF(2, 2, s - 4, s - 4), 6, 6);
	return pm;
}

QLabel *transparentLabel(const QString &text, const char *name, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QLatin1String(name));
	l->setAttribute(Qt::WA_TransparentForMouseEvents);
	return l;
}

// "1  WHEN I USE"
QWidget *stepHeading(int number, const QString &text, QWidget *parent)
{
	auto *w = new QWidget(parent);
	w->setObjectName(QStringLiteral("row"));
	auto *l = new QHBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(10);
	if (number > 0) {
		auto *badge = new QLabel(QString::number(number), w);
		badge->setObjectName(QStringLiteral("badge"));
		badge->setFixedSize(22, 22);
		badge->setAlignment(Qt::AlignCenter);
		l->addWidget(badge);
	}
	auto *label = new QLabel(text.toUpper(), w);
	label->setObjectName(QStringLiteral("step"));
	QFont f = label->font();
	f.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
	label->setFont(f);
	l->addWidget(label);
	l->addStretch();
	return w;
}

// The shortcut's trigger, one field for everything: click it, then use a keyboard key, a MIDI button / fader
// or a Stream Deck key (obsMix Shortcut action). It keeps the last thing that came in: pressed and held, the
// press; pressed and let go, the release (On press / On release under it shows it and can change it). It
// listens until it is clicked again or something else is clicked.
QPushButton *optionCard(const QPixmap &picture, const QString &titleText, const QString &detailText, QWidget *parent)
{
	auto *b = new QPushButton(parent);
	b->setObjectName(QStringLiteral("option"));
	b->setCheckable(true);
	b->setMinimumHeight(80);
	b->setCursor(Qt::PointingHandCursor);
	auto *l = new QHBoxLayout(b);
	l->setContentsMargins(12, 10, 12, 10);
	l->setSpacing(14);
	auto *pic = transparentLabel(QString(), "optionPicture", b);
	pic->setPixmap(picture);
	l->addWidget(pic);
	auto *texts = new QVBoxLayout;
	texts->setSpacing(3);
	texts->addStretch();
	texts->addWidget(transparentLabel(titleText, "optionTitle", b));
	auto *d = transparentLabel(detailText, "optionDetail", b);
	d->setWordWrap(true);
	texts->addWidget(d);
	texts->addStretch();
	l->addLayout(texts, 1);
	return b;
}

QLabel *fieldLabel(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text.toUpper(), parent);
	l->setObjectName(QStringLiteral("field"));
	return l;
}

QPushButton *button(const QString &text, const char *name, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setObjectName(QLatin1String(name));
	b->setAutoDefault(false);
	b->setCursor(Qt::PointingHandCursor);
	return b;
}

// Add / edit one shortcut, as a sentence: 1 when I use (the trigger, on press or on release), 2 obsMix does
// (the function), 3 on (the input, the value, a note); for a Stream Deck key, what the key shows.
} // namespace ShortcutsLook
