#pragma once

// The Shortcuts' host in the obsMix Controller (docs/44): the same Shortcuts as obsMix's (docs/27: keyboard, MIDI,
// Stream Deck keys), whose functions go to obsMix over the network. Inputs, tally and the function list come
// from what the Controller reads from obsMix.

#include "ShortcutHost.hpp"

class Connection;

class ControllerShortcutHost : public ShortcutHost {
public:
	explicit ControllerShortcutHost(Connection *connection) : connection(connection) {}

	QVector<InputInfo> inputs() const override;
	QList<QPair<QString, QStringList>> functionGroups() const override;
	ApiFunctions::Usage usage(const QString &function) const override;
	ApiFunctions::Result run(const QString &function, const QMap<QString, QString> &params) override;

private:
	Connection *connection;
};
