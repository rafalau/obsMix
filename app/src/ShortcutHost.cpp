#include "ShortcutHost.hpp"

#include <QDialog>
#include <QObject>

namespace {
ShortcutHost *installed = nullptr;
}

ShortcutHost *ShortcutHost::current()
{
	return installed;
}

void ShortcutHost::setCurrent(ShortcutHost *host)
{
	installed = host;
}

bool ShortcutHost::isDialog(QWidget *window) const
{
	return qobject_cast<QDialog *>(window) != nullptr;
}

const ShortcutHost::InputInfo *ShortcutHost::findInput(const QVector<InputInfo> &all, const QString &key) const
{
	for (const InputInfo &in : all)
		if (!key.isEmpty() && in.key == key)
			return &in;
	return nullptr;
}

QString ShortcutHost::inputLabel(const QString &input) const
{
	if (input.isEmpty())
		return QString();
	if (input == QLatin1String("0"))
		return QObject::tr("Preview");
	if (input == QLatin1String("-1"))
		return QObject::tr("Output");
	const QVector<InputInfo> all = inputs();
	if (const InputInfo *in = findInput(all, input))
		return in->label;
	return QObject::tr("(input removed)");
}
