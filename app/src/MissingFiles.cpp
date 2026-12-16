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
#include <QLocale>
#include <QSettings>
#include <QTimer>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <thread>

namespace {

const char *Style = R"(
QDialog { background: #1B1D23; }
QLabel { color: #E7EAF0; background: transparent; }
QLabel#name { font-weight: 700; font-size: 11pt; }
QLabel#status { font-weight: 600; }
QPushButton { background: #3A4050; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 7px 18px;
	font-weight: 600; min-width: 90px; }
QPushButton:hover { background: #3F4553; }
QPushButton:disabled { color: #6B7580; }
QPushButton#open { background: #8B6CFF; border: none; }
QPushButton#open:hover { background: #A994FF; }
QTreeWidget { background: #FFFFFF; color: #111111; border: 1px solid #343945; outline: none; }
QTreeWidget::item { padding: 2px; }
QTreeWidget::item:selected { background: #E4DCFF; }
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

	for (const QString &key : {QStringLiteral("assets"), QStringLiteral("wipeDeck")}) {
		QJsonArray list = project[key].toArray();
		for (int i = 0; i < list.size(); i++) {
			QJsonObject a = list[i].toObject();
			a["path"] = visit(a["path"].toString(), false);
			list[i] = a;
		}
		if (project.contains(key))
			project[key] = list;
	}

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
	std::atomic<qint64> scanned{0};
};

namespace {

// A folder that moved: every path under `from` is now under `to` (both cleaned, '/').
struct Move {
	QString from, to;
};

// The move one found file shows: the path parts they do not share at the end
// ("D:/Dropbox/X/a.mp4" → "C:/Users/me/Dropbox/X/a.mp4": D:/Dropbox → C:/Users/me/Dropbox).
Move moveOf(const QString &oldPath, const QString &newPath)
{
	const QStringList a = parts(oldPath), b = parts(newPath);
	const int shared = sharedTail(a, b);
	return {a.mid(0, a.size() - shared).join(QLatin1Char('/')), b.mid(0, b.size() - shared).join(QLatin1Char('/'))};
}

// Worker thread: the missing paths that exist under a known move (no folder walk: one check each).
void applyMoves(const QList<Move> &moves, const QList<MissingFiles::Ref> &wanted, QHash<QString, QString> *found)
{
	for (const MissingFiles::Ref &r : wanted) {
		const QString k = MissingFiles::key(r.path);
		if (found->contains(k))
			continue;
		const QString path = QDir::cleanPath(QDir::fromNativeSeparators(r.path));
		for (const Move &m : moves) {
			if (m.from.isEmpty() || !path.startsWith(m.from + QLatin1Char('/'), Qt::CaseInsensitive))
				continue;
			const QString candidate = m.to + path.mid(m.from.size());
			if (exists(candidate, r.folder)) {
				found->insert(k, candidate);
				break;
			}
		}
	}
}

// Worker thread: every entry of `root` and its subfolders (hidden ones skipped: system and app
// data), matched by name to the missing paths; the best match shares the most path parts.
void searchFolder(const QString &root, const QList<MissingFiles::Ref> &wanted, MissingFilesDialog *,
		  std::atomic<bool> &cancel, std::atomic<qint64> &scanned, QHash<QString, QString> *found)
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
	while (it.hasNext() && !cancel && scanned < MaxEntries) {
		const QString path = it.next();
		scanned++;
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
	for (int i = 0; i < wanted.size(); i++)
		if (!best[i].isEmpty())
			found->insert(MissingFiles::key(wanted[i].path), best[i]);
}

// The moves found before (any project), so the next project with the same old folders opens
// relinked: "missing/moves" = ["old|new", ...], newest first.
QList<Move> savedMoves()
{
	QList<Move> moves;
	for (const QString &s : QSettings().value(QStringLiteral("missing/moves")).toStringList()) {
		const qsizetype bar = s.indexOf(QLatin1Char('|'));
		if (bar > 0)
			moves.push_back({s.left(bar), s.mid(bar + 1)});
	}
	return moves;
}

void saveMoves(const QList<Move> &moves)
{
	QStringList list;
	for (const Move &m : moves) {
		const QString s = m.from + QLatin1Char('|') + m.to;
		if (!m.from.isEmpty() && !list.contains(s, Qt::CaseInsensitive))
			list << s;
	}
	for (const Move &m : savedMoves()) {
		const QString s = m.from + QLatin1Char('|') + m.to;
		if (!list.contains(s, Qt::CaseInsensitive))
			list << s;
	}
	QSettings().setValue(QStringLiteral("missing/moves"), list.mid(0, 30));
}

} // namespace

// --- the dialog ---------------------------------------------------------------------------------

MissingFilesDialog::MissingFilesDialog(const QString &projectName, const QJsonObject &project, QWidget *parent)
	: QDialog(parent), original(project), refs(MissingFiles::find(project))
{
	setWindowTitle(tr("Missing Files"));
	setStyleSheet(QString::fromLatin1(Style));
	resize(1100, 600);

	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(14, 12, 14, 12);
	outer->setSpacing(8);
	auto *name = new QLabel(projectName, this);
	name->setObjectName("name");
	outer->addWidget(name);
	auto *text = new QLabel(tr("Files of this project were not found: they were moved or renamed. Click Locate Folder "
				   "and choose a folder where they are now: obsMix looks in it and in all its subfolders, "
				   "and also tries the same move for the others. Found files turn green; the ones still in "
				   "red can be located in another folder, as many times as needed, or one by one with "
				   "Locate File (or a double click)."),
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
	status->setObjectName("status");
	status->setWordWrap(true);
	statusRow->addWidget(spinner);
	statusRow->addWidget(status, 1);
	outer->addLayout(statusRow);

	auto *buttons = new QHBoxLayout;
	locateButton = new QPushButton(tr("Locate Folder..."), this);
	fileButton = new QPushButton(tr("Locate File..."), this);
	openButton = new QPushButton(this);
	openButton->setObjectName("open");
	buttons->addWidget(locateButton);
	buttons->addWidget(fileButton);
	buttons->addStretch(1);
	buttons->addWidget(openButton);
	outer->addLayout(buttons);
	for (QPushButton *b : findChildren<QPushButton *>())
		b->setAutoDefault(false);

	progress = new QTimer(this);
	progress->setInterval(250);
	connect(progress, &QTimer::timeout, this, [this] {
		if (running)
			status->setText(searchingText + QLatin1Char(' ') +
					tr("%1 items looked at...").arg(QLocale().toString(running->scanned.load())));
	});
	connect(locateButton, &QPushButton::clicked, this, [this] {
		if (running)
			running->cancel = true; // "Stop"
		else
			locateFolder();
	});
	connect(fileButton, &QPushButton::clicked, this, [this] { locateFile(list->currentItem()); });
	connect(list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) { locateFile(item); });
	connect(list, &QTreeWidget::currentItemChanged, this, &MissingFilesDialog::updateButtons);
	connect(openButton, &QPushButton::clicked, this, &QDialog::accept);
	fill();
	status->setText(summary());
	// Folders that moved before (another project): tried first, one check per file.
	if (!savedMoves().isEmpty())
		startSearch(QString(), {}, tr("Trying the folders found before..."));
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
	const int current = list->currentItem() ? list->indexOfTopLevelItem(list->currentItem()) : -1;
	list->clear();
	int firstMissing = -1;
	for (int i = 0; i < refs.size(); i++) {
		const MissingFiles::Ref &r = refs[i];
		const QString now = moved.value(MissingFiles::key(r.path));
		const QFileInfo info(r.path);
		auto *item = new QTreeWidgetItem(list, {info.fileName() + (r.folder ? QStringLiteral("  (folder)") : QString()),
							QDir::toNativeSeparators(info.absolutePath()),
							now.isEmpty() ? tr("Missing") : QDir::toNativeSeparators(now)});
		for (int c = 0; c < 3; c++)
			item->setForeground(c, now.isEmpty() ? MissingColour : FoundColour);
		if (now.isEmpty() && firstMissing < 0)
			firstMissing = i;
	}
	list->header()->resizeSection(0, 300);
	list->header()->resizeSection(1, 360);
	const int pick = current >= 0 && current < refs.size() && !moved.contains(MissingFiles::key(refs[current].path))
				 ? current
				 : firstMissing;
	if (pick >= 0)
		list->setCurrentItem(list->topLevelItem(pick));
	updateButtons();
}

void MissingFilesDialog::updateButtons()
{
	const int left = stillMissing();
	openButton->setText(left ? tr("Open without the %n missing", nullptr, left) : tr("Open"));
	openButton->setDefault(left == 0);
	locateButton->setDefault(left != 0 && !running);
	locateButton->setEnabled(left != 0 || running);
	QTreeWidgetItem *item = list->currentItem();
	const int row = item ? list->indexOfTopLevelItem(item) : -1;
	fileButton->setEnabled(!running && row >= 0 && row < refs.size() &&
			       !moved.contains(MissingFiles::key(refs[row].path)));
	openButton->setEnabled(!running);
}

QString MissingFilesDialog::summary() const
{
	const int left = stillMissing();
	if (!left)
		return tr("All %n file(s) found: click Open.", nullptr, int(refs.size()));
	return tr("Found %1 of %2 - %3 still missing (in red): Locate Folder again with another folder, or Locate "
		  "File for one.")
		.arg(refs.size() - left)
		.arg(refs.size())
		.arg(left);
}

void MissingFilesDialog::locateFolder()
{
	const QString start = lastFolder.isEmpty() ? QDir::homePath() : lastFolder;
	const QString root = QFileDialog::getExistingDirectory(this, tr("Folder where the files are now"), start);
	if (root.isEmpty())
		return;
	lastFolder = QFileInfo(root).absolutePath(); // next time: next to this one
	startSearch(root, {}, tr("Searching in %1 and its subfolders...").arg(QDir::toNativeSeparators(root)));
}

void MissingFilesDialog::locateFile(QTreeWidgetItem *item)
{
	const int row = item ? list->indexOfTopLevelItem(item) : -1;
	if (running || row < 0 || row >= refs.size() || moved.contains(MissingFiles::key(refs[row].path)))
		return;
	const MissingFiles::Ref &r = refs[row];
	const QString name = QFileInfo(r.path).fileName();
	const QString start = lastFolder.isEmpty() ? QDir::homePath() : lastFolder;
	const QString chosen = r.folder ? QFileDialog::getExistingDirectory(this, tr("Locate %1").arg(name), start)
					: QFileDialog::getOpenFileName(this, tr("Locate %1").arg(name), start,
								       tr("%1 (%1);;All (*)").arg(name));
	if (chosen.isEmpty())
		return;
	lastFolder = QFileInfo(chosen).absolutePath();
	// This one, and the same move tried for all the others.
	QHash<QString, QString> seed;
	seed.insert(MissingFiles::key(r.path), QDir::cleanPath(chosen));
	startSearch(QString(), seed, tr("Trying the same folder for the others..."));
}

void MissingFilesDialog::startSearch(const QString &root, const QHash<QString, QString> &seed, const QString &text)
{
	QList<MissingFiles::Ref> wanted;
	for (const MissingFiles::Ref &r : refs)
		if (!moved.contains(MissingFiles::key(r.path)))
			wanted.push_back(r);
	if (wanted.isEmpty())
		return;
	// The moves already learnt (this dialog and before) go with every search.
	QList<Move> moves;
	for (auto it = moved.begin(); it != moved.end(); ++it)
		for (const MissingFiles::Ref &r : refs)
			if (MissingFiles::key(r.path) == it.key())
				moves.push_back(moveOf(r.path, it.value()));
	for (auto it = seed.begin(); it != seed.end(); ++it)
		for (const MissingFiles::Ref &r : wanted)
			if (MissingFiles::key(r.path) == it.key())
				moves.push_front(moveOf(r.path, it.value()));
	moves += savedMoves();

	running = std::make_shared<Search>();
	searchingText = text;
	spinner->start();
	status->setText(text);
	locateButton->setText(tr("Stop"));
	updateButtons();
	progress->start();

	// Disk reads off the UI thread; the result comes back queued (the dialog may be gone by then).
	QPointer<MissingFilesDialog> self(this);
	std::shared_ptr<Search> search = running;
	std::thread([self, search, root, wanted, seed, moves] {
		QHash<QString, QString> found = seed;
		applyMoves(moves, wanted, &found); // quick: the folders that moved, one check per file
		if (!root.isEmpty()) {
			QList<MissingFiles::Ref> rest;
			for (const MissingFiles::Ref &r : wanted)
				if (!found.contains(MissingFiles::key(r.path)))
					rest.push_back(r);
			if (!rest.isEmpty()) {
				searchFolder(root, rest, nullptr, search->cancel, search->scanned, &found);
				// What the walk found shows more moved folders: tried for the rest.
				QList<Move> more;
				for (const MissingFiles::Ref &r : rest)
					if (found.contains(MissingFiles::key(r.path)))
						more.push_back(moveOf(r.path, found.value(MissingFiles::key(r.path))));
				applyMoves(more, wanted, &found);
			}
		}
		const bool cancelled = search->cancel;
		const qint64 scanned = search->scanned;
		QMetaObject::invokeMethod(
			qApp,
			[self, found, scanned, cancelled] {
				if (self)
					self->searchDone(found, scanned, cancelled);
			},
			Qt::QueuedConnection);
	}).detach();
}

void MissingFilesDialog::searchDone(const QHash<QString, QString> &found, qint64 scanned, bool cancelled)
{
	running.reset();
	progress->stop();
	spinner->stop();
	locateButton->setText(tr("Locate Folder..."));
	int added = 0;
	QList<Move> learnt;
	for (auto it = found.begin(); it != found.end(); ++it) {
		if (moved.contains(it.key()))
			continue;
		moved.insert(it.key(), it.value());
		added++;
		for (const MissingFiles::Ref &r : refs)
			if (MissingFiles::key(r.path) == it.key())
				learnt.push_back(moveOf(r.path, it.value()));
	}
	if (!learnt.isEmpty())
		saveMoves(learnt);
	fill();
	QString text = cancelled ? tr("Search stopped.") + QLatin1Char(' ') : QString();
	text += tr("%n more found", nullptr, added);
	if (scanned > 0)
		text += QLatin1Char(' ') + tr("(%1 items looked at)").arg(QLocale().toString(scanned));
	text += QStringLiteral(". ") + summary();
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
