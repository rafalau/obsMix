// Add Input > Title: a path with Browse, tabs Examples (the titles shipped with obsMix) and Recent,
// and a grid of thumbnails read / drawn on a worker thread. docs/14.
#include "AddInputDialog.hpp"

#include "Engine.hpp"
#include "Title.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTabBar>
#include <QVBoxLayout>

#include <memory>
#include <thread>

namespace {

const QSize TileSize(224, 126);
const char *LastTabKey = "addInput/titleTab";
const char *HistoryKey = "title";

// The example titles shipped with obsMix ("titles" next to the program, see app/titles).
QString examplesFolder()
{
	return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("titles"));
}

// A tile: the title on a checkerboard (it is transparent).
QIcon tileIcon(const QImage &thumbnail)
{
	QPixmap pm(TileSize);
	pm.fill(QColor(0xC8, 0xC8, 0xC8));
	QPainter p(&pm);
	const int cell = 8;
	for (int y = 0; y < TileSize.height(); y += cell)
		for (int x = (y / cell % 2) * cell; x < TileSize.width(); x += 2 * cell)
			p.fillRect(x, y, cell, cell, QColor(0xA8, 0xA8, 0xA8));
	if (!thumbnail.isNull())
		p.drawImage(QRect(QPoint(), TileSize), thumbnail.scaled(TileSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
	return QIcon(pm);
}

} // namespace

QIcon AddInputDialog::titleIcon()
{
	QPixmap pm(44, 44);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setBrush(Qt::white);
	p.setPen(Qt::NoPen);
	p.drawRect(QRectF(7, 6, 30, 8));
	p.drawRect(QRectF(17, 6, 10, 32));
	return QIcon(pm);
}

QWidget *AddInputDialog::titlePage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(8);
	auto *row = new QHBoxLayout;
	auto *path = new QLineEdit(w);
	path->setPlaceholderText(tr("Title file (.obstitle or GT .gtzip)"));
	auto *browse = new QPushButton(tr("Browse"), w);
	row->addWidget(path, 1);
	row->addWidget(browse);
	l->addLayout(row);

	auto *tabs = new QTabBar(w);
	tabs->setExpanding(false);
	tabs->setDrawBase(false);
	auto *grid = new QListWidget(w);
	grid->setViewMode(QListView::IconMode);
	grid->setIconSize(TileSize);
	grid->setGridSize(TileSize + QSize(34, 40));
	grid->setResizeMode(QListView::Adjust);
	grid->setMovement(QListView::Static);
	grid->setWordWrap(true);
	grid->setUniformItemSizes(true);
	l->addWidget(tabs);
	l->addWidget(grid, 1);

	// Tabs: the examples shipped with obsMix, then Recent.
	const QString root = examplesFolder();
	const QStringList folders{QString()};
	tabs->addTab(tr("Examples"));
	const int recentTab = tabs->addTab(tr("Recent"));

	auto showTab = [this, tabs, grid, root, folders, recentTab](int index) {
		grid->clear();
		QStringList files;
		if (index == recentTab) {
			for (const QString &f : history(QString::fromLatin1(HistoryKey)))
				files << f; // checked on OK: listing must not touch the disk here
		} else if (index >= 0 && index < folders.size()) {
			const QDir dir(root);
			for (const QString &name : dir.entryList({QStringLiteral("*.obstitle")}, QDir::Files, QDir::Name))
				files << dir.filePath(name);
		}
		QSettings().setValue(LastTabKey, tabs->tabText(index));
		const QIcon blank = tileIcon({});
		for (const QString &file : files) {
			auto *item = new QListWidgetItem(blank, QFileInfo(file).completeBaseName(), grid);
			item->setData(Qt::UserRole, file);
		}
		// Thumbnails are read from the zips on a worker thread and filled in as they come.
		QPointer<QListWidget> target(grid);
		const int generation = grid->property("generation").toInt() + 1;
		grid->setProperty("generation", generation);
		std::thread([files, target, generation] {
			for (int i = 0; i < files.size(); i++) {
				const QImage thumb = Title::thumbnail(files[i]);
				QMetaObject::invokeMethod(
					qApp,
					[target, generation, i, thumb] {
						if (!target || target->property("generation").toInt() != generation)
							return;
						if (QListWidgetItem *item = target->item(i))
							item->setIcon(tileIcon(thumb));
					},
					Qt::QueuedConnection);
			}
		}).detach();
	};
	connect(tabs, &QTabBar::currentChanged, w, showTab);
	onShow[Title] = [tabs, showTab, recentTab] {
		if (tabs->property("shown").toBool())
			return;
		tabs->setProperty("shown", true);
		const QString last = QSettings().value(LastTabKey).toString();
		int index = recentTab;
		for (int i = 0; i < tabs->count(); i++)
			if (tabs->tabText(i) == last)
				index = i;
		if (last.isEmpty() && tabs->count() > 1 && history(QString::fromLatin1(HistoryKey)).isEmpty())
			index = 0; // first time: the examples
		const QSignalBlocker block(tabs);
		tabs->setCurrentIndex(index);
		showTab(index);
	};

	connect(grid, &QListWidget::currentItemChanged, path, [path](QListWidgetItem *item) {
		if (item)
			path->setText(QDir::toNativeSeparators(item->data(Qt::UserRole).toString()));
	});
	connect(grid, &QListWidget::itemDoubleClicked, this, [this, path](QListWidgetItem *item) {
		path->setText(QDir::toNativeSeparators(item->data(Qt::UserRole).toString()));
		accept();
	});
	connect(browse, &QPushButton::clicked, w, [this, path, root, tabs, grid, showTab, recentTab] {
		QString start = path->text().isEmpty() ? root : QFileInfo(path->text()).absolutePath();
		const QString file =
			QFileDialog::getOpenFileName(this, tr("Open Title"), start,
						     tr("Titles (*.obstitle *.gtzip *.psd *.psb);;obsMix titles (*.obstitle);;GT titles to import (*.gtzip);;Photoshop (*.psd *.psb);;All files (*)"));
		if (file.isEmpty())
			return;
		// First in Recent at once, shown and chosen there.
		rememberTitle(file);
		{
			const QSignalBlocker block(tabs);
			tabs->setCurrentIndex(recentTab);
		}
		showTab(recentTab);
		grid->setCurrentRow(0);
		path->setText(QDir::toNativeSeparators(file));
	});

	makers[Title] = [this, path](QString *problem) -> Input * {
		const QString file = QDir::fromNativeSeparators(path->text().trimmed());
		if (file.isEmpty()) {
			*problem = tr("Pick a title (or Browse).");
			return nullptr;
		}
		if (!QFileInfo(file).isFile()) {
			*problem = tr("File not found: %1").arg(QDir::toNativeSeparators(file));
			return nullptr;
		}
		Input *in = engine->addTitleInput(file);
		if (in)
			rememberTitle(file);
		else
			*problem = tr("Could not open the title: %1").arg(QFileInfo(file).fileName());
		return in;
	};
	return w;
}

void AddInputDialog::rememberTitle(const QString &file)
{
	remember(QString::fromLatin1(HistoryKey), QDir::fromNativeSeparators(file));
}
