#include "ShortcutHostController.hpp"

#include "Connection.hpp"

QVector<ShortcutHost::InputInfo> ControllerShortcutHost::inputs() const
{
	QVector<InputInfo> all;
	const ControllerState &state = connection->state();
	for (const ControllerInput &in : state.inputs)
		if (!in.hidden)
			all.push_back({in.key, QStringLiteral("%1 · %2").arg(in.number, in.title), in.title, state.tally(&in)});
	return all;
}

QList<QPair<QString, QStringList>> ControllerShortcutHost::functionGroups() const
{
	QList<QPair<QString, QStringList>> groups;
	for (const ApiFunction &f : connection->functions()) {
		if (groups.isEmpty() || groups.last().first != f.group)
			groups.append({f.group, {}});
		groups.last().second << f.name;
	}
	return groups;
}

ApiFunctions::Usage ControllerShortcutHost::usage(const QString &function) const
{
	ApiFunctions::Usage u;
	const ApiFunction *f = connection->function(function);
	if (!f) {
		u.input = ApiFunctions::Usage::InputUse::Optional;
		return u;
	}
	u.input = f->input == QLatin1String("none")       ? ApiFunctions::Usage::InputUse::None
		  : f->input == QLatin1String("optional") ? ApiFunctions::Usage::InputUse::Optional
							  : ApiFunctions::Usage::InputUse::Required;
	u.value = f->value;
	u.text = f->text;
	return u;
}

ApiFunctions::Result ControllerShortcutHost::run(const QString &function, const QMap<QString, QString> &params)
{
	if (!connection->connected())
		return {false, QObject::tr("obsMix is not connected (%1:%2)").arg(connection->host()).arg(connection->port())};
	connection->send(function, params);
	return {true, QObject::tr("Sent to obsMix")};
}
