// --selftest: a List made from a folder follows it (docs/07). With the List on air and playing: a file copied into
// the folder comes in at the end and what plays goes on; a file still being written waits until it is whole; one
// taken out by hand stays out; one deleted from the folder leaves; with Sync off nothing comes in; the Wipe Deck
// shows the new one. OBSMIX_SELFTEST_ONLY=listsync runs only these.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "WipeDeckWindow.hpp"

#include <QDir>
#include <QFile>
#include <QPointer>

#include <memory>

namespace {

constexpr int Round = 8000; // two rounds of the folder (3 s each) and some

QStringList itemNames(const Input *list)
{
	QStringList names;
	if (list)
		for (const ListItem &item : list->list)
			names << QFileInfo(item.path).fileName();
	return names;
}

} // namespace

void SelfTest::addListSyncChecks()
{
	if (files.size() < 2)
		return;
	struct State {
		QString folder;
		Input *list = nullptr;
		QPointer<WipeDeckWindow> window;
		qint64 timeBefore = 0;
		std::unique_ptr<QFile> writing;
		QByteArray bytes;
		bool waitedWhileWriting = false;
	};
	auto st = std::make_shared<State>();
	add(0, [this, st] {
		st->folder = QDir::temp().filePath(QStringLiteral("obsmix-sync"));
		QDir(st->folder).removeRecursively();
		QDir().mkpath(st->folder);
		QStringList first;
		for (const QString &name : {QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}) {
			const QString to = QDir(st->folder).filePath(name);
			QFile::copy(files[first.size() % 2], to);
			first << to;
		}
		st->list = engine->addListInput(QStringLiteral("obsmix-sync"), first, false);
		engine->setListFolder(st->list, st->folder, true);
		st->window = new WipeDeckWindow(engine);
		st->window->showList(st->list);
	});
	add(1500, [this, st] {
		if (st->list)
			engine->cutDirect(st->list); // once its first item is open
	});
	add(2500, [this, st] {
		if (!st->list)
			return;
		st->timeBefore = obs_source_media_get_time(st->list->source);
		QFile::copy(files[0], QDir(st->folder).filePath(QStringLiteral("c.mp4")));
	});
	add(Round, [this, st] {
		const qint64 now = st->list ? obs_source_media_get_time(st->list->source) : 0;
		const bool playing = st->list && obs_source_media_get_state(st->list->source) == OBS_MEDIA_STATE_PLAYING;
		const QStringList names = itemNames(st->list);
		const int tiles = st->window ? st->window->tileCount() : -1;
		check(QStringLiteral("List da pasta: arquivo novo entra no fim, o que toca continua"),
		      names == QStringList{"a.mp4", "b.mp4", "c.mp4"} && st->list->listIndex == 0 && playing && now > st->timeBefore && tiles == 3,
		      QStringLiteral("items %1; on screen item %2, playing %3, %4 -> %5 ms; Wipe Deck shows %6")
			      .arg(names.join(QLatin1Char(',')))
			      .arg(st->list ? st->list->listIndex : -1)
			      .arg(playing)
			      .arg(st->timeBefore)
			      .arg(now)
			      .arg(tiles));
		// A copy still running: half of it written, the file still open for writing.
		QFile source(files[1]);
		if (source.open(QIODevice::ReadOnly))
			st->bytes = source.readAll();
		st->writing = std::make_unique<QFile>(QDir(st->folder).filePath(QStringLiteral("d.mp4")));
		if (st->writing->open(QIODevice::WriteOnly)) {
			st->writing->write(st->bytes.left(st->bytes.size() / 2));
			st->writing->flush();
		}
	});
	add(Round, [this, st] {
		st->waitedWhileWriting = !itemNames(st->list).contains(QStringLiteral("d.mp4"));
		st->writing->write(st->bytes.mid(st->bytes.size() / 2));
		st->writing->close();
	});
	add(Round, [this, st] {
		const bool came = itemNames(st->list).contains(QStringLiteral("d.mp4"));
		check(QStringLiteral("List da pasta: arquivo copiando so entra inteiro"), st->waitedWhileWriting && came,
		      QStringLiteral("left out while written %1, in once whole %2").arg(st->waitedWhileWriting).arg(came));
		// b taken out by hand; c deleted from the folder.
		std::vector<ListItem> items;
		for (const ListItem &item : st->list->list)
			if (QFileInfo(item.path).fileName() != QLatin1String("b.mp4"))
				items.push_back(item);
		engine->setListItems(st->list, items);
		QFile::remove(QDir(st->folder).filePath(QStringLiteral("c.mp4")));
	});
	add(Round, [this, st] {
		const QStringList names = itemNames(st->list);
		check(QStringLiteral("List da pasta: tirado a mao nao volta, apagado da pasta sai"),
		      names == QStringList{"a.mp4", "d.mp4"}, QStringLiteral("items %1").arg(names.join(QLatin1Char(','))));
		engine->setListSync(st->list, false);
		QFile::copy(files[0], QDir(st->folder).filePath(QStringLiteral("e.mp4")));
	});
	add(Round, [this, st] {
		const QStringList names = itemNames(st->list);
		const QJsonObject project = engine->projectJson();
		bool saved = false;
		for (const QJsonValue &v : project["inputs"].toArray())
			if (v.toObject()["name"].toString() == QLatin1String("obsmix-sync"))
				saved = v.toObject()["folder"].toString() == st->folder && !v.toObject()["sync"].toBool(true);
		check(QStringLiteral("List da pasta: com Sync desligado nada entra"), !names.contains(QStringLiteral("e.mp4")) && saved,
		      QStringLiteral("items %1; saved with its folder, sync off %2").arg(names.join(QLatin1Char(','))).arg(saved));
		delete st->window;
		if (st->list)
			engine->removeInput(st->list);
	});
	add(1500, [st] { QDir(st->folder).removeRecursively(); });
}
