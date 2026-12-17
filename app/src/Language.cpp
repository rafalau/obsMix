#include "Language.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTranslator>

namespace {

// The obsMix and the Controller keep the choice in obsMix's own settings.
QSettings settings()
{
	return QSettings(QStringLiteral("obsMix"), QStringLiteral("obsMix"));
}

class JsonTranslator : public QTranslator {
public:
	explicit JsonTranslator(QHash<QString, QString> texts, QObject *parent) : QTranslator(parent), texts(std::move(texts)) {}

	QString translate(const char *, const char *source, const char *, int) const override
	{
		return source ? texts.value(QString::fromUtf8(source)) : QString();
	}
	bool isEmpty() const override { return texts.isEmpty(); }

private:
	const QHash<QString, QString> texts;
};

} // namespace

namespace Language {

QVector<Option> available()
{
	return {{QStringLiteral("en"), QStringLiteral("English")}, {QStringLiteral("pt-BR"), QStringLiteral("Português (Brasil)")}};
}

QString chosen()
{
	const QString code = settings().value(QStringLiteral("language")).toString();
	for (const Option &o : available())
		if (o.code == code)
			return code;
	return QStringLiteral("en");
}

void choose(const QString &code)
{
	settings().setValue(QStringLiteral("language"), code);
}

void install(QCoreApplication *app)
{
	const QString code = chosen();
	if (code == QLatin1String("en"))
		return;
	// A resource built into the program: memory, not the disk.
	QFile file(QStringLiteral(":/obsmix/i18n/%1.json").arg(code));
	if (!file.open(QIODevice::ReadOnly))
		return;
	const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
	QHash<QString, QString> texts;
	texts.reserve(json.size());
	for (auto it = json.begin(); it != json.end(); ++it)
		if (!it.value().toString().isEmpty())
			texts.insert(it.key(), it.value().toString());
	QCoreApplication::installTranslator(new JsonTranslator(std::move(texts), app));
}

} // namespace Language
