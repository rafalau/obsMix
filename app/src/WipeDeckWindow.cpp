#include "WipeDeckWindow.hpp"

#include "AppWindow.hpp"
#include "Engine.hpp"
#include "LayerLayouts.hpp"
#include "VideoFrames.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QCollator>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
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
#include <cstring>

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
QListWidget { background: #1F2228; color: #E7EAF0; border: 1px solid #343945; outline: none; }
QListWidget#layouts::item { border: 2px solid transparent; }
QListWidget#layouts::item:selected { border: 2px solid #8B6CFF; background: #3A2F6B; }
)";

constexpr const char *FolderKey = "wipedeck/folder";
constexpr const char *ListsKey = "wipedeck/lists";
constexpr const char *BackgroundKey = "wipedeck/background";
constexpr const char *CaptionsKey = "wipedeck/captions";
constexpr const char *BorderKey = "wipedeck/border";
constexpr const char *ListPrefix = "list:";
constexpr QSize Picture(192, 108);
constexpr QSize Tile(208, 146);
constexpr int PathRole = Qt::UserRole;
constexpr int OrderRole = Qt::UserRole + 1; // 1.. while picked, 0 not
constexpr int PictureRole = Qt::UserRole + 2; // the file whose picture the tile shows (a List: its video now)
constexpr int MaxFiles = 500;               // a whole drive dropped by mistake stops here
constexpr int FrameWaitMs = 8000;

// The pictures already read, kept while obsMix runs (null: the file has no picture to show).
QHash<QString, QImage> &pictures()
{
	static QHash<QString, QImage> cache;
	return cache;
}

class TileDelegate : public QStyledItemDelegate {
public:
	using QStyledItemDelegate::QStyledItemDelegate;
	QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return Tile; }
	void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
	{
		const int order = index.data(OrderRole).toInt();
		const QRect box = option.rect.adjusted(3, 3, -3, -3);
		p->save();
		p->setRenderHint(QPainter::Antialiasing);
		p->setRenderHint(QPainter::SmoothPixmapTransform);
		const bool over = option.state & QStyle::State_MouseOver;
		p->setPen(order ? QPen(QColor(0x8B, 0x6C, 0xFF), 3) : QPen(over ? QColor(0x6B, 0x75, 0x80) : QColor(0x34, 0x39, 0x45), 1));
		p->setBrush(order ? QColor(0x3A, 0x2F, 0x6B) : QColor(0x2A, 0x2E, 0x38));
		p->drawRoundedRect(box, 6, 6);
		const QRect frame(box.x() + (box.width() - Picture.width()) / 2, box.y() + 5, Picture.width(), Picture.height());
		p->fillRect(frame, Qt::black);
		const auto found = pictures().constFind(index.data(PictureRole).toString());
		const bool read = found != pictures().constEnd() || index.data(PictureRole).toString().isEmpty();
		if (found != pictures().constEnd() && !found->isNull()) {
			QRect at(QPoint(), found->size().scaled(frame.size(), Qt::KeepAspectRatio));
			at.moveCenter(frame.center());
			p->drawImage(at, *found);
		} else {
			p->setPen(QColor(0x9A, 0xA3, 0xB2));
			p->drawText(frame, Qt::AlignCenter, read ? WipeDeckWindow::tr("No picture") : WipeDeckWindow::tr("Loading..."));
		}
		const QRect name(box.x() + 6, frame.bottom() + 3, box.width() - 12, box.bottom() - frame.bottom() - 5);
		p->setPen(Qt::white);
		p->drawText(name, Qt::AlignCenter, option.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, name.width()));
		if (index.data(PathRole).toString().startsWith(QLatin1String(ListPrefix))) {
			QFont f = option.font;
			f.setPixelSize(11);
			f.setBold(true);
			const QRect tag(frame.right() - 44, frame.y() + 6, 38, 18);
			p->setPen(Qt::NoPen);
			p->setBrush(QColor(0x1F, 0x8A, 0x5B));
			p->drawRoundedRect(tag, 4, 4);
			p->setPen(Qt::white);
			p->setFont(f);
			p->drawText(tag, Qt::AlignCenter, WipeDeckWindow::tr("LIST"));
			p->setFont(option.font);
		}
		if (order) {
			const QRect badge(frame.x() + 6, frame.y() + 6, 30, 30);
			p->setPen(QPen(Qt::white, 2));
			p->setBrush(QColor(0x6B, 0x4F, 0xE0));
			p->drawEllipse(badge);
			QFont f = option.font;
			f.setPixelSize(17);
			f.setBold(true);
			p->setFont(f);
			p->drawText(badge, Qt::AlignCenter, QString::number(order));
		}
		p->restore();
	}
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
	auto *addVideos = new QPushButton(tr("Add Videos..."), this);
	auto *addFolder = new QPushButton(tr("Add Folder..."), this);
	removeButton = new QPushButton(tr("Remove from Deck"), this);
	for (QPushButton *b : {addVideos, addFolder, removeButton})
		toolbar->addWidget(b);
	toolbar->addStretch(1);
	listsBox = new QCheckBox(tr("Show the project's Lists"), this);
	listsBox->setChecked(QSettings().value(ListsKey, true).toBool());
	toolbar->addWidget(listsBox);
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
	tiles->setItemDelegate(new TileDelegate(tiles));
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
	backgroundButton = new QPushButton(this);
	noBackground = new QPushButton(tr("None"), this);
	captionsBox = new QCheckBox(tr("Layer captions"), this);
	borderBox = new QCheckBox(tr("Border"), this);
	options->addWidget(backgroundButton);
	options->addWidget(noBackground);
	options->addSpacing(18);
	options->addWidget(captionsBox);
	options->addSpacing(12);
	options->addWidget(borderBox);
	options->addStretch(1);
	outer->addLayout(options);
	{
		const QSettings s;
		background = s.value(BackgroundKey).toString();
		captionsBox->setChecked(s.value(CaptionsKey, false).toBool());
		borderBox->setChecked(s.value(BorderKey, false).toBool());
	}
	showBackground();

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
	connect(listsBox, &QCheckBox::toggled, this, [this](bool on) {
		QSettings().setValue(ListsKey, on);
		refill();
	});
	connect(backgroundButton, &QPushButton::clicked, this, [this] {
		const QString dir = background.isEmpty() ? QSettings().value(FolderKey).toString() : QFileInfo(background).absolutePath();
		const QString path = QFileDialog::getOpenFileName(
			this, tr("Background"), dir,
			tr("Pictures and videos (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tga *.mp4 *.mov *.mkv *.webm *.avi);;All (*)"));
		if (path.isEmpty())
			return;
		background = path;
		QSettings().setValue(BackgroundKey, background);
		showBackground();
	});
	connect(noBackground, &QPushButton::clicked, this, [this] {
		background.clear();
		QSettings().remove(BackgroundKey);
		showBackground();
	});
	connect(captionsBox, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(CaptionsKey, on); });
	connect(borderBox, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(BorderKey, on); });
	connect(tiles, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) { toggle(item->data(PathRole).toString()); });
	connect(layouts, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
		if (item)
			QSettings().setValue(layoutKey(layoutsFor), item->data(PathRole).toString());
	});
	connect(createButton, &QPushButton::clicked, this, [this] { create(); });
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	connect(engine, &Engine::wipeDeckChanged, this, &WipeDeckWindow::refill);
	connect(engine, &Engine::inputsChanged, this, [this] {
		if (listsShown() != lastLists)
			refill();
	});
	refill();
}

WipeDeckWindow *WipeDeckWindow::showWindow(Engine *engine, QWidget *parent)
{
	static QPointer<WipeDeckWindow> window;
	if (!window) {
		window = new WipeDeckWindow(engine, parent);
		window->setAttribute(Qt::WA_DeleteOnClose);
	}
	AppWindow::show(window);
	return window;
}

QString WipeDeckWindow::listKey(const Input *list)
{
	return QLatin1String(ListPrefix) + QString::number(list->id);
}

namespace {

// The video a List shows now (or would show first).
QString listPicture(const Input *list)
{
	if (list->listIndex >= 0 && list->listIndex < int(list->list.size()))
		return list->list[size_t(list->listIndex)].path;
	for (const ListItem &item : list->list)
		if (item.enabled)
			return item.path;
	return {};
}

} // namespace

QString WipeDeckWindow::listsShown() const
{
	QString shown;
	if (listsBox->isChecked())
		for (const auto &in : engine->inputs())
			if (in->type == InputType::List)
				shown += listKey(in.get()) + QLatin1Char('\n') + in->name + QLatin1Char('\n') + listPicture(in.get()) + QLatin1Char('\n');
	return shown;
}

void WipeDeckWindow::refill()
{
	const QStringList deck = engine->wipeDeck();
	QStringList keys = deck;
	tiles->clear();
	toRead.clear();
	auto addTile = [this](const QString &key, const QString &name, const QString &picture) {
		auto *item = new QListWidgetItem(name, tiles);
		item->setData(PathRole, key);
		item->setData(PictureRole, picture);
		if (!picture.isEmpty() && !pictures().contains(picture) && picture != reading && !toRead.contains(picture))
			toRead << picture;
	};
	lastLists = listsShown();
	if (listsBox->isChecked())
		for (const auto &in : engine->inputs())
			if (in->type == InputType::List) {
				addTile(listKey(in.get()), in->name, listPicture(in.get()));
				keys << listKey(in.get());
			}
	for (const QString &path : deck)
		addTile(path, QFileInfo(path).completeBaseName(), path);
	picked.removeIf([&keys](const QString &p) { return !keys.contains(p); });
	showPicked();
	nextPicture();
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
		if (path.startsWith(QLatin1String(ListPrefix)) ? !engine->findInput(path.mid(int(strlen(ListPrefix))).toInt())
							       : !engine->wipeDeck().contains(path))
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
	removeButton->setEnabled(std::any_of(picked.begin(), picked.end(), [](const QString &p) { return !p.startsWith(QLatin1String(ListPrefix)); }));
	if (tiles->count() == 0)
		info->setText(tr("Drop videos or a folder here."));
	else if (count == 0)
		info->setText(tr("Click 2 to %1 videos or Lists, in the order they appear.").arg(Engine::WipeMax));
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
	std::vector<WipePick> picks;
	for (const QString &key : picked) {
		WipePick pick;
		if (key.startsWith(QLatin1String(ListPrefix))) {
			pick.input = engine->findInput(key.mid(int(strlen(ListPrefix))).toInt());
			if (!pick.input)
				return nullptr;
		} else {
			pick.path = key;
		}
		picks.push_back(pick);
	}
	WipeOptions options;
	options.background = background;
	options.captions = captionsBox->isChecked();
	options.border = borderBox->isChecked();
	Input *input = layout ? engine->addWipe(picks, layout->layers, options) : nullptr;
	if (!input)
		return nullptr;
	emit created(input);
	picked.clear(); // ready for the next one
	showPicked();
	info->setText(tr("Created: input %1, %2").arg(engine->numberText(input), input->name));
	return input;
}

void WipeDeckWindow::setOptions(const WipeOptions &options)
{
	// Only this window: the operator's choice for the next time stays as it is.
	background = options.background;
	showBackground();
	const QSignalBlocker b1(captionsBox), b2(borderBox);
	captionsBox->setChecked(options.captions);
	borderBox->setChecked(options.border);
}

void WipeDeckWindow::showBackground()
{
	backgroundButton->setText(background.isEmpty() ? tr("Choose Picture...") : QFileInfo(background).fileName());
	noBackground->setVisible(!background.isEmpty());
}

void WipeDeckWindow::addPaths(const QStringList &paths)
{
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
