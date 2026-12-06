#include "InputTile.hpp"
#include "AudioMixer.hpp"
#include "LevelMeter.hpp"
#include "Placeholder.hpp"

#include "Engine.hpp"
#include "Icons.hpp"
#include "ObsDisplay.hpp"
#include "Theme.hpp"

#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QHBoxLayout>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

static constexpr int MeterHeight = 6; // novo visual: the level meter under the picture
static constexpr int TileWidth = 208 + 4; // novo visual: + the 2 px edge on both sides
static constexpr int ThumbHeight = 118;
static constexpr int RowHeight = 18;
static constexpr int StripWidth = 24; // a minimized input
static constexpr int SpeedWidth = 38; // the speed strip
static constexpr const char *InputMime = InputTile::Mime;

namespace {

// The minimized input: the header colour, the number at the top and the name going up.
class Strip : public QWidget {
public:
	explicit Strip(QWidget *parent) : QWidget(parent) {}
	QColor colour;
	QString number, name;

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), colour);
		p.setPen(Qt::white);
		p.drawText(QRect(0, 4, width(), 18), Qt::AlignCenter, number);
		p.translate(0, height() - 6);
		p.rotate(-90);
		const int length = height() - 34;
		p.drawText(QRect(0, 0, length, width()), Qt::AlignLeft | Qt::AlignVCenter,
			   fontMetrics().elidedText(name, Qt::ElideRight, length));
	}
};

// The speed slider: a thin groove with tick marks on both sides (a style sheet hides Qt's own).
class SpeedSlider : public QSlider {
public:
	explicit SpeedSlider(QWidget *parent) : QSlider(Qt::Vertical, parent) {}

protected:
	void paintEvent(QPaintEvent *event) override
	{
		QSlider::paintEvent(event);
		QPainter p(this);
		p.setPen(QColor(0x9A, 0xA0, 0xA6));
		QStyleOptionSlider option;
		initStyleOption(&option);
		const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
		const int span = height() - handle.height();
		const int cx = width() / 2;
		for (int v = 0; v <= maximum(); v += tickInterval()) {
			const int y = handle.height() / 2 + QStyle::sliderPositionFromValue(minimum(), maximum(), std::max(v, minimum()), span, true);
			p.drawLine(cx - 15, y, cx - 12, y);
			p.drawLine(cx + 12, y, cx + 15, y);
		}
	}
};

} // namespace

InputTile::InputTile(Engine *engine_, Input *input, QWidget *parent) : QFrame(parent), engine(engine_), in(input)
{
	setFixedWidth(TileWidth);
	setAcceptDrops(true);
	applyLook();

	auto *outer = new QHBoxLayout(this);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->setSpacing(0);
	body = new QWidget(this);
	strip = new Strip(this);
	strip->setFixedWidth(StripWidth);
	strip->hide();
	outer->addWidget(body);
	outer->addWidget(strip);
	speedPanel = makeSpeedPanel();
	speedPanel->hide();
	outer->addWidget(speedPanel);
	auto *layout = new QVBoxLayout(body);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	header = new QWidget(this);
	header->setFixedHeight(26);
	header->setAttribute(Qt::WA_StyledBackground);
	auto *headerLayout = new QHBoxLayout(header);
	headerLayout->setContentsMargins(3, 0, 2, 0);
	headerLayout->setSpacing(6);
	numberLabel = new QLabel(header);
	nameLabel = new QLabel(header);
	numberLabel->setStyleSheet("background: transparent;");
	nameLabel->setStyleSheet("background: transparent;");
	auto *close = closeButton = new QPushButton(header);
	close->setIcon(Icons::icon(Icons::Glyph::Close));
	close->setIconSize(QSize(14, 14));
	close->setFixedSize(20, 20);
	close->setFocusPolicy(Qt::NoFocus);
	close->setStyleSheet("QPushButton { background: transparent; border: none; min-height: 0; }"
			     "QPushButton:hover { background: rgba(255,255,255,40); }");
	headerLayout->addWidget(numberLabel);
	headerLayout->addWidget(nameLabel, 1);
	headerLayout->addWidget(close);
	layout->addWidget(header);

	thumbnail = new ObsDisplay(ObsDisplay::Mode::Source, this);
	thumbnail->setThumbnail(true); // ~30 fps with PRIME offload (ObsDisplay.hpp)
	thumbnail->setSource(in->sceneSource());
	thumbnail->setPacedSource(in->source);
	thumbnail->setPlaceholder(int(Placeholder::kindOf(in)));
	thumbnail->setFixedHeight(ThumbHeight);
	layout->addWidget(thumbnail);
	// Novo visual: the input's level as a thin bar under the picture, as wide as it (the bar is there for
	// every input, so all the blocks are alike; it lights only for those with sound).
	meter = new LevelMeter(this);
	meter->setFixedHeight(MeterHeight);
	meter->setBackground(QColor(0x34, 0x39, 0x45)); // the card's (applyLook)
	layout->addWidget(meter);
	if (in->source && !in->noAudio && (obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO)) {
		tap = std::make_unique<VolMeterTap>(in->source);
		meter->setSource([t = tap.get()] { return t->levels(); });
	}

	auto *row1 = new QHBoxLayout;
	auto *row2 = new QHBoxLayout;
	for (auto *row : {row1, row2}) {
		row->setSpacing(2);
		row->setContentsMargins(0, 0, 0, 0);
	}
	for (int i = 0; i < 8; i++) {
		auto *b = makeButton(QString::number(i + 1));
		b->setCheckable(true);
		b->setFixedWidth(18);
		connect(b, &QPushButton::clicked, this, [this, i] {
			engine->toggleOverlay(i, in);
		});
		overlayButtons[i] = b;
		(i < 4 ? row1 : row2)->addWidget(b);
	}

	auto *go = makeButton(QStringLiteral("GO"));
	connect(go, &QPushButton::clicked, this, [this] { engine->quickPlay(in); });
	auto *cut = makeButton(QStringLiteral("Cut"));
	connect(cut, &QPushButton::clicked, this, [this] { engine->cutDirect(in); });
	loopButton = makeButton(QString());
	loopButton->setObjectName("loop");
	loopButton->setIcon(Icons::icon(Icons::Glyph::Loop));
	loopButton->setCheckable(true);
	connect(loopButton, &QPushButton::clicked, this, [this](bool on) { engine->setLooping(in, on); });
	playButton = makeButton(QString());
	playButton->setIcon(Icons::icon(Icons::Glyph::Play));
	connect(playButton, &QPushButton::clicked, this, [this] { engine->togglePlay(in); });
	row1->addWidget(go);
	row1->addWidget(cut);
	row1->addWidget(loopButton);
	row1->addWidget(playButton);

	audioButton = makeButton(QStringLiteral("Audio"));
	audioButton->setObjectName("audio");
	audioButton->setCheckable(true);
	connect(audioButton, &QPushButton::clicked, this, [this] { engine->toggleMute(in); });
	auto *big = makeButton(QString());
	big->setIcon(Icons::icon(Icons::Glyph::Monitor));
	connect(big, &QPushButton::clicked, this, [this] { emit bigPreviewRequested(in); });
	auto *settings = makeButton(QString());
	settings->setObjectName("settings");
	settings->setIcon(Icons::icon(Icons::Glyph::Gear));
	connect(settings, &QPushButton::clicked, this, [this] { emit settingsRequested(in); });
	row2->addWidget(audioButton, 2);
	row2->addWidget(big);
	row2->addWidget(settings);

	auto *rows = new QVBoxLayout;
	rows->setContentsMargins(3, 3, 3, 3);
	rows->setSpacing(2);
	rows->addLayout(row1);
	rows->addLayout(row2);
	layout->addLayout(rows);

	if (!in->hasTransport()) {
		loopButton->setEnabled(false);
		playButton->setEnabled(false);
	}

	connect(close, &QPushButton::clicked, this, [this] { emit closeRequested(in); });
	connect(thumbnail, &ObsDisplay::clicked, this, [this] { engine->setPreview(in); });
	// Double click: Input Settings, like the cog (the first click has already put it in Preview).
	connect(thumbnail, &ObsDisplay::doubleClicked, this, [this] { emit settingsRequested(in); });
	connect(thumbnail, &ObsDisplay::contextMenuRequested, this,
		[this](const QPoint &pos) { emit contextMenuRequested(in, pos); });

	header->installEventFilter(this);
	strip->installEventFilter(this);
	setFixedHeight(sizeHint().height()); // the strip keeps the tile's height
	refresh();
}

bool InputTile::eventFilter(QObject *watched, QEvent *event)
{
	if (watched != header && watched != strip)
		return QFrame::eventFilter(watched, event);
	switch (event->type()) {
	case QEvent::MouseButtonPress: {
		auto *e = static_cast<QMouseEvent *>(event);
		if (e->button() == Qt::RightButton) {
			engine->setMinimized(in, !in->minimized);
			return true;
		}
		if (e->button() == Qt::LeftButton) {
			pressed = true;
			pressPos = e->position().toPoint();
		}
		return false;
	}
	case QEvent::MouseMove: {
		auto *e = static_cast<QMouseEvent *>(event);
		if (pressed && (e->buttons() & Qt::LeftButton) &&
		    (e->position().toPoint() - pressPos).manhattanLength() >= QApplication::startDragDistance()) {
			pressed = false;
			startDrag();
			return true;
		}
		return false;
	}
	case QEvent::MouseButtonRelease: {
		const bool click = pressed && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton;
		pressed = false;
		if (click && watched == strip)
			engine->setPreview(in); // the strip has no thumbnail to click
		return false;
	}
	case QEvent::ContextMenu:
		return true; // the right-click already minimized / restored
	default:
		return false;
	}
}

void InputTile::setLocked(bool on)
{
	locked = on;
	closeButton->setVisible(!on);
}

void InputTile::startDrag()
{
	if (locked)
		return;
	auto *mime = new QMimeData;
	mime->setData(InputMime, QByteArray::number(in->id));
	auto *drag = new QDrag(this);
	drag->setMimeData(mime);
	QWidget *grip = in->minimized ? strip : header;
	drag->setPixmap(grip->grab());
	drag->setHotSpot(pressPos);
	drag->exec(Qt::MoveAction);
}

Input *InputTile::draggedInput(const QMimeData *mime) const
{
	if (!mime || !mime->hasFormat(InputMime))
		return nullptr;
	Input *source = engine->findInput(mime->data(InputMime).toInt());
	return source == in ? nullptr : source;
}

void InputTile::showDropMark(bool on)
{
	if (dropMark == on)
		return;
	dropMark = on;
	applyLook();
}

// Novo visual: a card; in Preview / on air its border is green / red and its background tinted with it; a drop
// mark (dragging an input over it) amber.
void InputTile::applyLook()
{
	const bool tally = headerColour.isValid() && headerColour != Theme::InputBlue;
	// The 2 px edge is always there (same size for every tile, nothing moves): the page's colour when idle,
	// green / red in Preview / on air, amber for a drop mark.
	const QString edgeColour = dropMark ? QStringLiteral("#F59E0B") : tally ? headerColour.name() : QStringLiteral("#23262E");
	const QString card = QStringLiteral("InputTile { background: #343945; border: 2px solid %1; border-radius: 0; }").arg(edgeColour);
	if (layout())
		layout()->setContentsMargins(2, 2, 2, 2);
	setStyleSheet(card + QStringLiteral("QPushButton { background: #3F4553; color: #E9ECF2; border: none; border-radius: 4px; font-size: 8pt;"
					    " font-weight: 600; padding: 0; min-height: %1px; }"
					    "QPushButton:hover { background: #4C5364; color: #FFFFFF; }"
					    "QPushButton:checked { background: #F59E0B; color: #23262E; }"
					    "QPushButton#audio:checked { background: #0F766E; color: #FFFFFF; }"
					    "QPushButton#loop:checked { background: #15803D; }"
					    "QPushButton#settings { background: #3F4553; }"
					    "QPushButton#settings:hover { background: #8B6CFF; }")
				     .arg(RowHeight));
}

void InputTile::dragEnterEvent(QDragEnterEvent *event)
{
	if (!locked && draggedInput(event->mimeData())) {
		event->acceptProposedAction();
		showDropMark(true);
	}
}

void InputTile::dragLeaveEvent(QDragLeaveEvent *)
{
	showDropMark(false);
}

void InputTile::dropEvent(QDropEvent *event)
{
	showDropMark(false);
	if (Input *source = draggedInput(event->mimeData())) {
		event->acceptProposedAction();
		// The dragged input takes this one's number; the ones between move one place.
		engine->moveInput(source, engine->numberOf(in));
	}
}

QWidget *InputTile::makeSpeedPanel()
{
	auto *panel = new QWidget(this);
	panel->setFixedWidth(SpeedWidth);
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(2, 4, 2, 0);
	layout->setSpacing(4);

	// Linear 0..400 % (100 % a quarter of the way up); the player takes 1 % at least.
	speedSlider = new SpeedSlider(panel);
	speedSlider->setRange(Engine::MinSpeed, Engine::MaxSpeed);
	speedSlider->setSingleStep(5);
	speedSlider->setPageStep(25);
	speedSlider->setTickInterval(25);
	speedSlider->setFixedWidth(SpeedWidth - 4); // room for the ticks beside the groove
	speedSlider->setFocusPolicy(Qt::NoFocus);
	speedSlider->setStyleSheet("QSlider::groove:vertical { width: 4px; background: #9AA0A6; border-radius: 2px; }"
				   "QSlider::handle:vertical { height: 12px; margin: 0 -8px; background: #C8C8C8;"
				   " border: 1px solid #505050; border-radius: 1px; }");
	layout->addWidget(speedSlider, 1);

	// The % button: presets.
	speedButton = makeButton(QStringLiteral("100%"));
	speedButton->setStyleSheet(QStringLiteral("QPushButton { background: #2A2F36; min-height: %1px; }").arg(RowHeight + 4));
	layout->addWidget(speedButton);
	connect(speedButton, &QPushButton::clicked, this, [this] {
		QMenu menu(this);
		for (int percent : {400, 200, 100, 75, 50, 33, 25}) {
			QAction *a = menu.addAction(QStringLiteral("%1%").arg(percent));
			a->setCheckable(true);
			a->setChecked(in->speed == percent);
			a->setData(percent);
		}
		if (QAction *chosen = menu.exec(speedButton->mapToGlobal(QPoint(0, speedButton->height()))))
			engine->setSpeed(in, chosen->data().toInt());
	});

	// Dragging shows the value and applies it on release; the wheel / keys once they stop: every
	// change reopens the file, so not on each step.
	speedApply = new QTimer(this);
	speedApply->setSingleShot(true);
	speedApply->setInterval(300);
	connect(speedApply, &QTimer::timeout, this, [this] { engine->setSpeed(in, speedSlider->value()); });
	connect(speedSlider, &QSlider::valueChanged, this, [this](int value) {
		showSpeedValue(value);
		if (!speedSlider->isSliderDown())
			speedApply->start();
	});
	connect(speedSlider, &QSlider::sliderReleased, this, [this] {
		speedApply->stop();
		engine->setSpeed(in, speedSlider->value());
	});
	return panel;
}

void InputTile::showSpeedValue(int percent)
{
	speedButton->setText(QStringLiteral("%1%").arg(percent));
}

QPushButton *InputTile::makeButton(const QString &text)
{
	auto *b = new QPushButton(text, this);
	b->setFocusPolicy(Qt::NoFocus);
	b->setIconSize(QSize(14, 14));
	return b;
}

InputTile::~InputTile() = default; // the level tap is complete here

void InputTile::refresh()
{
	thumbnail->setPlaceholder(int(Placeholder::kindOf(in))); // a List may become music only
	QColor colour = Theme::InputBlue;
	if (engine->program() == in)
		colour = Theme::ProgramGreen;
	else if (engine->preview() == in)
		colour = Theme::PreviewOrange;

	if (colour != headerColour) {
		// Novo visual: the header is always a coloured bar (slate; green in Preview, red on air), white text,
		// the number on a darker tag.
		headerColour = colour;
		header->setStyleSheet(QStringLiteral("QWidget { background: %1; }").arg(colour.name()));
		numberLabel->setStyleSheet(QStringLiteral("background: rgba(0, 0, 0, 70); color: #FFFFFF; border-radius: 4px; padding: 0 5px;"
							  " font-weight: 800; font-size: 8pt;"));
		nameLabel->setStyleSheet(QStringLiteral("background: transparent; font-weight: 700; color: #FFFFFF;"));
		applyLook();
	}

	const bool speed = in->showSpeed && !in->minimized;
	if (in->minimized != minimizedShown || speed != speedShown) {
		minimizedShown = in->minimized;
		speedShown = speed;
		body->setVisible(!minimizedShown);
		meter->setVisible(!minimizedShown);
		strip->setVisible(minimizedShown);
		speedPanel->setVisible(speedShown);
		setFixedWidth(minimizedShown ? StripWidth : TileWidth + (speedShown ? SpeedWidth : 0));
	}
	if (speedShown && !speedSlider->isSliderDown() && !speedApply->isActive() && speedSlider->value() != in->speed) {
		const QSignalBlocker block(speedSlider);
		speedSlider->setValue(in->speed);
		showSpeedValue(in->speed);
	}
	if (minimizedShown) {
		auto *s = static_cast<Strip *>(strip);
		const QString number = QString::number(engine->numberOf(in)), name = engine->inputLabel(in);
		if (s->colour != colour || s->number != number || s->name != name) {
			s->colour = colour;
			s->number = number;
			s->name = name;
			s->update();
		}
	}
	numberLabel->setText(QString::number(engine->numberOf(in)));
	const QString label = engine->inputLabel(in);
	nameLabel->setText(nameLabel->fontMetrics().elidedText(label, Qt::ElideRight, TileWidth - 60));

	for (int i = 0; i < 8; i++)
		overlayButtons[i]->setChecked(engine->overlay(i) == in);

	loopButton->setChecked(in->looping);
	const bool playing = engine->isPlaying(in);
	if (playing != showsPause) {
		showsPause = playing;
		playButton->setIcon(Icons::icon(playing ? Icons::Glyph::Pause : Icons::Glyph::Play));
	}
	audioButton->setChecked(!engine->isMuted(in));
	meter->setDimmed(engine->isMuted(in));
}
