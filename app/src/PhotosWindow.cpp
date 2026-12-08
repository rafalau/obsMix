#include "PhotosWindow.hpp"
#include "AppWindow.hpp"

#include "Engine.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <thread>

namespace {

constexpr int ThumbWidth = 160, ThumbHeight = 90;

const char *Style = R"(
PhotosWindow { background: #23262E; }
QLabel { color: #FFFFFF; }
QLabel#name { font-weight: 600; }
QCheckBox { color: #FFFFFF; }
QListWidget { background: #23262E; border: none; color: #C8D0D8; outline: none; }
QListWidget::item { border: 2px solid transparent; padding: 2px; }
QListWidget::item:selected { border: 2px solid #2EA043; background: #24303A; color: #FFFFFF; }
)";

// A photo shrunk to a thumbnail (worker thread): decoded straight at the small size.
QImage thumbnail(const QString &path)
{
	QImageReader reader(path);
	reader.setAutoTransform(true);
	const QSize size = reader.size();
	if (size.isValid())
		reader.setScaledSize(size.scaled(ThumbWidth, ThumbHeight, Qt::KeepAspectRatio));
	QImage image = reader.read();
	if (image.isNull())
		return {};
	// On a black 16:9 card, so every thumbnail has the same shape.
	QImage card(ThumbWidth, ThumbHeight, QImage::Format_RGB32);
	card.fill(Qt::black);
	QPainter p(&card);
	const QSize s = image.size().scaled(ThumbWidth, ThumbHeight, Qt::KeepAspectRatio);
	p.drawImage(QRect((ThumbWidth - s.width()) / 2, (ThumbHeight - s.height()) / 2, s.width(), s.height()), image);
	return card;
}

// Thumbnails with their name underneath, in a list that wraps like icons but can be reordered by
// dragging (an icon-mode list cannot: its items move freely instead of changing places).
class ThumbnailDelegate : public QStyledItemDelegate {
public:
	using QStyledItemDelegate::QStyledItemDelegate;

protected:
	void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
	{
		QStyledItemDelegate::initStyleOption(option, index);
		option->decorationPosition = QStyleOptionViewItem::Top;
		option->displayAlignment = Qt::AlignHCenter | Qt::AlignTop;
	}
	QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
	{
		return QSize(ThumbWidth + 16, ThumbHeight + 30);
	}
};

QComboBox *numberBox(const QStringList &values, QWidget *parent)
{
	auto *box = new QComboBox(parent);
	box->setEditable(true);
	box->addItems(values);
	box->setValidator(new QIntValidator(0, 100000, box));
	box->setMinimumWidth(90);
	return box;
}

} // namespace

void PhotosWindow::showFor(Engine *engine, Input *input, QWidget *parent)
{
	if (!input || !input->photos)
		return;
	for (PhotosWindow *w : parent->findChildren<PhotosWindow *>()) {
		if (w->inputId == input->id) {
			AppWindow::show(w);
			return;
		}
	}
	auto *w = new PhotosWindow(engine, input, parent);
	AppWindow::show(w);
}

PhotosWindow::PhotosWindow(Engine *engine_, Input *input, QWidget *parent)
	: QWidget(parent, Qt::Window), engine(engine_), inputId(input->id)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(input->name);
	setStyleSheet(QString::fromLatin1(Style));
	resize(1150, 460);

	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(12, 10, 12, 10);
	auto *row = new QHBoxLayout;
	row->setSpacing(8);
	auto label = [this](const QString &text) {
		auto *lb = new QLabel(text, this);
		lb->setObjectName("name");
		return lb;
	};

	seconds = numberBox({"0", "2", "5", "10", "20", "30", "60"}, this);
	effect = new QComboBox(this);
	for (const QString &name : Engine::photoEffects())
		effect->addItem(Engine::photoEffectLabel(name), name);
	duration = numberBox({"500", "1000", "2000"}, this);
	fit = new QComboBox(this);
	fit->addItem(tr("Black borders"), int(PhotoSettings::Fit::BlackBorders));
	fit->addItem(tr("Transparent borders"), int(PhotoSettings::Fit::Transparent));
	fit->addItem(tr("Fill (crop the edges)"), int(PhotoSettings::Fit::Fill));
	order = new QComboBox(this);
	order->addItem(tr("Name"), int(PhotoSettings::Order::Name));
	order->addItem(tr("Date"), int(PhotoSettings::Order::Date));
	order->addItem(tr("Random"), int(PhotoSettings::Order::Random));
	order->addItem(tr("Custom"), int(PhotoSettings::Order::Custom));

	row->addWidget(label(tr("Transition:")));
	row->addWidget(seconds);
	row->addWidget(new QLabel(tr("Seconds"), this));
	row->addSpacing(18);
	row->addWidget(label(tr("Effect:")));
	row->addWidget(effect);
	row->addSpacing(18);
	row->addWidget(label(tr("Duration:")));
	row->addWidget(duration);
	row->addWidget(new QLabel(tr("Milliseconds"), this));
	row->addStretch(1);
	l->addLayout(row);

	auto *row2 = new QHBoxLayout;
	row2->setSpacing(8);
	row2->addWidget(label(tr("Borders:")));
	row2->addWidget(fit);
	row2->addSpacing(18);
	row2->addWidget(label(tr("Order:")));
	row2->addWidget(order);
	row2->addSpacing(18);
	thumbnails = new QCheckBox(tr("Show thumbnails"), this);
	row2->addWidget(thumbnails);
	row2->addStretch(1);
	count = new QLabel(this);
	row2->addWidget(count);
	auto *refresh = new QPushButton(tr("Refresh Photos"), this);
	row2->addWidget(refresh);
	l->addLayout(row2);

	photos = new QListWidget(this);
	photos->setSelectionMode(QAbstractItemView::SingleSelection);
	photos->setFlow(QListView::LeftToRight);
	photos->setWrapping(true);
	photos->setResizeMode(QListView::Adjust);
	photos->setDragDropMode(QAbstractItemView::InternalMove);
	photos->setDefaultDropAction(Qt::MoveAction);
	thumbDelegate = new ThumbnailDelegate(photos);
	nameDelegate = new QStyledItemDelegate(photos);
	// A photo dragged to another place: that is the new order of the show.
	connect(photos->model(), &QAbstractItemModel::rowsMoved, this, [this] {
		Input *in = engine->findInput(inputId);
		if (!in)
			return;
		QStringList files;
		for (int i = 0; i < photos->count(); i++)
			files << photos->item(i)->data(Qt::UserRole).toString();
		shownFiles = files; // already shown in this order: no rebuild (the thumbnails stay)
		engine->setPhotoOrder(in, files);
	});
	l->addWidget(photos, 1);

	// The input's settings in the controls.
	const PhotoSettings &s = input->photos->settings;
	updating = true;
	seconds->setCurrentText(QString::number(s.seconds));
	effect->setCurrentIndex(std::max(0, effect->findData(s.effect)));
	duration->setCurrentText(QString::number(s.effectMs));
	fit->setCurrentIndex(fit->findData(int(s.fit)));
	order->setCurrentIndex(order->findData(int(s.order)));
	thumbnails->setChecked(s.thumbnails);
	updating = false;

	for (QComboBox *box : {effect, fit, order})
		connect(box, &QComboBox::currentIndexChanged, this, &PhotosWindow::apply);
	for (QComboBox *box : {seconds, duration}) {
		connect(box, &QComboBox::activated, this, &PhotosWindow::apply);
		connect(box->lineEdit(), &QLineEdit::editingFinished, this, &PhotosWindow::apply);
	}
	connect(thumbnails, &QCheckBox::toggled, this, [this] {
		apply();
		rebuild();
	});
	connect(refresh, &QPushButton::clicked, this, [this] { engine->refreshPhotos(engine->findInput(inputId)); });
	connect(photos, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
		if (Input *in = engine->findInput(inputId))
			engine->photosGoTo(in, photos->row(item));
	});

	connect(engine, &Engine::listChanged, this, [this](Input *in) {
		if (in && in->id == inputId) {
			rebuild();
			showCurrent();
		}
	});
	connect(engine, &Engine::stateChanged, this, &PhotosWindow::showCurrent);
	connect(engine, &Engine::inputAboutToBeRemoved, this, [this](Input *in) {
		if (in && in->id == inputId)
			close();
	});
	rebuild();
	showCurrent();
}

PhotosWindow::~PhotosWindow()
{
	if (cancelLoad)
		*cancelLoad = true;
}

void PhotosWindow::apply()
{
	Input *in = engine->findInput(inputId);
	if (updating || !in || !in->photos)
		return;
	PhotoSettings s = in->photos->settings;
	s.seconds = std::max(0, seconds->currentText().toInt());
	s.effect = effect->currentData().toString();
	s.effectMs = std::clamp(duration->currentText().toInt(), 0, 10000);
	s.fit = PhotoSettings::Fit(fit->currentData().toInt());
	s.order = PhotoSettings::Order(order->currentData().toInt());
	s.thumbnails = thumbnails->isChecked();
	engine->setPhotoSettings(in, s);
}

void PhotosWindow::rebuild()
{
	Input *in = engine->findInput(inputId);
	if (!in || !in->photos)
		return;
	const QStringList &files = in->photos->files;
	const bool showThumbnails = in->photos->settings.thumbnails;
	setWindowTitle(in->name);
	// The order may have become Custom (a drag) or changed elsewhere.
	updating = true;
	order->setCurrentIndex(order->findData(int(in->photos->settings.order)));
	updating = false;
	count->setText(in->photos->scanning ? tr("Reading the folder...") : tr("%n photo(s)", nullptr, int(files.size())));
	if (files == shownFiles && showThumbnails == thumbnailsShown && photos->count() == files.size())
		return;
	shownFiles = files;
	thumbnailsShown = showThumbnails;

	if (cancelLoad)
		*cancelLoad = true; // the thumbnails still being read are for the old list
	photos->clear();
	// Both ways are a list (it can be reordered by dragging): thumbnails wrap left to right.
	photos->setItemDelegate(showThumbnails ? thumbDelegate : nameDelegate);
	photos->setFlow(showThumbnails ? QListView::LeftToRight : QListView::TopToBottom);
	photos->setWrapping(showThumbnails);
	photos->setIconSize(showThumbnails ? QSize(ThumbWidth, ThumbHeight) : QSize());
	QPixmap empty(ThumbWidth, ThumbHeight);
	empty.fill(QColor(0x2A, 0x30, 0x37));
	for (const QString &file : files) {
		auto *item = new QListWidgetItem(QFileInfo(file).fileName(), photos);
		item->setData(Qt::UserRole, file);
		if (showThumbnails)
			item->setIcon(QIcon(empty));
	}
	if (showThumbnails)
		loadThumbnails();
}

void PhotosWindow::showCurrent()
{
	Input *in = engine->findInput(inputId);
	if (!in || !in->photos)
		return;
	const int index = in->photos->index;
	if (index >= 0 && index < photos->count() && photos->currentRow() != index) {
		photos->setCurrentRow(index);
		photos->scrollToItem(photos->item(index));
	}
}

void PhotosWindow::loadThumbnails()
{
	cancelLoad = std::make_shared<std::atomic<bool>>(false);
	// Reading many big photos takes a while: a worker thread, each one shown as soon as it is ready.
	std::thread([cancel = cancelLoad, files = shownFiles, window = QPointer<PhotosWindow>(this)] {
		for (int i = 0; i < files.size() && !*cancel; i++) {
			QImage image = thumbnail(files[i]);
			if (*cancel)
				return;
			QMetaObject::invokeMethod(
				qApp,
				[cancel, window, i, image] {
					if (*cancel || !window || image.isNull() || i >= window->photos->count())
						return;
					window->photos->item(i)->setIcon(QIcon(QPixmap::fromImage(image)));
				},
				Qt::QueuedConnection);
		}
	}).detach();
}
