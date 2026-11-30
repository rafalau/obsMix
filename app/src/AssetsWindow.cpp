#include "AssetsWindow.hpp"

#include "Engine.hpp"
#include "Icons.hpp"
#include "ObsDisplay.hpp"
#include "Widgets.hpp"

#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>
#include <map>

namespace {

const char *Style = R"(
QDialog { background: #15191E; }
QPushButton { background: #2A323B; color: #FFFFFF; border: 1px solid #36404A; border-radius: 6px; padding: 5px 12px;
	font-weight: 600; min-height: 22px; }
QPushButton:hover { background: #333C46; }
QPushButton:disabled { color: #6B7580; }
QLabel { color: #E6EAEE; background: transparent; }
QTreeWidget { background: #1B2026; color: #E6EAEE; border: 1px solid #2C343C; outline: none; }
QTreeWidget::item { padding: 3px; }
QTreeWidget::item:selected { background: #1E3A5F; color: #FFFFFF; }
QLineEdit { background: #15191E; color: #FFFFFF; border: 1px solid #3B8EF0; }
)";

constexpr const char *FolderKey = "assets/folder";
constexpr int KindRole = Qt::UserRole;     // 0 = asset, 1 = folder
constexpr int IdRole = Qt::UserRole + 1;
constexpr int MaxImportFiles = 2000; // a whole drive dropped by mistake stops here

// One folder read from disk: its path relative to the dropped folder ("" = the folder itself)
// and its videos/images, sorted by name. Parents come before their subfolders.
struct ScannedDir {
	QString relative;
	QStringList files;
};

// Worker thread: no Qt widgets, no engine.
void scan(const QDir &dir, const QString &relative, std::vector<ScannedDir> &out, int &count)
{
	const size_t mine = out.size();
	out.push_back({relative, {}});
	for (const QFileInfo &f : dir.entryInfoList(QDir::Files, QDir::Name | QDir::IgnoreCase))
		if (count < MaxImportFiles && Engine::isAssetFile(f.filePath())) {
			out[mine].files << f.filePath();
			count++;
		}
	for (const QFileInfo &d : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase))
		if (count < MaxImportFiles)
			scan(QDir(d.filePath()), relative.isEmpty() ? d.fileName() : relative + QLatin1Char('/') + d.fileName(),
			     out, count);
	// A folder with nothing usable (also in its subfolders) is left out.
	if (out[mine].files.isEmpty() && out.size() == mine + 1)
		out.pop_back();
}

// The tree: dropping items moves them into the folder under the cursor; files from the Explorer
// are added there.
class AssetTree : public QTreeWidget {
public:
	using QTreeWidget::QTreeWidget;
	std::function<void(QTreeWidgetItem *target, bool into, const QList<QTreeWidgetItem *> &items)> onMove;
	std::function<void(QTreeWidgetItem *target, const QStringList &paths)> onFiles;
	std::function<void()> onDelete;

protected:
	void dragEnterEvent(QDragEnterEvent *event) override
	{
		if (event->mimeData()->hasUrls())
			event->acceptProposedAction();
		else
			QTreeWidget::dragEnterEvent(event);
	}
	void dragMoveEvent(QDragMoveEvent *event) override
	{
		if (event->mimeData()->hasUrls()) {
			event->acceptProposedAction();
			return;
		}
		QTreeWidget::dragMoveEvent(event);
	}
	void dropEvent(QDropEvent *event) override
	{
		QTreeWidgetItem *target = itemAt(event->position().toPoint());
		if (event->mimeData()->hasUrls()) {
			QStringList paths;
			for (const QUrl &url : event->mimeData()->urls())
				if (url.isLocalFile())
					paths << url.toLocalFile();
			if (onFiles)
				onFiles(target, paths);
			event->acceptProposedAction();
			return;
		}
		if (event->source() == this && onMove)
			onMove(target, dropIndicatorPosition() == QAbstractItemView::OnItem, selectedItems());
		// The engine moves them and the tree is rebuilt; Qt must not move the rows itself.
		event->setDropAction(Qt::IgnoreAction);
		event->accept();
	}
	void keyPressEvent(QKeyEvent *event) override
	{
		if (event->key() == Qt::Key_Delete && state() != EditingState && onDelete) {
			onDelete();
			return;
		}
		QTreeWidget::keyPressEvent(event);
	}
};

QString formatTime(int64_t ms)
{
	const int64_t s = std::max<int64_t>(0, ms) / 1000;
	return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

AssetsWindow::AssetsWindow(Engine *engine_, QWidget *parent) : QDialog(parent), engine(engine_)
{
	setWindowTitle(tr("Assets"));
	setStyleSheet(QString::fromLatin1(Style));
	setAcceptDrops(true);
	resize(1100, 620);

	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(12, 12, 12, 12);
	outer->setSpacing(10);
	auto *hint = new QLabel(tr("Videos and images used only on layers (Input Settings → Layers), without adding them as "
				   "inputs. No sound; transparency is kept. A video plays in a loop while it is on air."),
				this);
	hint->setWordWrap(true);
	outer->addWidget(hint);

	auto *toolbar = new QHBoxLayout;
	toolbar->setSpacing(6);
	auto *addFiles = new QPushButton(tr("Add Files..."), this);
	auto *addFolder = new QPushButton(tr("Add Folder..."), this);
	auto *newFolder = new QPushButton(tr("New Folder"), this);
	renameButton = new QPushButton(tr("Rename"), this);
	removeButton = new QPushButton(tr("Remove"), this);
	reloadButton = new QPushButton(tr("Reload"), this);
	changeButton = new QPushButton(tr("Change File..."), this);
	for (QPushButton *b : {addFiles, addFolder, newFolder, renameButton, removeButton, reloadButton, changeButton})
		toolbar->addWidget(b);
	toolbar->addStretch(1);
	outer->addLayout(toolbar);

	auto *columns = new QHBoxLayout;
	columns->setSpacing(12);
	auto *assetTree = new AssetTree(this);
	tree = assetTree;
	tree->setHeaderHidden(true);
	tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	tree->setDragDropMode(QAbstractItemView::DragDrop);
	tree->setDefaultDropAction(Qt::MoveAction);
	tree->setDropIndicatorShown(true);
	tree->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::DoubleClicked);
	tree->setIconSize(QSize(18, 18));
	tree->setAnimated(true);
	columns->addWidget(tree, 2);

	auto *right = new QVBoxLayout;
	preview = new ObsDisplay(ObsDisplay::Mode::Source);
	preview->setFitSource(true);
	auto *box = new AspectBox(preview, 0, this);
	box->setCentred(true);
	box->setMinimumHeight(220);
	box->setAspect(double(engine->baseWidth()) / double(std::max(1u, engine->baseHeight())));
	right->addWidget(box, 1);
	auto *transport = new QHBoxLayout;
	playButton = new QPushButton(this);
	playButton->setIcon(Icons::icon(Icons::Glyph::Play));
	playButton->setFixedWidth(48);
	playButton->setEnabled(false);
	timeLabel = new QLabel(this);
	transport->addWidget(playButton);
	transport->addWidget(timeLabel, 1);
	right->addLayout(transport);
	info = new QLabel(this);
	info->setWordWrap(true);
	info->setTextInteractionFlags(Qt::TextSelectableByMouse);
	right->addWidget(info);
	columns->addLayout(right, 3);
	outer->addLayout(columns, 1);

	auto *close = new QPushButton(tr("Close"), this);
	auto *bottom = new QHBoxLayout;
	bottom->addStretch(1);
	bottom->addWidget(close);
	outer->addLayout(bottom);

	// Enter confirms a name being edited in the tree; it must never press a button of the window.
	for (QPushButton *b : findChildren<QPushButton *>()) {
		b->setAutoDefault(false);
		b->setDefault(false);
	}

	timeTimer = new QTimer(this);
	timeTimer->setInterval(250);
	connect(timeTimer, &QTimer::timeout, this, &AssetsWindow::updateTime);

	connect(addFiles, &QPushButton::clicked, this, [this] {
		const QStringList paths = QFileDialog::getOpenFileNames(
			this, tr("Add assets"), QSettings().value(FolderKey).toString(),
			tr("Videos and images (*.mp4 *.m4v *.mov *.mkv *.avi *.wmv *.flv *.webm *.ts *.mts *.m2ts *.mxf "
			   "*.mpg *.mpeg *.ogv *.png *.jpg *.jpeg *.bmp *.gif *.tga *.webp *.tif *.tiff);;All (*)"));
		if (!paths.isEmpty())
			QSettings().setValue(FolderKey, QFileInfo(paths.first()).absolutePath());
		addPaths(paths, targetFolder());
	});
	connect(addFolder, &QPushButton::clicked, this, [this] {
		const QString dir = QFileDialog::getExistingDirectory(this, tr("Add a folder"), QSettings().value(FolderKey).toString());
		if (dir.isEmpty())
			return;
		QSettings().setValue(FolderKey, QFileInfo(dir).absolutePath());
		addPaths({dir}, targetFolder());
	});
	connect(newFolder, &QPushButton::clicked, this, [this] {
		const int parent = targetFolder();
		expanded.insert(parent);
		AssetFolder *folder = engine->addAssetFolder(tr("New Folder"), parent);
		// Straight into renaming, like a file manager.
		for (QTreeWidgetItem *item : tree->findItems(folder->name, Qt::MatchExactly | Qt::MatchRecursive))
			if (item->data(0, KindRole).toInt() == 1 && item->data(0, IdRole).toInt() == folder->id) {
				tree->setCurrentItem(item);
				tree->editItem(item);
			}
	});
	connect(renameButton, &QPushButton::clicked, this, [this] {
		if (QTreeWidgetItem *item = tree->currentItem())
			tree->editItem(item);
	});
	connect(removeButton, &QPushButton::clicked, this, &AssetsWindow::removeSelected);
	// Right click on an asset / folder: the same actions as the buttons above.
	tree->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(tree, &QWidget::customContextMenuRequested, this, [this](const QPoint &at) {
		QTreeWidgetItem *item = tree->itemAt(at);
		if (!item)
			return;
		if (!item->isSelected()) {
			tree->clearSelection();
			item->setSelected(true);
		}
		tree->setCurrentItem(item);
		QMenu menu(this);
		const bool asset = item->data(0, KindRole).toInt() != 1;
		if (asset) {
			menu.addAction(tr("Reload"), reloadButton, &QPushButton::click);
			menu.addAction(tr("Change File..."), changeButton, &QPushButton::click);
			menu.addSeparator();
		}
		menu.addAction(tr("Rename"), renameButton, &QPushButton::click);
		menu.addAction(tr("Remove"), removeButton, &QPushButton::click);
		menu.exec(tree->viewport()->mapToGlobal(at));
	});
	// Reload: the selected assets read their files again (updated on disk). Change File: another file
	// for the current asset. Both keep the asset, so its layers keep their settings.
	connect(reloadButton, &QPushButton::clicked, this, [this] {
		int done = 0;
		for (QTreeWidgetItem *item : tree->selectedItems())
			if (item->data(0, KindRole).toInt() != 1 && engine->reloadAsset(engine->findAsset(item->data(0, IdRole).toInt())))
				done++;
		previewAssetId = -1; // the preview opens the new file too
		showSelected();
		info->setText(tr("%n asset(s) reloaded from disk.", nullptr, done));
	});
	connect(changeButton, &QPushButton::clicked, this, [this] {
		QTreeWidgetItem *item = tree->currentItem();
		Asset *asset = item && item->data(0, KindRole).toInt() != 1 ? engine->findAsset(item->data(0, IdRole).toInt()) : nullptr;
		if (!asset)
			return;
		const QString path = QFileDialog::getOpenFileName(
			this, tr("Change the file of %1").arg(asset->name), QFileInfo(asset->path).absolutePath(),
			tr("Videos and images (*.mp4 *.m4v *.mov *.mkv *.avi *.wmv *.flv *.webm *.ts *.mts *.m2ts *.mxf "
			   "*.mpg *.mpeg *.ogv *.png *.jpg *.jpeg *.bmp *.gif *.tga *.webp *.tif *.tiff);;All (*)"));
		if (path.isEmpty())
			return;
		if (!engine->reloadAsset(asset, path)) {
			info->setText(tr("That file cannot be used as an asset."));
			return;
		}
		previewAssetId = -1;
		showSelected();
		info->setText(tr("%1 now shows %2; its layers keep their settings.").arg(asset->name, QFileInfo(path).fileName()));
	});
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	connect(playButton, &QPushButton::clicked, this, &AssetsWindow::togglePlay);

	connect(tree, &QTreeWidget::itemSelectionChanged, this, &AssetsWindow::showSelected);
	connect(tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item) {
		if (filling)
			return;
		const int id = item->data(0, IdRole).toInt();
		const QString name = item->text(0);
		// The tree is rebuilt by the engine's signal: rename after this handler returns.
		QTimer::singleShot(0, this, [this, id, name, folder = item->data(0, KindRole).toInt() == 1] {
			if (folder)
				engine->renameAssetFolder(engine->findAssetFolder(id), name);
			else
				engine->renameAsset(engine->findAsset(id), name);
			refill(); // an empty name goes back to the old one
		});
	});
	connect(tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
		if (!filling)
			expanded.insert(item->data(0, IdRole).toInt());
	});
	connect(tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item) {
		if (!filling)
			expanded.remove(item->data(0, IdRole).toInt());
	});
	assetTree->onMove = [this](QTreeWidgetItem *target, bool into, const QList<QTreeWidgetItem *> &items) {
		int folderId = 0;
		if (target)
			folderId = target->data(0, KindRole).toInt() == 1 && into
					   ? target->data(0, IdRole).toInt()
					   : (target->parent() ? target->parent()->data(0, IdRole).toInt() : 0);
		// Defer: the drag is still running inside Qt's drop handler.
		QList<QTreeWidgetItem *> copy = items;
		std::vector<std::pair<int, int>> moved; // kind, id
		for (QTreeWidgetItem *i : copy)
			moved.push_back({i->data(0, KindRole).toInt(), i->data(0, IdRole).toInt()});
		QTimer::singleShot(0, this, [this, moved, folderId] {
			engine->beginAssetBatch();
			for (const auto &[kind, id] : moved) {
				if (kind == 1)
					engine->moveAssetFolder(engine->findAssetFolder(id), folderId);
				else
					engine->moveAsset(engine->findAsset(id), folderId);
			}
			engine->endAssetBatch();
			expanded.insert(folderId);
			refill();
		});
	};
	assetTree->onFiles = [this](QTreeWidgetItem *target, const QStringList &paths) {
		int folderId = 0;
		if (target)
			folderId = target->data(0, KindRole).toInt() == 1
					   ? target->data(0, IdRole).toInt()
					   : (target->parent() ? target->parent()->data(0, IdRole).toInt() : 0);
		addPaths(paths, folderId);
	};
	assetTree->onDelete = [this] { removeSelected(); };

	connect(engine, &Engine::assetsChanged, this, &AssetsWindow::refill);
	connect(engine, &Engine::stateChanged, this, [this] {
		if (!filling)
			showSelected(); // "used on" follows the layers
	});
	refill();
}

AssetsWindow::~AssetsWindow()
{
	setPreview(nullptr);
}

void AssetsWindow::showWindow(Engine *engine, QWidget *parent)
{
	static QPointer<AssetsWindow> window;
	if (!window) {
		window = new AssetsWindow(engine, parent);
		window->setAttribute(Qt::WA_DeleteOnClose);
	}
	window->show();
	window->raise();
	window->activateWindow();
}

void AssetsWindow::refill()
{
	// Keep the selection and the open folders.
	QSet<QPair<int, int>> selected;
	for (QTreeWidgetItem *item : tree->selectedItems())
		selected.insert({item->data(0, KindRole).toInt(), item->data(0, IdRole).toInt()});
	QPair<int, int> current{-1, 0};
	if (QTreeWidgetItem *item = tree->currentItem())
		current = {item->data(0, KindRole).toInt(), item->data(0, IdRole).toInt()};

	filling = true;
	{
		const QSignalBlocker block(tree);
		tree->clear();
		const QIcon folderIcon = QApplication::style()->standardIcon(QStyle::SP_DirIcon);
		QTreeWidgetItem *currentItem = nullptr;
		std::function<void(QTreeWidgetItem *, int)> fill = [&](QTreeWidgetItem *parent, int folderId) {
			auto make = [&](int kind, int id, const QString &text, const QIcon &icon) {
				auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
				item->setText(0, text);
				item->setIcon(0, icon);
				item->setData(0, KindRole, kind);
				item->setData(0, IdRole, id);
				Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable | Qt::ItemIsDragEnabled;
				if (kind == 1)
					flags |= Qt::ItemIsDropEnabled;
				item->setFlags(flags);
				if (selected.contains({kind, id}))
					item->setSelected(true);
				if (current == QPair<int, int>{kind, id})
					currentItem = item;
				return item;
			};
			for (AssetFolder *f : engine->assetSubfolders(folderId)) {
				QTreeWidgetItem *item = make(1, f->id, f->name, folderIcon);
				fill(item, f->id);
				item->setExpanded(expanded.contains(f->id));
			}
			for (Asset *a : engine->assetsIn(folderId)) {
				make(0, a->id, a->name, Icons::icon(a->video ? Icons::Glyph::Video : Icons::Glyph::Image));
			}
		};
		fill(nullptr, 0);
		if (currentItem)
			tree->setCurrentItem(currentItem, 0, QItemSelectionModel::NoUpdate);
	}
	filling = false;
	showSelected();
}

Asset *AssetsWindow::selectedAsset() const
{
	QTreeWidgetItem *item = tree->currentItem();
	if (!item || item->data(0, KindRole).toInt() != 0 || !item->isSelected())
		return nullptr;
	return engine->findAsset(item->data(0, IdRole).toInt());
}

int AssetsWindow::targetFolder() const
{
	QTreeWidgetItem *item = tree->currentItem();
	if (!item || !item->isSelected())
		return 0;
	if (item->data(0, KindRole).toInt() == 1)
		return item->data(0, IdRole).toInt();
	return item->parent() ? item->parent()->data(0, IdRole).toInt() : 0;
}

void AssetsWindow::showSelected()
{
	Asset *asset = selectedAsset();
	setPreview(asset);
	const bool any = !tree->selectedItems().isEmpty();
	removeButton->setEnabled(any);
	renameButton->setEnabled(tree->currentItem() && tree->currentItem()->isSelected());
	const bool oneAsset = tree->currentItem() && tree->currentItem()->isSelected() && tree->currentItem()->data(0, KindRole).toInt() != 1;
	changeButton->setEnabled(oneAsset);
	reloadButton->setEnabled(any);
	if (!asset) {
		QTreeWidgetItem *item = tree->currentItem();
		if (item && item->isSelected() && item->data(0, KindRole).toInt() == 1)
			info->setText(tr("Folder <b>%1</b>").arg(item->text(0).toHtmlEscaped()));
		else
			info->setText(engine->assets().empty()
					      ? tr("No assets yet: Add Files..., Add Folder... or drop videos, images and folders here.")
					      : QString());
		return;
	}
	const QStringList users = engine->assetUsers(asset);
	QString text = QStringLiteral("<b>%1</b><br>%2<br>%3")
			       .arg(asset->name.toHtmlEscaped(), QDir::toNativeSeparators(asset->path).toHtmlEscaped(),
				    asset->video ? tr("Video (loops on air)") : tr("Image"));
	if (!QFileInfo(asset->path).isFile())
		text += QStringLiteral("<br><span style='color:#FF6B6B'>%1</span>").arg(tr("File not found"));
	text += QStringLiteral("<br>") + (users.isEmpty() ? tr("Not used on any layer")
							 : tr("Used on the layers of: %1").arg(users.join(QStringLiteral(", ")).toHtmlEscaped()));
	info->setText(text);
}

void AssetsWindow::setPreview(Asset *asset)
{
	const int id = asset ? asset->id : 0;
	if (id == previewAssetId && (id == 0 || previewPlayer || !asset->video))
		return;
	previewAssetId = id;
	preview->setSource(nullptr);
	if (previewPlayer) {
		obs_source_dec_showing(previewPlayer);
		previewPlayer = nullptr; // libobs closes it on its own threads
	}
	timeTimer->stop();
	playButton->setIcon(Icons::icon(Icons::Glyph::Play));
	playButton->setEnabled(asset && asset->video);
	timeLabel->clear();
	if (!asset)
		return;
	if (!asset->video) {
		preview->setSource(asset->source); // an image: the asset itself (nothing to play)
		return;
	}
	// A video gets its own player here, so Play / Pause never changes the asset on air.
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "local_file", asset->path.toUtf8().constData());
	obs_data_set_bool(settings, "looping", true);
	obs_data_set_bool(settings, "start_paused", true);
	obs_data_set_bool(settings, "restart_on_activate", false); // it never goes on air: open now
	obs_data_set_bool(settings, "close_when_inactive", false);
	obs_data_set_bool(settings, "hw_decode", true);
	previewPlayer = obs_source_create_private("ffmpeg_source", "assets preview", settings);
	if (!previewPlayer)
		return;
	obs_source_set_muted(previewPlayer, true);
	obs_source_set_audio_mixers(previewPlayer, 0);
	obs_source_inc_showing(previewPlayer);
	preview->setSource(previewPlayer);
	timeTimer->start();
}

void AssetsWindow::togglePlay()
{
	if (!previewPlayer)
		return;
	const bool playing = obs_source_media_get_state(previewPlayer) == OBS_MEDIA_STATE_PLAYING;
	obs_source_media_play_pause(previewPlayer, playing);
	playButton->setIcon(Icons::icon(playing ? Icons::Glyph::Play : Icons::Glyph::Pause));
}

void AssetsWindow::updateTime()
{
	if (!previewPlayer)
		return;
	const int64_t duration = obs_source_media_get_duration(previewPlayer);
	timeLabel->setText(duration > 0 ? QStringLiteral("%1 / %2").arg(formatTime(obs_source_media_get_time(previewPlayer)),
								     formatTime(duration))
					: QString());
}

void AssetsWindow::addPaths(const QStringList &paths, int folderId)
{
	QStringList files, dirs;
	for (const QString &p : paths) {
		const QFileInfo info(p);
		if (info.isDir())
			dirs << info.absoluteFilePath();
		else if (Engine::isAssetFile(p))
			files << p;
	}
	if (!files.isEmpty()) {
		engine->beginAssetBatch();
		for (const QString &f : files)
			engine->addAsset(f, folderId);
		engine->endAssetBatch();
		expanded.insert(folderId);
	}
	// Folders are read on a worker thread (a big or network folder must not freeze the window),
	// then added here as folders with their files.
	QPointer<AssetsWindow> self(this);
	QPointer<Engine> eng(engine);
	for (const QString &dir : dirs) {
		QThreadPool::globalInstance()->start([self, eng, dir, folderId] {
			auto found = std::make_shared<std::vector<ScannedDir>>();
			int count = 0;
			scan(QDir(dir), QString(), *found, count);
			QMetaObject::invokeMethod(
				qApp,
				[self, eng, dir, folderId, found, count] {
					if (!eng || found->empty())
						return;
					eng->beginAssetBatch();
					std::map<QString, int> ids; // relative path -> folder id
					for (const ScannedDir &d : *found) {
						const int slash = int(d.relative.lastIndexOf(QLatin1Char('/')));
						const int parent = d.relative.isEmpty() ? folderId
								   : ids[slash < 0 ? QString() : d.relative.left(slash)];
						const QString name = d.relative.isEmpty() ? QFileInfo(dir).fileName()
											  : d.relative.mid(slash + 1);
						AssetFolder *folder = eng->addAssetFolder(name, parent);
						ids[d.relative] = folder->id;
						for (const QString &f : d.files)
							eng->addAsset(f, folder->id);
						if (self)
							self->expanded.insert(folder->id);
					}
					if (self)
						self->expanded.insert(folderId);
					eng->endAssetBatch();
					if (self && count >= MaxImportFiles)
						self->info->setText(tr("Only the first %1 files were added.").arg(MaxImportFiles));
				},
				Qt::QueuedConnection);
		});
	}
}

void AssetsWindow::removeSelected()
{
	std::vector<int> assetIds, folderIds;
	QStringList users;
	int inside = 0;
	std::function<void(int)> collect = [&](int folderId) {
		for (Asset *a : engine->assetsIn(folderId)) {
			users << engine->assetUsers(a);
			inside++;
		}
		for (AssetFolder *f : engine->assetSubfolders(folderId))
			collect(f->id);
	};
	for (QTreeWidgetItem *item : tree->selectedItems()) {
		const int id = item->data(0, IdRole).toInt();
		if (item->data(0, KindRole).toInt() == 1) {
			folderIds.push_back(id);
			collect(id);
		} else if (Asset *a = engine->findAsset(id)) {
			assetIds.push_back(id);
			users << engine->assetUsers(a);
		}
	}
	if (assetIds.empty() && folderIds.empty())
		return;
	users.removeDuplicates();
	QStringList notes;
	if (inside)
		notes << tr("The selected folders hold %n asset(s).", nullptr, inside);
	if (!users.isEmpty())
		notes << tr("Used on the layers of: %1 (those layers become empty).").arg(users.join(QStringLiteral(", ")));
	if (!notes.isEmpty() &&
	    !confirmDestructive(this, tr("Remove assets"), tr("Remove the selected assets and folders?"), tr("Remove"),
				notes.join(QLatin1Char('\n'))))
		return;
	engine->beginAssetBatch();
	for (int id : assetIds)
		engine->removeAsset(engine->findAsset(id));
	for (int id : folderIds)
		engine->removeAssetFolder(engine->findAssetFolder(id)); // nullptr if inside one removed before
	engine->endAssetBatch();
}

void AssetsWindow::dragEnterEvent(QDragEnterEvent *event)
{
	if (event->mimeData()->hasUrls())
		event->acceptProposedAction();
}

void AssetsWindow::dropEvent(QDropEvent *event)
{
	QStringList paths;
	for (const QUrl &url : event->mimeData()->urls())
		if (url.isLocalFile())
			paths << url.toLocalFile();
	addPaths(paths, 0);
	event->acceptProposedAction();
}
