// A camera's saved PTZ positions (docs/26): the card view and the PTZ Positions panel.
//
// Panel (a tab beside List / Audio Mixer):
//   PTZ Positions [ camera v ]                                   * ON AIR  [x]
//   [ + Save Current Position ]  [x] Move even when on air
//   [ card ][ card ]...  (picture + name; a click sends the camera there; blue frame = where it is)
//   message
//   [ Update ] [ Rename ] [ Delete ]
#include "PtzPositions.hpp"

#include "Engine.hpp"
#include "Icons.hpp"
#include "PtzManager.hpp"
#include "Widgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include <thread>

namespace {
constexpr int ThumbW = 224, ThumbH = 126;

QPixmap blankPicture()
{
	QPixmap p(ThumbW, ThumbH);
	p.fill(QColor("#000000"));
	return p;
}

// The current position gets a blue frame drawn into its picture (list items have no border of their own).
QPixmap framed(const QPixmap &picture, bool current)
{
	if (!current)
		return picture;
	QPixmap p = picture;
	QPainter painter(&p);
	painter.setPen(QPen(QColor("#8B6CFF"), 6));
	painter.drawRect(QRect(3, 3, p.width() - 6, p.height() - 6));
	return p;
}
} // namespace

PtzPositionsView::PtzPositionsView(Engine *engine_, int cameraInputId, bool row, QWidget *parent)
	: QWidget(parent),
	  engine(engine_),
	  cameraId(cameraInputId)
{
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	list = new QListWidget(this);
	list->setViewMode(QListView::IconMode);
	list->setIconSize(QSize(ThumbW, ThumbH));
	list->setGridSize(QSize(ThumbW + 18, ThumbH + 40));
	list->setMovement(QListView::Static);
	list->setResizeMode(QListView::Adjust);
	list->setWrapping(!row);
	list->setFlow(row ? QListView::LeftToRight : QListView::LeftToRight);
	list->setUniformItemSizes(true);
	list->setWordWrap(true);
	list->setSelectionMode(QAbstractItemView::SingleSelection);
	list->setStyleSheet(QStringLiteral("QListWidget { background: #171C21; border: 1px solid #343945; border-radius: 8px; padding: 6px; }"
					   "QListWidget::item { color: #E6EBF0; border-radius: 6px; padding: 4px; }"
					   "QListWidget::item:selected { background: #2A3A4D; }"
					   "QListWidget::item:hover { background: #222A33; }"));
	if (row) {
		list->setFixedHeight(ThumbH + 60);
		list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	}
	l->addWidget(list);

	// A click sends the camera there (the operator chose it: the on-air rule decides).
	connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
		Input *cam = engine->findInput(cameraId);
		if (!cam || !item)
			return;
		// Read before sending: the cards are redrawn when the camera's position changes.
		const QString id = item->data(Qt::UserRole).toString(), name = item->text();
		QString why;
		if (engine->ptz()->goToPosition(cam, id, &why))
			emit message(tr("Camera going to \"%1\"").arg(name), false);
		else
			emit message(why, true);
	});
	connect(list, &QListWidget::itemSelectionChanged, this, &PtzPositionsView::selectionChanged);
	// Redrawn after the event that changed it (never inside a click on one of the cards).
	connect(engine->ptz(), &PtzManager::positionsChanged, this, [this](const QString &key) {
		Input *cam = engine->findInput(cameraId);
		if (cam && cam->key == key)
			QMetaObject::invokeMethod(this, &PtzPositionsView::refresh, Qt::QueuedConnection);
	});
	refresh();
}

void PtzPositionsView::setCamera(int cameraInputId)
{
	if (cameraId == cameraInputId)
		return;
	cameraId = cameraInputId;
	shown.clear();
	refresh();
}

QString PtzPositionsView::selected() const
{
	QListWidgetItem *item = list->currentItem();
	return item && item->isSelected() ? item->data(Qt::UserRole).toString() : QString();
}

void PtzPositionsView::refresh()
{
	Input *cam = engine->findInput(cameraId);
	const QList<PtzManager::SavedPosition> positions = cam ? engine->ptz()->positions(cam) : QList<PtzManager::SavedPosition>();
	const QString current = cam ? engine->ptz()->currentPosition(cam) : QString();
	QString cards;
	for (const auto &p : positions)
		cards += p.id + QLatin1Char('|') + p.name + QLatin1Char('|') + QString::number(qHash(p.picture)) + QLatin1Char(';');
	const QString key = current + QLatin1Char('#') + cards;
	if (key == shown)
		return;
	// Only the blue frame moved: the same cards, new pictures (no rebuilding under the mouse).
	if (!shown.isEmpty() && shown.section(QLatin1Char('#'), 1) == cards) {
		shown = key;
		for (int i = 0; i < list->count(); i++) {
			QListWidgetItem *item = list->item(i);
			const QString pictureKey = item->data(Qt::UserRole + 1).toString();
			item->setIcon(QIcon(framed(pictures.value(pictureKey, blankPicture()), item->data(Qt::UserRole).toString() == current)));
		}
		return;
	}
	shown = key;
	const QString keep = selected();
	list->clear();
	for (const auto &p : positions) {
		const QString pictureKey = p.id + QString::number(qHash(p.picture));
		auto *item = new QListWidgetItem(p.name, list);
		item->setData(Qt::UserRole, p.id);
		item->setData(Qt::UserRole + 1, pictureKey);
		item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
		const bool isCurrent = p.id == current;
		item->setIcon(QIcon(framed(pictures.value(pictureKey, blankPicture()), isCurrent)));
		if (!pictures.contains(pictureKey) && !p.picture.isEmpty())
			decode(pictureKey, p.picture);
		if (p.id == keep)
			item->setSelected(true);
	}
}

// Pictures are decoded on a thread of their own (never on the UI thread).
void PtzPositionsView::decode(const QString &pictureKey, const QByteArray &jpeg)
{
	pictures.insert(pictureKey, blankPicture()); // only once
	QPointer<PtzPositionsView> self(this);
	std::thread([self, pictureKey, jpeg] {
		const QImage image = QImage::fromData(jpeg, "JPG").scaled(ThumbW, ThumbH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		QMetaObject::invokeMethod(
			qApp,
			[self, pictureKey, image] {
				if (!self || image.isNull())
					return;
				QPixmap canvas = blankPicture();
				QPainter p(&canvas);
				p.drawImage((ThumbW - image.width()) / 2, (ThumbH - image.height()) / 2, image);
				p.end();
				self->pictures.insert(pictureKey, canvas);
				Input *cam = self->engine->findInput(self->cameraId);
				const QString current = cam ? self->engine->ptz()->currentPosition(cam) : QString();
				for (int i = 0; i < self->list->count(); i++) {
					QListWidgetItem *item = self->list->item(i);
					if (item->data(Qt::UserRole + 1).toString() == pictureKey)
						item->setIcon(QIcon(framed(canvas, item->data(Qt::UserRole).toString() == current)));
				}
			},
			Qt::QueuedConnection);
	}).detach();
}

// --- The panel --------------------------------------------------------------------------------------

PtzPositionsPanel::PtzPositionsPanel(Engine *engine_, QWidget *parent) : QWidget(parent), engine(engine_)
{
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(6, 4, 6, 6);
	l->setSpacing(6);

	auto *top = new QHBoxLayout;
	top->setSpacing(6);
	auto *title = new QLabel(tr("PTZ Positions"), this);
	title->setStyleSheet(QStringLiteral("font-weight: 700;"));
	cameras = new QComboBox(this);
	cameras->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	cameras->setMinimumContentsLength(10);
	onAir = new QLabel(this);
	onAir->setStyleSheet(QStringLiteral("color: #FF4A4A; font-weight: 700;"));
	auto *close = new QPushButton(this);
	close->setIcon(Icons::icon(Icons::Glyph::Close));
	close->setFixedSize(24, 24);
	close->setFocusPolicy(Qt::NoFocus);
	top->addWidget(title);
	top->addWidget(cameras, 1);
	top->addWidget(onAir);
	top->addWidget(close);
	l->addLayout(top);

	auto *second = new QHBoxLayout;
	save = new QPushButton(tr("+  Save Current Position"), this);
	save->setObjectName("barButton");
	onAirAllowed = new QCheckBox(tr("Move even when on air"), this);
	second->addWidget(save);
	second->addSpacing(8);
	second->addWidget(onAirAllowed);
	second->addStretch(1);
	l->addLayout(second);

	view = new PtzPositionsView(engine, 0, false, this);
	l->addWidget(view, 1);

	note = new QLabel(tr("Click a position to send the camera there."), this);
	note->setWordWrap(true);
	note->setStyleSheet(QStringLiteral("color: #A3ABBA;"));
	l->addWidget(note);
	auto *bottom = new QHBoxLayout;
	update = new QPushButton(tr("Update"), this);
	rename = new QPushButton(tr("Rename"), this);
	remove = new QPushButton(tr("Delete"), this);
	for (QPushButton *b : {update, rename, remove}) {
		b->setObjectName("barButton");
		bottom->addWidget(b);
	}
	bottom->addStretch(1);
	l->addLayout(bottom);

	PtzManager *ptz = engine->ptz();
	connect(close, &QPushButton::clicked, this, &PtzPositionsPanel::closeRequested);
	connect(cameras, &QComboBox::activated, this, [this](int i) {
		cameraId = cameras->itemData(i).toInt();
		view->setCamera(cameraId);
		refresh();
	});
	connect(view, &PtzPositionsView::message, this, [this](const QString &text, bool error) { say(text, error); });
	connect(view, &PtzPositionsView::selectionChanged, this, [this] { refresh(); });
	connect(onAirAllowed, &QCheckBox::toggled, this, [this, ptz](bool on) {
		if (Input *cam = camera())
			ptz->setMoveOnAir(cam, on);
	});
	connect(save, &QPushButton::clicked, this, [this, ptz] {
		Input *cam = camera();
		if (!cam)
			return;
		save->setEnabled(false);
		say(tr("Reading the camera's position..."), false);
		QPointer<PtzPositionsPanel> self(this);
		ptz->savePosition(cam, [self](const QString &id, const QString &error) {
			if (!self)
				return;
			self->save->setEnabled(true);
			self->say(id.isEmpty() ? error : tr("Position saved."), id.isEmpty());
		});
	});
	connect(update, &QPushButton::clicked, this, [this, ptz] {
		Input *cam = camera();
		const QString id = view->selected();
		if (!cam || id.isEmpty())
			return;
		QPointer<PtzPositionsPanel> self(this);
		say(tr("Reading the camera's position..."), false);
		ptz->updatePosition(cam, id, [self](bool ok) {
			if (self)
				self->say(ok ? tr("Updated: it keeps where the camera is now.") : tr("The camera did not answer."), !ok);
		});
	});
	connect(rename, &QPushButton::clicked, this, [this, ptz] {
		Input *cam = camera();
		const QString id = view->selected();
		if (!cam || id.isEmpty())
			return;
		QString old;
		for (const auto &p : ptz->positions(cam))
			if (p.id == id)
				old = p.name;
		bool ok = false;
		const QString name = QInputDialog::getText(this, tr("Rename Position"), tr("Name"), QLineEdit::Normal, old, &ok);
		if (ok && !name.trimmed().isEmpty())
			ptz->renamePosition(cam, id, name);
	});
	connect(remove, &QPushButton::clicked, this, [this, ptz] {
		Input *cam = camera();
		const QString id = view->selected();
		if (!cam || id.isEmpty())
			return;
		QString name;
		for (const auto &p : ptz->positions(cam))
			if (p.id == id)
				name = p.name;
		if (confirmDestructive(this, tr("Delete Position"), tr("Delete the position \"%1\"?").arg(name), tr("Delete")))
			ptz->removePosition(cam, id);
	});
	connect(ptz, &PtzManager::positionsChanged, this, [this] { refresh(); });
	connect(ptz, &PtzManager::changed, this, [this] {
		fillCameras();
		refresh();
	});
	connect(engine, &Engine::stateChanged, this, [this] { refresh(); });
	connect(engine, &Engine::inputsChanged, this, [this] {
		fillCameras();
		refresh();
	});
	fillCameras();
	refresh();
}

Input *PtzPositionsPanel::camera() const
{
	return engine->findInput(cameraId);
}

void PtzPositionsPanel::setCamera(Input *cam)
{
	cameraId = cam ? cam->id : 0;
	view->setCamera(cameraId);
	fillCameras();
	refresh();
}

// The inputs that control a PTZ camera; the chosen one stays (or the first, when it went).
void PtzPositionsPanel::fillCameras()
{
	QList<Input *> list;
	for (const auto &in : engine->inputs())
		if (engine->ptz()->camera(in.get()))
			list << in.get();
	if (!camera() || !engine->ptz()->camera(camera())) {
		cameraId = list.isEmpty() ? 0 : list.first()->id;
		view->setCamera(cameraId);
	}
	const QSignalBlocker block(cameras);
	cameras->clear();
	for (Input *in : list) {
		cameras->addItem(QStringLiteral("%1  %2").arg(engine->numberText(in)).arg(in->name), in->id);
		if (in->id == cameraId)
			cameras->setCurrentIndex(cameras->count() - 1);
	}
	if (list.isEmpty())
		cameras->addItem(tr("No PTZ camera (Input Settings > PTZ)"), 0);
}

void PtzPositionsPanel::say(const QString &text, bool error)
{
	note->setStyleSheet(QStringLiteral("color: %1;").arg(error ? QStringLiteral("#F0A040") : QStringLiteral("#8FD19E")));
	note->setText(text);
}

void PtzPositionsPanel::refresh()
{
	Input *cam = camera();
	PtzManager *ptz = engine->ptz();
	const bool connected = cam && ptz->camera(cam) && ptz->camera(cam)->state() == Ptz::Camera::State::Connected;
	{
		const QSignalBlocker block(onAirAllowed);
		onAirAllowed->setChecked(cam && ptz->moveOnAir(cam));
	}
	onAirAllowed->setEnabled(cam != nullptr);
	onAir->setText(cam && ptz->cameraOnAir(cam) ? tr("●  ON AIR") : QString());
	save->setEnabled(connected);
	const bool chosen = cam && !view->selected().isEmpty();
	update->setEnabled(chosen && connected);
	rename->setEnabled(chosen);
	remove->setEnabled(chosen);
}
