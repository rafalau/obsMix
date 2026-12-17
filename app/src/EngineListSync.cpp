// Folder sync of a List (docs/07): a List made from a folder (dropped, or Add Folder in Add Input) keeps reading it.
// A file that arrives goes to the end of the List once it is whole: its size and time unchanged since the last
// round, not open for writing by another program (a copy still running), and readable to its end (its length is
// known). A file deleted from the folder leaves the List, unless it is on screen now. Files taken out of the List
// by hand stay out. The folder is read on a worker thread every few seconds (a network folder too); the List
// changes on the interface thread, and only by adding at the end, so the item on screen goes on as it was.
#include "Engine.hpp"

#include "MediaProbe.hpp"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QTimer>

#include <algorithm>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

constexpr int RoundMs = 3000;

// Another program still writing it (a copy in progress) keeps it open for writing.
bool beingWritten(const QString &path)
{
#ifdef _WIN32
	const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()), GENERIC_READ,
				     FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return GetLastError() == ERROR_SHARING_VIOLATION;
	CloseHandle(h);
	return false;
#else
	Q_UNUSED(path);
	return false; // the size and time that stop changing tell it
#endif
}

bool sameFolder(const QString &a, const QString &b)
{
#ifdef _WIN32
	return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
#else
	return QDir::cleanPath(a) == QDir::cleanPath(b);
#endif
}

} // namespace

void Engine::setListFolder(Input *input, const QString &folder, bool sync)
{
	if (!input || input->type != InputType::List)
		return;
	input->listFolder = QDir::cleanPath(folder);
	input->listSyncSeen.clear();
	input->listSyncPending.clear();
	for (const ListItem &item : input->list)
		if (sameFolder(QFileInfo(item.path).absolutePath(), input->listFolder))
			input->listSyncSeen.insert(QFileInfo(item.path).fileName());
	setListSync(input, sync);
	emit stateChanged();
}

void Engine::setListSync(Input *input, bool on)
{
	if (!input || input->type != InputType::List || input->listFolder.isEmpty())
		return;
	input->listSync = on;
	if (on && !listSyncTimer) {
		listSyncTimer = new QTimer(this);
		connect(listSyncTimer, &QTimer::timeout, this, &Engine::syncListFolders);
	}
	if (on && !listSyncTimer->isActive())
		listSyncTimer->start(RoundMs);
	emit listChanged(input);
	emit stateChanged();
	if (on)
		scanListFolderNow(input);
}

void Engine::syncListFolders()
{
	bool any = false;
	for (const auto &in : inputList)
		if (in->type == InputType::List && in->listSync && !in->listFolder.isEmpty()) {
			any = true;
			scanListFolderNow(in.get());
		}
	if (!any && listSyncTimer)
		listSyncTimer->stop();
}

void Engine::scanListFolderNow(Input *input)
{
	if (!input || !input->listSync || input->listFolder.isEmpty() || input->listSyncScanning)
		return;
	input->listSyncScanning = true;
	QStringList known; // file names already in the List or taken before
	for (const QString &name : input->listSyncSeen)
		known << name;
	for (const ListItem &item : input->list)
		if (sameFolder(QFileInfo(item.path).absolutePath(), input->listFolder))
			known << QFileInfo(item.path).fileName(); // also added by hand
	std::thread([alive = engineAlive, engine = this, id = input->id, folder = input->listFolder, known,
		     before = input->listSyncPending] {
		const QDir dir(folder);
		const bool reached = dir.exists();
		QStringList present, ready;
		QList<qint64> durations;
		QHash<QString, QPair<qint64, qint64>> pending;
		if (reached) {
			for (const QFileInfo &info : dir.entryInfoList(QDir::Files)) {
				if (!Engine::isListFile(info.fileName()))
					continue;
				const QString name = info.fileName();
				present << name;
				if (known.contains(name))
					continue;
				const QPair<qint64, qint64> now{info.size(), info.lastModified().toMSecsSinceEpoch()};
				const auto last = before.constFind(name);
				const bool steady = last != before.constEnd() && *last == now && now.first > 0;
				if (steady && !beingWritten(info.absoluteFilePath())) {
					// A video or sound must be readable to its end (its length known); a picture is whole now.
					const qint64 length = Engine::isImageFile(name) ? 0 : MediaProbe::durationMs(info.absoluteFilePath());
					if (length >= 0 && (length > 0 || Engine::isImageFile(name))) {
						ready << name;
						durations << length;
						continue;
					}
				}
				pending.insert(name, now);
			}
		}
		if (!alive->load())
			return;
		QMetaObject::invokeMethod(
			engine,
			[engine, id, reached, present, ready, durations, pending] {
				engine->applyListScan(id, reached, present, ready, durations, pending);
			},
			Qt::QueuedConnection);
	}).detach();
}

void Engine::applyListScan(int inputId, bool reached, const QStringList &present, const QStringList &ready,
			   const QList<qint64> &durations, const QHash<QString, QPair<qint64, qint64>> &pending)
{
	Input *input = findInput(inputId);
	if (!input)
		return;
	input->listSyncScanning = false;
	if (!input->listSync || !reached)
		return; // turned off meanwhile, or the folder out of reach (a network drive): nothing changes
	input->listSyncPending = pending;

	// Deleted from the folder: out of the List (the one on screen stays until it is not), and may come back.
	const QString current = input->listIndex >= 0 && input->listIndex < int(input->list.size())
					? input->list[size_t(input->listIndex)].path
					: QString();
	bool removed = false;
	std::vector<ListItem> kept;
	for (const ListItem &item : input->list) {
		const QFileInfo info(item.path);
		const bool gone = sameFolder(info.absolutePath(), input->listFolder) && !present.contains(info.fileName());
		if (gone && item.path != current && input->listWaitIndex < 0) {
			removed = true;
			continue;
		}
		kept.push_back(item);
	}
	for (auto it = input->listSyncSeen.begin(); it != input->listSyncSeen.end();)
		it = present.contains(*it) ? std::next(it) : input->listSyncSeen.erase(it);

	// Arrived: at the end, by name.
	std::vector<std::pair<QString, qint64>> arrived;
	for (int i = 0; i < ready.size(); i++)
		arrived.emplace_back(ready[i], durations.value(i, -1));
	QCollator order;
	order.setNumericMode(true);
	order.setCaseSensitivity(Qt::CaseInsensitive);
	std::sort(arrived.begin(), arrived.end(), [&order](const auto &a, const auto &b) { return order.compare(a.first, b.first) < 0; });
	for (const auto &[name, length] : arrived) {
		input->listSyncSeen.insert(name);
		const QString path = QDir(input->listFolder).absoluteFilePath(name);
		if (std::any_of(kept.begin(), kept.end(), [&path](const ListItem &i) { return i.path == path; }))
			continue; // put in by hand meanwhile
		ListItem item;
		item.path = path;
		item.title = name;
		item.durationMs = length > 0 ? length : -1;
		kept.push_back(item);
	}
	if (!removed && kept.size() == input->list.size())
		return;
	blog(LOG_INFO, "[obsMix] List '%s' follows its folder: %d new, %s", input->name.toUtf8().constData(), int(arrived.size()),
	     removed ? "some deleted" : "none deleted");

	const bool hadItems = std::any_of(input->list.begin(), input->list.end(), [](const ListItem &i) { return i.enabled; });
	if (removed || !hadItems) {
		setListItems(input, std::move(kept)); // keeps the item on screen
		return;
	}
	// Only added at the end: nothing on screen changes; the player opens the new next one ahead if it changed.
	input->list = std::move(kept);
	if (input->listIndex >= 0 && input->listIndex < int(input->list.size()) && !input->listShowsImage) {
		const int next = nextEnabledItem(input, input->listIndex, 1);
		const QString wanted = next >= 0 && next != input->listIndex && !isImageFile(input->list[size_t(next)].path)
					       ? input->list[size_t(next)].path
					       : QString();
		if (wanted != input->listPreparedNext) {
			OBSDataAutoRelease media = obs_source_get_settings(input->source);
			setNextListFile(input, media, input->listIndex);
			obs_source_update(input->source, media);
		}
	}
	emit listChanged(input);
	emit stateChanged();
	probeListDurations(input);
}
