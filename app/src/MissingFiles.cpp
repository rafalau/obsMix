#include "MissingFiles.hpp"

#include "Widgets.hpp"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <thread>

namespace {

const char *Style = R"(
QDialog { background: #15191E; }
QLabel { color: #E6EAEE; background: transparent; }
QLabel#name { font-weight: 700; font-size: 11pt; }
QPushButton { background: #2A323B; color: #FFFFFF; border: 1px solid #36404A; border-radius: 6px; padding: 7px 18px;
	font-weight: 600; min-width: 90px; }
QPushButton:hover { background: #333C46; }
QPushButton:disabled { color: #6B7580; }
QPushButton#open { background: #3B8EF0; border: none; }
QPushButton#open:hover { background: #5AA2F5; }
QTreeWidget { background: #FFFFFF; color: #111111; border: 1px solid #2C343C; outline: none; }
QTreeWidget::item { padding: 2px; }
QTreeWidget::item:selected { background: #CFE3FB; color: #111111; }
QHeaderView::section { background: #F2F4F6; color: #111111; border: none; border-right: 1px solid #DADDE1; padding: 3px 6px; }
)";

const QColor MissingColour(200, 0, 0);
const QColor FoundColour(0, 130, 40);
constexpr qint64 MaxEntries = 3000000; // a whole disk: stop rather than run for ever

bool isUrl(const QString &s)
{
	return s.contains(QLatin1String("://"));
}

// The settings key of an input's file ("" when it has none). Same as Engine's inputFile.
QString fileKey(const QJsonObject &input)
{
	const QString type = input["type"].toString();
	const QJsonObject s = input["settings"].toObject();
	if (type == QLatin1String("video"))
		return QStringLiteral("local_file");
	if (type == QLatin1String("image") || type == QLatin1String("title"))
		return QStringLiteral("file");
	if (type == QLatin1String("browser") && s["is_local_file"].toBool())
		return QStringLiteral("local_file");
	return {};
}

// Calls `visit(path, folder)` for every file path of the project and stores what it returns.
template<typename Visit> QJsonObject walk(QJsonObject project, Visit visit)
{
	QJsonArray inputs = project["inputs"].toArray();
	for (int i = 0; i < inputs.size(); i++) {
		QJsonObject o = inputs[i].toObject();
		const QString type = o["type"].toString();
		if (type == QLatin1String("list")) {
			QJsonArray items = o["items"].toArray();
			for (int j = 0; j < items.size(); j++) {
				QJsonObject it = items[j].toObject();
				it["path"] = visit(it["path"].toString(), false);
				items[j] = it;
			}
			o["items"] = items;
		} else if (type == QLatin1String("photos")) {
			o["folder"] = visit(o["folder"].toString(), true);
		} else if (const QString k = fileKey(o); !k.isEmpty()) {
			QJsonObject s = o["settings"].toObject();
			s[k] = visit(s[k].toString(), false);
			o["settings"] = s;
		}
		inputs[i] = o;
	}
	project["inputs"] = inputs;

	QJsonArray assets = project["assets"].toArray();
	for (int i = 0; i < assets.size(); i++) {
		QJsonObject a = assets[i].toObject();
		a["path"] = visit(a["path"].toString(), false);
		assets[i] = a;
	}
	if (project.contains("assets"))
		project["assets"] = assets;

	QJsonArray sources = project["dataSources"].toArray();
	for (int i = 0; i < sources.size(); i++) {
		QJsonObject d = sources[i].toObject();
		const QString location = d["location"].toString();
		if (!location.isEmpty() && !isUrl(location))
			d["location"] = visit(location, false);
		sources[i] = d;
	}
	if (project.contains("dataSources"))
		project["dataSources"] = sources;
	return project;
}

bool exists(const QString &path, bool folder)
{
	const QFileInfo info(path);
	return folder ? info.isDir() : info.isFile();
}

// How many path parts, from the end, two paths share ("VIDEOS/01.mp4" in both = 2).
int sharedTail(const QStringList &a, const QStringList &b)
{
	int n = 0;
	while (n < a.size() && n < b.size() && a[a.size() - 1 - n].compare(b[b.size() - 1 - n], Qt::CaseInsensitive) == 0)
		n++;
	return n;
}

QStringList parts(const QString &path)
{
	return QDir::cleanPath(QDir::fromNativeSeparators(path)).split(QLatin1Char('/'), Qt::SkipEmptyParts);
}

} // namespace

QString MissingFiles::key(const QString &path)
{
	return QDir::cleanPath(QDir::fromNativeSeparators(path)).toLower();
}

QList<MissingFiles::Ref> MissingFiles::find(const QJsonObject &project)
{
	QList<Ref> refs;
	QSet<QString> seen;
	walk(project, [&](const QString &path, bool folder) {
		if (!path.isEmpty() && !exists(path, folder) && !seen.contains(key(path))) {
			seen.insert(key(path));
			refs.push_back({path, folder});
		}
		return path;
	});
	return refs;
}

QJsonObject MissingFiles::relink(const QJsonObject &project, const QHash<QString, QString> &moved)
{
	return walk(project, [&](const QString &path, bool) { return moved.value(key(path), path); });
}

// --- the search ---------------------------------------------------------------------------------

struct MissingFilesDialog::Search {
	std::atomic<bool> cancel{false};
};

namespace {

// Worker thread: every entry of `root` and its subfolders (hidden ones skipped: system and app
// data), matched by name to the missing paths; the best match shares the most path parts.
QHash<QString, QString> searchFolder(const QString &root, const QList<MissingFiles::Ref> &wanted,
				     const std::atomic<bool> &cancel, int *scanned)
{
	QHash<QString, QList<int>> byName; // lower-case name → wanted indexes
	QList<QStringList> wantedParts;
	for (int i = 0; i < wanted.size(); i++) {
		wantedParts.push_back(parts(wanted[i].path));
		byName[QFileInfo(wanted[i].path).fileName().toLower()].push_back(i);
	}
	QVector<int> bestScore(wanted.size(), -1);
	QVector<QString> best(wanted.size());
	QDirIterator it(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System, QDirIterator::Subdirectories);
	qint64 count = 0;
	while (it.hasNext() && !cancel && count < MaxEntries) {
		const QString path = it.next();
		count++;
		const auto match = byName.constFind(it.fileName().toLower());
		if (match == byName.constEnd())
			continue;
		const QFileInfo info = it.fileInfo();
		const QStringList here = parts(path);
		for (int i : *match) {
			if (wanted[i].folder ? !info.isDir() : !info.isFile())
				continue;
			const int score = sharedTail(wantedParts[i], here);
			if (score > bestScore[i]) {
				bestScore[i] = score;
				best[i] = path;
			}
		}
	}
	*scanned = int(qMin<qint64>(count, INT_MAX));
	QHash<QString, QString> found;
	for (int i = 0; i < wanted.size(); i++)
		if (!best[i].isEmpty())
			found.insert(MissingFiles::key(wanted[i].path), best[i]);
	return found;
}

} // namespace

// --- the dialog ---------------------------------------------------------------------------------

MissingFilesDialog::MissingFilesDialog(const QString &projectName, const QJsonObject &project, QWidget *parent)
	: QDialog(parent), original(project), refs(MissingFiles::find(project))
{
	setWindowTitle(tr("Missing Files"));
	setStyleSheet(QString::fromLatin1(Style));
	resize(1040, 560);

	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(14, 12, 14, 12);
	outer->setSpacing(8);
	auto *name = new QLabel(projectName, this);
	name->setObjectName("name");
	outer->addWidget(name);
	auto *text = new QLabel(tr("%n file(s) of this project were not found: moved or renamed. Click Locate Folder "
				   "and choose the folder where they are now: obsMix looks in it and in all its "
				   "subfolders and puts them back.",
				   nullptr, int(refs.size())),
				this);
	text->setWordWrap(true);
	outer->addWidget(text);

	list = new QTreeWidget(this);
	list->setColumnCount(3);
	list->setHeaderLabels({tr("File"), tr("Was in"), tr("Now")});
	list->setRootIsDecorated(false);
	list->setUniformRowHeights(true);
	list->setTextElideMode(Qt::ElideMiddle);
	list->header()->setStretchLastSection(true);
	outer->addWidget(list, 1);

	auto *statusRow = new QHBoxLayout;
	spinner = new Spinner(this);
	spinner->stop();
	status = new QLabel(this);
	statusRow->addWidget(spinner);
	statusRow->addWidget(status, 1);
	outer->addLayout(statusRow);

	auto *buttons = new QHBoxLayout;
	locateButton = new QPushButton(tr("Locate Folder..."), this);
	openButton = new QPushButton(this);
	openButton->setObjectName("open");
	buttons->addWidget(locateButton);
	buttons->addStretch(1);
	buttons->addWidget(openButton);
	outer->addLayout(buttons);
	for (QPushButton *b : findChildren<QPushButton *>())
		b->setAutoDefault(false);
	locateButton->setDefault(true);

	connect(locateButton, &QPushButton::clicked, this, [this] {
		if (running)
			running->cancel = true; // "Stop"
		else
			locateFolder();
	});
	connect(openButton, &QPushButton::clicked, this, &QDialog::accept);
	fill();
}

MissingFilesDialog::~MissingFilesDialog()
{
	if (running)
		running->cancel = true; // the worker stops at its next entry and finds no dialog
}

QJsonObject MissingFilesDialog::project() const
{
	return moved.isEmpty() ? original : MissingFiles::relink(original, moved);
}

int MissingFilesDialog::stillMissing() const
{
	int n = 0;
	for (const MissingFiles::Ref &r : refs)
		n += moved.contains(MissingFiles::key(r.path)) ? 0 : 1;
	return n;
}

void MissingFilesDialog::fill()
{
	list->clear();
	for (const MissingFiles::Ref &r : refs) {
		const QString now = moved.value(MissingFiles::key(r.path));
		const QFileInfo info(r.path);
		auto *item = new QTreeWidgetItem(list, {info.fileName() + (r.folder ? QStringLiteral("  (folder)") : QString()),
							QDir::toNativeSeparators(info.absolutePath()),
							now.isEmpty() ? tr("Missing") : QDir::toNativeSeparators(now)});
		for (int c = 0; c < 3; c++)
			item->setForeground(c, now.isEmpty() ? MissingColour : FoundColour);
	}
	list->header()->resizeSection(0, 300);
	list->header()->resizeSection(1, 330);
	const int left = stillMissing();
	openButton->setText(left ? tr("Open without them") : tr("Open"));
	openButton->setDefault(left == 0);
	locateButton->setDefault(left != 0);
}

void MissingFilesDialog::locateFolder()
{
	const QString start = QDir::homePath();
	const QString root = QFileDialog::getExistingDirectory(this, tr("Folder where the files are now"), start);
	if (root.isEmpty())
		return;
	QList<MissingFiles::Ref> wanted;
	for (const MissingFiles::Ref &r : refs)
		if (!moved.contains(MissingFiles::key(r.path)))
			wanted.push_back(r);
	if (wanted.isEmpty())
		return;

	running = std::make_shared<Search>();
	spinner->start();
	status->setText(tr("Searching in %1 and its subfolders...").arg(QDir::toNativeSeparators(root)));
	locateButton->setText(tr("Stop"));
	openButton->setEnabled(false);

	// Disk reads off the UI thread; the result comes back queued (the dialog may be gone by then).
	QPointer<MissingFilesDialog> self(this);
	std::shared_ptr<Search> search = running;
	std::thread([self, search, root, wanted] {
		int scanned = 0;
		const QHash<QString, QString> found = searchFolder(root, wanted, search->cancel, &scanned);
		const bool cancelled = search->cancel;
		QMetaObject::invokeMethod(
			qApp,
			[self, found, scanned, cancelled] {
				if (self)
					self->searchDone(found, scanned, cancelled);
			},
			Qt::QueuedConnection);
	}).detach();
}

void MissingFilesDialog::searchDone(const QHash<QString, QString> &found, int scanned, bool cancelled)
{
	running.reset();
	spinner->stop();
	locateButton->setText(tr("Locate Folder..."));
	openButton->setEnabled(true);
	for (auto it = found.begin(); it != found.end(); ++it)
		moved.insert(it.key(), it.value());
	fill();
	const int left = stillMissing();
	QString text = cancelled ? tr("Search stopped. ") : QString();
	text += tr("Found %1 of %2 (%3 items looked at).").arg(refs.size() - left).arg(refs.size()).arg(scanned);
	if (left)
		text += QLatin1Char(' ') + tr("Locate Folder again for the others, or open without them.");
	status->setText(text);
}

QJsonObject MissingFilesDialog::check(const QString &projectName, const QJsonObject &project, QWidget *parent)
{
	if (MissingFiles::find(project).isEmpty())
		return project;
	MissingFilesDialog dialog(projectName, project, parent);
	dialog.exec();
	return dialog.project();
}
