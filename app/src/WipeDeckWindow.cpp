#include "WipeDeckWindow.hpp"

#include "AppWindow.hpp"
#include "Engine.hpp"
#include "LayerLayouts.hpp"
#include "VideoFrames.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCollator>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace {

const char *Style = R"(
QDialog { background: #1B1D23; }
QPushButton { background: #3A4050; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 5px 12px;
	font-weight: 600; min-height: 22px; }
QPushButton:hover { background: #3F4553; }
QPushButton:disabled { color: #6B7580; }
QPushButton#create { background: #6B4FE0; border-color: #8B6CFF; padding: 5px 28px; }
QPushButton#create:hover { background: #7A5EF0; }
QPushButton#create:disabled { background: #2A2E38; border-color: #343945; }
QLabel, QCheckBox { color: #E7EAF0; background: transparent; }
QLineEdit#filter { background: #1A2027; color: #E7EAF0; border: 1px solid #4A5163; border-radius: 6px; padding: 4px 8px;
	min-height: 22px; }
QComboBox#source, QComboBox#background, QComboBox#view { background: #2A2E38; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 4px 10px;
	min-width: 240px; min-height: 22px; }
QComboBox#source QAbstractItemView, QComboBox#background QAbstractItemView, QComboBox#view QAbstractItemView { background: #2A2E38; color: #FFFFFF; selection-background-color: #6B4FE0;
	border: 1px solid #4A5163; outline: none; }
QComboBox#source QAbstractItemView::item, QComboBox#background QAbstractItemView::item, QComboBox#view QAbstractItemView::item { color: #FFFFFF; background: #2A2E38; min-height: 26px; padding: 0 8px; }
QComboBox#source QAbstractItemView::item:selected, QComboBox#background QAbstractItemView::item:selected, QComboBox#view QAbstractItemView::item:selected { background: #6B4FE0; }
QComboBox#view { min-width: 110px; }
QListWidget { background: #1F2228; color: #E7EAF0; border: 1px solid #343945; outline: none; }
QListWidget#layouts::item { border: 2px solid transparent; }
QListWidget#layouts::item:selected { border: 2px solid #8B6CFF; background: #3A2F6B; }
)";

constexpr const char *FolderKey = "wipedeck/folder";
constexpr const char *BackgroundKey = "wipedeck/background";
constexpr const char *CaptionsKey = "wipedeck/captions";
constexpr const char *BorderKey = "wipedeck/border";
constexpr const char *ViewKey = "wipedeck/view";
constexpr QSize Picture(192, 108);
constexpr QSize Tile(208, 146);
constexpr int PathRole = Qt::UserRole;
constexpr int OrderRole = Qt::UserRole + 1; // 1.. while picked, 0 not
constexpr int ActiveRole = Qt::UserRole + 2; // the List's active video (on screen in it now)
constexpr int MaxFiles = 500;               // a whole drive dropped by mistake stops here
constexpr int FrameWaitMs = 8000;

// The pictures already read, kept while obsMix runs (null: the file has no picture to show).
QHash<QString, QImage> &pictures()
{
	static QHash<QString, QImage> cache;
	return cache;
}

// How the tiles are shown (the box on top): big pictures, small ones, or a list with a small picture by each name.
enum View { LargeIcons, SmallIcons, ListView };

QSize pictureSize(int view)
{
	return view == LargeIcons ? Picture : view == SmallIcons ? QSize(112, 63) : QSize(64, 36);
}

QSize tileSize(int view)
{
	return view == LargeIcons ? Tile : view == SmallIcons ? QSize(126, 98) : QSize(0, 46);
}

class TileDelegate : public QStyledItemDelegate {
public:
	TileDelegate(QListView *view_, const int *mode_) : QStyledItemDelegate(view_), view(view_), mode(mode_) {}
	QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
	{
		// A list row is as wide as the window.
		return *mode == ListView ? QSize(std::max(200, view->viewport()->width() - 4), tileSize(ListView).height())
					 : tileSize(*mode);
	}
	void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
	{
		const bool list = *mode == ListView, small = *mode == SmallIcons;
		const int order = index.data(OrderRole).toInt();
		const QRect box = list ? option.rect.adjusted(2, 1, -2, -1) : option.rect.adjusted(3, 3, -3, -3);
		const QSize picture = pictureSize(*mode);
		p->save();
		p->setRenderHint(QPainter::Antialiasing);
		p->setRenderHint(QPainter::SmoothPixmapTransform);
		const bool over = option.state & QStyle::State_MouseOver;
		p->setPen(order ? QPen(QColor(0x8B, 0x6C, 0xFF), list ? 2 : 3) : QPen(over ? QColor(0x6B, 0x75, 0x80) : QColor(0x34, 0x39, 0x45), 1));
		p->setBrush(order ? QColor(0x3A, 0x2F, 0x6B) : QColor(0x2A, 0x2E, 0x38));
		p->drawRoundedRect(box, list ? 4 : 6, list ? 4 : 6);
		// The badge (number picked) sits on the picture's left, the NOW tag on its right (a list: at the row's end).
		const int badgeSize = list ? 26 : small ? 22 : 30;
		const QRect frame = list ? QRect(box.x() + 6 + badgeSize + 6, box.y() + (box.height() - picture.height()) / 2, picture.width(), picture.height())
					 : QRect(box.x() + (box.width() - picture.width()) / 2, box.y() + 5, picture.width(), picture.height());
		p->fillRect(frame, Qt::black);
		const auto found = pictures().constFind(index.data(PathRole).toString());
		const bool read = found != pictures().constEnd();
		if (read && !found->isNull()) {
			QRect at(QPoint(), found->size().scaled(frame.size(), Qt::KeepAspectRatio));
			at.moveCenter(frame.center());
			p->drawImage(at, *found);
		} else if (!list) {
			QFont f = option.font;
			if (small)
				f.setPixelSize(11);
			p->setFont(f);
			p->setPen(QColor(0x9A, 0xA3, 0xB2));
			p->drawText(frame, Qt::AlignCenter, read ? WipeDeckWindow::tr("No picture") : WipeDeckWindow::tr("Loading..."));
			p->setFont(option.font);
		}
		const bool active = index.data(ActiveRole).toBool();
		QFont tagFont = option.font;
		tagFont.setPixelSize(small ? 10 : 11);
		tagFont.setBold(true);
		const QSize tagSize = small ? QSize(32, 15) : QSize(38, 18);
		p->setPen(Qt::white);
		if (list) {
			const int right = box.right() - (active ? tagSize.width() + 12 : 8);
			const QRect name(frame.right() + 12, box.y(), right - frame.right() - 12, box.height());
			p->drawText(name, Qt::AlignVCenter | Qt::AlignLeft,
				    option.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, name.width()));
		} else {
			QFont f = option.font;
			if (small)
				f.setPixelSize(11);
			p->setFont(f);
			const QRect name(box.x() + 4, frame.bottom() + 3, box.width() - 8, box.bottom() - frame.bottom() - 5);
			p->drawText(name, Qt::AlignCenter, QFontMetrics(f).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, name.width()));
			p->setFont(option.font);
		}
		if (active) {
			const QRect tag = list ? QRect(QPoint(box.right() - tagSize.width() - 8, box.center().y() - tagSize.height() / 2), tagSize)
					       : QRect(QPoint(frame.right() - tagSize.width() - 4, frame.y() + 4), tagSize);
			p->setPen(Qt::NoPen);
			p->setBrush(QColor(0xD9, 0x3A, 0x3A));
			p->drawRoundedRect(tag, 4, 4);
			p->setPen(Qt::white);
			p->setFont(tagFont);
			p->drawText(tag, Qt::AlignCenter, WipeDeckWindow::tr("NOW"));
			p->setFont(option.font);
		}
		if (order) {
			const QRect badge = list ? QRect(box.x() + 6, box.center().y() - badgeSize / 2, badgeSize, badgeSize)
						 : QRect(frame.x() + 4, frame.y() + 4, badgeSize, badgeSize);
			p->setPen(QPen(Qt::white, 2));
			p->setBrush(QColor(0x6B, 0x4F, 0xE0));
			p->drawEllipse(badge);
			QFont f = option.font;
			f.setPixelSize(list ? 14 : small ? 13 : 17);
			f.setBold(true);
			p->setFont(f);
			p->drawText(badge, Qt::AlignCenter, QString::number(order));
		}
		p->restore();
	}

private:
	QListView *view;
	const int *mode;
};

// The layout first offered for a number of videos: whole pictures, side by side.
const char *firstLayout(int count)
{
	switch (count) {
	case 2:
		return "Side by side";
	case 3:
		return "Three in a row";
	case 4:
		return "Four, spaced";
	case 5:
		return "Five, spaced";
	case 6:
		return "Six, spaced";
	case 7:
		return "Seven, spaced";
	default:
		return "Eight, spaced";
	}
}

QString layoutKey(int count)
{
	return QStringLiteral("wipedeck/layout%1").arg(count);
}

void byName(QStringList &paths)
{
	QCollator c;
	c.setNumericMode(true);
	c.setCaseSensitivity(Qt::CaseInsensitive);
	std::stable_sort(paths.begin(), paths.end(),
			 [&c](const QString &a, const QString &b) { return c.compare(QFileInfo(a).fileName(), QFileInfo(b).fileName()) < 0; });
}

} // namespace

WipeDeckWindow::WipeDeckWindow(Engine *engine_, QWidget *parent) : QDialog(parent), engine(engine_)
{
	setWindowTitle(tr("Wipe Deck"));
	setStyleSheet(QString::fromLatin1(Style));
	setAcceptDrops(true);
	resize(1120, 720);

	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(12, 12, 12, 12);
	outer->setSpacing(10);

	auto *toolbar = new QHBoxLayout;
	toolbar->setSpacing(6);
	toolbar->addWidget(new QLabel(tr("Videos from:"), this));
	sourceBox = new QComboBox(this);
	sourceBox->setObjectName("source");
	toolbar->addWidget(sourceBox);
	filterEdit = new QLineEdit(this);
	filterEdit->setObjectName("filter");
	filterEdit->setPlaceholderText(tr("Type to filter"));
	filterEdit->setClearButtonEnabled(true);
	filterEdit->setFixedWidth(190);
	toolbar->addWidget(filterEdit);
	viewBox = new QComboBox(this);
	viewBox->setObjectName("view");
	viewBox->setFixedWidth(150);
	viewBox->addItem(tr("Large Icons"), int(LargeIcons));
	viewBox->addItem(tr("Small Icons"), int(SmallIcons));
	viewBox->addItem(tr("List"), int(ListView));
	viewBox->setCurrentIndex(std::clamp(QSettings().value(ViewKey, int(LargeIcons)).toInt(), 0, 2));
	toolbar->addWidget(viewBox);
	toolbar->addSpacing(12);
	auto *addVideos = new QPushButton(tr("Add Videos..."), this);
	auto *addFolder = new QPushButton(tr("Add Folder..."), this);
	removeButton = new QPushButton(tr("Remove from Deck"), this);
	auto *reset = new QPushButton(tr("Reset"), this);
	for (QPushButton *b : {addVideos, addFolder, removeButton, reset})
		toolbar->addWidget(b);
	toolbar->addStretch(1);
	outer->addLayout(toolbar);

	tiles = new QListWidget(this);
	tiles->setViewMode(QListView::IconMode);
	tiles->setMovement(QListView::Static);
	tiles->setResizeMode(QListView::Adjust);
	tiles->setUniformItemSizes(true);
	tiles->setGridSize(Tile);
	tiles->setSelectionMode(QAbstractItemView::NoSelection);
	tiles->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	tiles->setAcceptDrops(false); // dropped files go to the window
	tiles->viewport()->setAcceptDrops(false);
	tiles->setMouseTracking(true);
	tiles->setItemDelegate(new TileDelegate(tiles, &viewMode));
	applyView();
	outer->addWidget(tiles, 1);

	layouts = new QListWidget(this);
	layouts->setObjectName("layouts");
	layouts->setViewMode(QListView::IconMode);
	layouts->setMovement(QListView::Static);
	layouts->setFlow(QListView::LeftToRight);
	layouts->setWrapping(false);
	layouts->setAcceptDrops(false);
	layouts->viewport()->setAcceptDrops(false);
	layouts->setIconSize(LayoutIconSize);
	layouts->setGridSize(LayoutIconSize + QSize(16, 14));
	layouts->setFixedHeight(LayoutIconSize.height() + 34);
	outer->addWidget(layouts);

	auto *options = new QHBoxLayout;
	options->setSpacing(8);
	options->addWidget(new QLabel(tr("Background:"), this));
	backgroundBox = new QComboBox(this);
	backgroundBox->setObjectName("background");
	backgroundBox->setMaxVisibleItems(20);
	captionsBox = new QCheckBox(tr("Layer captions"), this);
	borderBox = new QCheckBox(tr("Border"), this);
	options->addWidget(backgroundBox);
	options->addSpacing(18);
	options->addWidget(captionsBox);
	options->addSpacing(12);
	options->addWidget(borderBox);
	options->addStretch(1);
	outer->addLayout(options);
	{
		const QSettings s;
		captionsBox->setChecked(s.value(CaptionsKey, false).toBool());
		borderBox->setChecked(s.value(BorderKey, false).toBool());
	}
	fillBackgrounds();

	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(8);
	info = new QLabel(this);
	info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // a long name never widens the window
	createButton = new QPushButton(tr("Create"), this);
	createButton->setObjectName("create");
	auto *close = new QPushButton(tr("Close"), this);
	bottom->addWidget(info, 1);
	bottom->addWidget(createButton);
	bottom->addWidget(close);
	outer->addLayout(bottom);

	for (QPushButton *b : findChildren<QPushButton *>()) {
		b->setAutoDefault(false);
		b->setDefault(false);
	}

	frames = new VideoFrames(this);
	frameWait = new QTimer(this);
	frameWait->setSingleShot(true);
	auto done = [this](const QString &path, const QImage &image) {
		if (path.isEmpty() || path != reading)
			return; // of one given up on
		pictures()[path] = image.isNull() ? QImage() : image.scaled(Picture * 2, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		reading.clear();
		frameWait->stop();
		tiles->viewport()->update();
		nextPicture();
	};
	connect(frames, &VideoFrames::opened, this, [this, done](const QString &path, qint64 length, double) {
		if (path != reading)
			return;
		if (length < 0)
			done(path, QImage());
		else
			frames->request(std::min<qint64>(1000, length / 3)); // past a black start
	});
	connect(frames, &VideoFrames::frameReady, this, [done](const QString &path, qint64, const QImage &image) { done(path, image); });
	connect(frameWait, &QTimer::timeout, this, [this, done] { done(QString(reading), QImage()); });

	connect(addVideos, &QPushButton::clicked, this, [this] {
		const QStringList paths = QFileDialog::getOpenFileNames(
			this, tr("Add videos"), QSettings().value(FolderKey).toString(),
			tr("Videos (*.mp4 *.m4v *.mov *.mkv *.avi *.wmv *.flv *.webm *.ts *.mts *.m2ts *.mxf *.mpg *.mpeg *.ogv *.gif);;All (*)"));
		if (!paths.isEmpty())
			QSettings().setValue(FolderKey, QFileInfo(paths.first()).absolutePath());
		addPaths(paths);
	});
	connect(addFolder, &QPushButton::clicked, this, [this] {
		const QString dir = QFileDialog::getExistingDirectory(this, tr("Add a folder"), QSettings().value(FolderKey).toString());
		if (dir.isEmpty())
			return;
		QSettings().setValue(FolderKey, dir);
		addPaths({dir});
	});
	connect(removeButton, &QPushButton::clicked, this, [this] { engine->removeFromWipeDeck(QStringList(picked)); });
	connect(reset, &QPushButton::clicked, this, &WipeDeckWindow::reset);
	connect(sourceBox, &QComboBox::activated, this, &WipeDeckWindow::sourceChosen);
	connect(filterEdit, &QLineEdit::textChanged, this, &WipeDeckWindow::applyFilter);
	connect(viewBox, &QComboBox::activated, this, [this] {
		QSettings().setValue(ViewKey, viewBox->currentData().toInt());
		applyView();
	});
	connect(backgroundBox, &QComboBox::activated, this, [this] {
		// Kept by its name too: the numbers belong to the project open now.
		QSettings().setValue(BackgroundKey, QStringList{backgroundBox->currentData().toString(), backgroundBox->currentText()});
	});
	connect(engine, &Engine::assetsChanged, this, &WipeDeckWindow::fillBackgrounds);
	connect(captionsBox, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(CaptionsKey, on); });
	connect(borderBox, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(BorderKey, on); });
	connect(tiles, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) { toggle(item->data(PathRole).toString()); });
	connect(layouts, &QListWidget::itemClicked, this, [this] { layoutChosen = true; });
	connect(layouts, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
		if (item)
			QSettings().setValue(layoutKey(layoutsFor), item->data(PathRole).toString());
	});
	connect(createButton, &QPushButton::clicked, this, [this] { create(); });
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	connect(engine, &Engine::wipeDeckChanged, this, &WipeDeckWindow::refill);
	connect(engine, &Engine::listChanged, this, [this] {
		if (listsNow() != lastLists) // a List's videos changed (a synced folder, an edit)
			fillSources();
	});
	connect(engine, &Engine::inputsChanged, this, [this] {
		if (editing && !engine->findInput(editing))
			stopEdit(); // the wipe was removed
		if (listsNow() != lastLists)
			fillSources();
		fillBackgrounds();
	});
	fillSources();
}

WipeDeckWindow *WipeDeckWindow::showWindow(Engine *engine, QWidget *parent)
{
	static QPointer<WipeDeckWindow> window;
	if (!window) {
		window = new WipeDeckWindow(engine, parent);
		window->setAttribute(Qt::WA_DeleteOnClose);
	}
	window->stopEdit();
	AppWindow::show(window);
	return window;
}

WipeDeckWindow *WipeDeckWindow::editWipe(Engine *engine, Input *wipe, QWidget *parent)
{
	WipeDeckWindow *window = showWindow(engine, parent);
	window->startEdit(wipe);
	return window;
}

namespace {
QStringList listVideos(const Input *list); // below
} // namespace

void WipeDeckWindow::startEdit(Input *wipe)
{
	if (!engine->isWipe(wipe))
		return;
	editing = wipe->id;
	editVideos = engine->wipeVideos(wipe);
	layoutChosen = false;
	picked = editVideos;
	// Shown: the List its videos came from (the one with most of them), else the deck.
	const Input *from = nullptr;
	qsizetype most = 0;
	for (const auto &in : engine->inputs()) {
		if (in->type != InputType::List)
			continue;
		const QStringList videos = listVideos(in.get());
		const qsizetype here = std::count_if(editVideos.begin(), editVideos.end(), [&videos](const QString &p) { return videos.contains(p); });
		if (here > most) {
			most = here;
			from = in.get();
		}
	}
	sourceBox->setCurrentIndex(std::max(0, sourceBox->findData(from ? from->id : 0)));
	sourceChosen(); // the picks are there: the List's active video is not added
	setOptions(engine->wipeOptions(wipe));
	setWindowTitle(tr("Edit Wipe: %1").arg(wipe->name));
	createButton->setText(tr("Apply"));
	showPicked();
}

void WipeDeckWindow::stopEdit()
{
	if (!editing)
		return;
	editing = 0;
	editVideos.clear();
	picked.clear();
	setWindowTitle(tr("Wipe Deck"));
	createButton->setText(tr("Create"));
	{
		// Back to the operator's own choices for new ones.
		const QSettings s;
		const QSignalBlocker b1(captionsBox), b2(borderBox);
		captionsBox->setChecked(s.value(CaptionsKey, false).toBool());
		borderBox->setChecked(s.value(BorderKey, false).toBool());
	}
	backgroundBox->clear();
	fillBackgrounds();
	showPicked();
}

void WipeDeckWindow::hideEvent(QHideEvent *event)
{
	if (!event->spontaneous()) // closed (a minimised window keeps editing)
		stopEdit();
	QDialog::hideEvent(event);
}

namespace {

// A List's videos, each once, in its order (pictures and other items left out).
QStringList listVideos(const Input *list)
{
	QStringList videos;
	for (const ListItem &item : list->list)
		if (Engine::isVideoFile(item.path) && !videos.contains(item.path))
			videos << item.path;
	return videos;
}

} // namespace

QString WipeDeckWindow::listsNow() const
{
	QString now;
	for (const auto &in : engine->inputs())
		if (in->type == InputType::List)
			now += QString::number(in->id) + QLatin1Char('\n') + in->name + QLatin1Char('\n') + listVideos(in.get()).join(QLatin1Char('\n')) + QLatin1Char('\n');
	return now;
}

void WipeDeckWindow::fillSources()
{
	const int wanted = sourceBox->currentData().toInt();
	{
		const QSignalBlocker block(sourceBox);
		sourceBox->clear();
		sourceBox->addItem(tr("Wipe Deck"), 0);
		for (const auto &in : engine->inputs())
			if (in->type == InputType::List)
				sourceBox->addItem(tr("List: %1").arg(in->name), in->id);
		sourceBox->setCurrentIndex(std::max(0, sourceBox->findData(wanted))); // a List removed: the deck
	}
	refill();
}

void WipeDeckWindow::reset()
{
	// The deck empties and nothing is picked, ready for a new folder or List; the wipes already made stay.
	picked.clear();
	showList(nullptr);
	engine->removeFromWipeDeck(engine->wipeDeck());
	showPicked();
}

void WipeDeckWindow::showList(const Input *list)
{
	sourceBox->setCurrentIndex(std::max(0, sourceBox->findData(list ? list->id : 0)));
	sourceChosen();
}

namespace {

// The video on screen in a List now (its active item), if it is a video.
QString activeVideo(const Input *list)
{
	if (!list || list->listIndex < 0 || list->listIndex >= int(list->list.size()))
		return {};
	const QString path = list->list[size_t(list->listIndex)].path;
	return Engine::isVideoFile(path) ? path : QString();
}

// For the filter: lower case, accents left out ("Ação" matches "acao").
QString plain(const QString &text)
{
	QString out;
	for (const QChar c : text.normalized(QString::NormalizationForm_D))
		if (c.category() != QChar::Mark_NonSpacing)
			out += c.toLower();
	return out;
}

} // namespace

void WipeDeckWindow::sourceChosen()
{
	{
		const QSignalBlocker block(filterEdit);
		filterEdit->clear(); // another List, other names
	}
	refill();
	// Usually the main List: the video on screen in it comes picked as the first window.
	const QString active = activeVideo(engine->findInput(sourceBox->currentData().toInt()));
	if (picked.isEmpty() && !active.isEmpty()) {
		picked << active;
		showPicked();
	}
}

void WipeDeckWindow::setFilter(const QString &text)
{
	filterEdit->setText(text);
}

int WipeDeckWindow::visibleTiles() const
{
	int shown = 0;
	for (int i = 0; i < tiles->count(); i++)
		shown += tiles->item(i)->isHidden() ? 0 : 1;
	return shown;
}

void WipeDeckWindow::applyFilter()
{
	const QStringList words = plain(filterEdit->text()).split(QLatin1Char(' '), Qt::SkipEmptyParts);
	QStringList first;
	for (int i = 0; i < tiles->count(); i++) {
		QListWidgetItem *item = tiles->item(i);
		const QString name = plain(item->text());
		const bool match = std::all_of(words.begin(), words.end(), [&name](const QString &w) { return name.contains(w); });
		item->setHidden(!match);
		if (match && toRead.removeOne(item->data(PathRole).toString()))
			first << item->data(PathRole).toString();
	}
	toRead = first + toRead; // the pictures of the ones shown come first
	showPicked();
}

int WipeDeckWindow::shownListId() const
{
	return sourceBox->currentData().toInt();
}

int WipeDeckWindow::tileCount() const
{
	return tiles->count();
}

QStringList WipeDeckWindow::shownVideos() const
{
	const Input *list = engine->findInput(sourceBox->currentData().toInt());
	return list ? listVideos(list) : engine->wipeDeck();
}

bool WipeDeckWindow::known(const QString &path) const
{
	if (engine->wipeDeck().contains(path) || editVideos.contains(path))
		return true;
	for (const auto &in : engine->inputs())
		if (in->type == InputType::List && listVideos(in.get()).contains(path))
			return true;
	return false;
}

void WipeDeckWindow::refill()
{
	lastLists = listsNow();
	picked.removeIf([this](const QString &p) { return !known(p); }); // the ones picked in another List stay
	tiles->clear();
	toRead.clear();
	const QString active = activeVideo(engine->findInput(sourceBox->currentData().toInt()));
	for (const QString &path : shownVideos()) {
		auto *item = new QListWidgetItem(QFileInfo(path).completeBaseName(), tiles);
		item->setData(PathRole, path);
		item->setData(ActiveRole, path == active);
		if (!pictures().contains(path) && path != reading && !toRead.contains(path))
			toRead << path;
	}
	applyFilter(); // also showPicked()
	nextPicture();
}

void WipeDeckWindow::applyView()
{
	viewMode = viewBox->currentData().toInt();
	const bool list = viewMode == ListView;
	tiles->setViewMode(list ? QListView::ListMode : QListView::IconMode);
	// setViewMode puts back its own movement, flow and wrapping.
	tiles->setMovement(QListView::Static);
	tiles->setFlow(list ? QListView::TopToBottom : QListView::LeftToRight);
	tiles->setWrapping(!list);
	tiles->setResizeMode(QListView::Adjust);
	tiles->setUniformItemSizes(!list);
	tiles->setSpacing(list ? 1 : 0);
	tiles->setGridSize(list ? QSize() : tileSize(viewMode));
	tiles->doItemsLayout();
	tiles->viewport()->update();
}

int WipeDeckWindow::currentView() const
{
	return viewMode;
}

void WipeDeckWindow::setView(int view)
{
	viewBox->setCurrentIndex(std::clamp(view, 0, 2));
	applyView();
}

void WipeDeckWindow::nextPicture()
{
	if (!reading.isEmpty() || toRead.isEmpty())
		return;
	reading = toRead.takeFirst();
	frameWait->start(FrameWaitMs);
	frames->open(reading);
}

void WipeDeckWindow::toggle(const QString &path)
{
	if (!picked.removeOne(path)) {
		if (!known(path))
			return;
		if (picked.size() >= Engine::WipeMax) {
			info->setText(tr("%1 videos at most in one wipe.").arg(Engine::WipeMax));
			return;
		}
		picked << path;
	}
	showPicked();
}

void WipeDeckWindow::showPicked()
{
	for (int i = 0; i < tiles->count(); i++)
		tiles->item(i)->setData(OrderRole, int(picked.indexOf(tiles->item(i)->data(PathRole).toString())) + 1);
	const int count = int(picked.size());
	const bool enough = count >= Engine::WipeMin;
	createButton->setEnabled(enough);
	const bool deckShown = sourceBox->currentData().toInt() == 0;
	const QStringList deck = engine->wipeDeck();
	removeButton->setEnabled(deckShown && std::any_of(picked.begin(), picked.end(), [&deck](const QString &p) { return deck.contains(p); }));
	if (tiles->count() == 0 && count == 0)
		info->setText(deckShown ? tr("Drop videos or a folder here, or choose a List on top.") : tr("This List has no videos."));
	else if (count == 0 && visibleTiles() == 0)
		info->setText(tr("No video matches the filter."));
	else if (count == 0)
		info->setText(tr("Click 2 to %1 videos, in the order they appear.").arg(Engine::WipeMax));
	else if (!enough)
		info->setText(tr("1 picked: one more at least."));
	else
		info->setText(tr("%1 picked.").arg(count));
	if (count == layoutsFor)
		return;
	layoutsFor = count;
	const QSignalBlocker block(layouts);
	layouts->clear();
	if (!enough)
		return;
	const QString wanted = QSettings().value(layoutKey(count), QLatin1String(firstLayout(count))).toString();
	for (const LayerLayout &l : layerLayouts()) {
		if (int(l.layers.size()) != count)
			continue;
		auto *item = new QListWidgetItem(layoutIcon(l), QString(), layouts);
		item->setData(PathRole, QLatin1String(l.name));
		item->setData(Qt::AccessibleTextRole, tr(l.name));
		if (wanted == QLatin1String(l.name))
			layouts->setCurrentItem(item);
	}
	if (!layouts->currentItem())
		layouts->setCurrentRow(0);
}

const LayerLayout *WipeDeckWindow::chosenLayout() const
{
	const QString name = layouts->currentItem() ? layouts->currentItem()->data(PathRole).toString() : QString();
	for (const LayerLayout &l : layerLayouts())
		if (l.layers.size() == size_t(picked.size()) && name == QLatin1String(l.name))
			return &l;
	return nullptr;
}

Input *WipeDeckWindow::create()
{
	const LayerLayout *layout = chosenLayout();
	WipeOptions options;
	const QString chosen = backgroundBox->currentData().toString();
	if (chosen.startsWith(QLatin1Char('i')))
		options.backgroundInput = chosen.mid(1).toInt();
	else if (chosen.startsWith(QLatin1Char('a')))
		options.backgroundAsset = chosen.mid(1).toInt();
	options.captions = captionsBox->isChecked();
	options.border = borderBox->isChecked();
	if (editing) {
		// The windows stay where they are (moved by hand, too) unless their number changed or a layout was clicked.
		Input *wipe = engine->findInput(editing);
		const bool move = picked.size() != editVideos.size() || layoutChosen;
		if (!wipe || (move && !layout) || !engine->updateWipe(wipe, picked, move ? &layout->layers : nullptr, options))
			return nullptr;
		close();
		return wipe;
	}
	Input *input = layout ? engine->addWipe(picked, layout->layers, options) : nullptr;
	if (!input)
		return nullptr;
	emit created(input);
	picked.clear(); // ready for the next one
	showPicked();
	close(); // straight back to the show
	return input;
}

void WipeDeckWindow::setOptions(const WipeOptions &options)
{
	// Only this window: the operator's choice for the next time stays as it is.
	const QString key = options.backgroundInput	? QStringLiteral("i%1").arg(options.backgroundInput)
			    : options.backgroundAsset ? QStringLiteral("a%1").arg(options.backgroundAsset)
						      : QString();
	backgroundBox->setCurrentIndex(std::max(0, backgroundBox->findData(key)));
	const QSignalBlocker b1(captionsBox), b2(borderBox);
	captionsBox->setChecked(options.captions);
	borderBox->setChecked(options.border);
}

void WipeDeckWindow::fillBackgrounds()
{
	// "i<id>" an input, "a<id>" an asset (the wipes' own videos left out), "" none.
	QString key = backgroundBox->currentData().toString(), name = backgroundBox->currentText();
	const bool fromSettings = backgroundBox->count() == 0;
	if (fromSettings) {
		const QStringList saved = QSettings().value(BackgroundKey).toStringList();
		key = saved.value(0);
		name = saved.value(1);
	}
	const QSignalBlocker block(backgroundBox);
	backgroundBox->clear();
	backgroundBox->addItem(tr("None (transparent)"), QString());
	for (const auto &in : engine->inputs())
		backgroundBox->addItem(tr("Input %1: %2").arg(engine->numberText(in.get()), in->name), QStringLiteral("i%1").arg(in->id));
	for (const auto &asset : engine->assets())
		if (!asset->deck)
			backgroundBox->addItem(tr("Asset: %1").arg(asset->name), QStringLiteral("a%1").arg(asset->id));
	const int at = backgroundBox->findData(key);
	// The saved one only if it is still the same (same number and name); later, the one chosen while it exists.
	backgroundBox->setCurrentIndex(at > 0 && (!fromSettings || backgroundBox->itemText(at) == name) ? at : 0);
}

void WipeDeckWindow::addPaths(const QStringList &paths)
{
	if (sourceBox->currentData().toInt() != 0)
		showList(nullptr); // what is added goes to the deck: show it
	QStringList videos;
	for (const QString &path : paths) {
		if (!QFileInfo(path).isDir()) {
			videos << path;
			continue;
		}
		QPointer<Engine> eng = engine;
		QThreadPool::globalInstance()->start([eng, path] {
			QStringList found;
			QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
			while (it.hasNext() && found.size() < MaxFiles) {
				const QString file = it.next();
				if (Engine::isVideoFile(file))
					found << file;
			}
			byName(found);
			QMetaObject::invokeMethod(
				qApp,
				[eng, found] {
					if (eng)
						eng->addToWipeDeck(found);
				},
				Qt::QueuedConnection);
		});
	}
	byName(videos);
	engine->addToWipeDeck(videos);
}

void WipeDeckWindow::dragEnterEvent(QDragEnterEvent *event)
{
	if (event->mimeData()->hasUrls())
		event->acceptProposedAction();
}

void WipeDeckWindow::dropEvent(QDropEvent *event)
{
	QStringList paths;
	for (const QUrl &url : event->mimeData()->urls())
		if (url.isLocalFile())
			paths << url.toLocalFile();
	addPaths(paths);
	event->acceptProposedAction();
}
