#pragma once

// The Shortcuts' host in obsMix (docs/27): its inputs and tally from the Engine, functions run by the API on
// the spot, the Title Designer keeps its keys, and Stream Deck keys can show an input's live picture.

#include "DeckPictures.hpp"
#include "ShortcutHost.hpp"

#include <memory>

class Engine;

class EngineShortcutHost : public ShortcutHost {
public:
	explicit EngineShortcutHost(Engine *engine);
	~EngineShortcutHost() override;

	QVector<InputInfo> inputs() const override;
	QList<QPair<QString, QStringList>> functionGroups() const override;
	ApiFunctions::Usage usage(const QString &function) const override;
	QStringList scriptNames() const override;
	ApiFunctions::Result run(const QString &function, const QMap<QString, QString> &params) override;
	bool keysBlockedIn(QWidget *window) const override;
	bool isDialog(QWidget *window) const override;
	bool hasDeckPictures() const override { return true; }
	void setDeckPicturesWanted(const QVector<QPair<QString, int>> &keyAndTally) override;
	QByteArray deckPicture(const QString &inputKey, quint64 *serial) const override;

private:
	Engine *engine;
	std::unique_ptr<DeckPictures> pictures = std::make_unique<DeckPictures>();
};
