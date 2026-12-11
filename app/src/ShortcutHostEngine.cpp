#include "ShortcutHostEngine.hpp"

#include "AppWindow.hpp"
#include "Engine.hpp"
#include "Scripts.hpp"
#include "TitleDesigner.hpp"

EngineShortcutHost::EngineShortcutHost(Engine *engine) : engine(engine) {}

EngineShortcutHost::~EngineShortcutHost() = default;

QVector<ShortcutHost::InputInfo> EngineShortcutHost::inputs() const
{
	QVector<InputInfo> all;
	for (const auto &in : engine->inputs()) {
		bool live = engine->program() == in.get();
		for (int i = 0; i < Engine::OverlayCount && !live; i++)
			live = engine->overlay(i) == in.get();
		const int tally = live ? 2 : engine->preview() == in.get() ? 1 : 0;
		all.push_back({in->key, QStringLiteral("%1 · %2").arg(engine->numberText(in.get())).arg(in->name), in->name, tally});
	}
	return all;
}

QList<QPair<QString, QStringList>> EngineShortcutHost::functionGroups() const
{
	return ApiFunctions::functionGroups();
}

ApiFunctions::Usage EngineShortcutHost::usage(const QString &function) const
{
	return ApiFunctions::usage(function);
}

QStringList EngineShortcutHost::scriptNames() const
{
	return Scripts::instance() ? Scripts::instance()->names() : QStringList();
}

ApiFunctions::Result EngineShortcutHost::run(const QString &function, const QMap<QString, QString> &params)
{
	return ApiFunctions::run(engine, function, params);
}

bool EngineShortcutHost::keysBlockedIn(QWidget *window) const
{
	return qobject_cast<TitleDesigner *>(window) != nullptr;
}

bool EngineShortcutHost::isDialog(QWidget *window) const
{
	return AppWindow::isDialog(window);
}

void EngineShortcutHost::setDeckPicturesWanted(const QVector<QPair<QString, int>> &keyAndTally)
{
	QVector<DeckPictures::Wanted> wanted;
	for (const auto &[key, tally] : keyAndTally)
		for (const auto &in : engine->inputs())
			if (in->key == key)
				wanted.push_back({key, OBSGetWeakRef(in->sceneSource()),
						  tally == 2 ? DeckPictures::Program : tally == 1 ? DeckPictures::Preview : DeckPictures::Idle});
	pictures->setWanted(wanted);
}

QByteArray EngineShortcutHost::deckPicture(const QString &inputKey, quint64 *serial) const
{
	return pictures->picture(inputKey, serial);
}
