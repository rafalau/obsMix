// Cattle auction plugin (docs/48): auctions and lots, and the operation panel that sends lot, weight, @, bid,
// R$/kg and R$/@ to a title of obsMix.

#include "GadoPanel.hpp"
#include "PluginApi.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTranslator>

namespace {

// Its own texts in Portuguese when obsMix is in Portuguese (i18n/pt-BR.json: English -> Portuguese).
class Translator : public QTranslator {
public:
	bool load()
	{
		QFile f(QStringLiteral(":/obsmix-gado/i18n/pt-BR.json"));
		if (!f.open(QIODevice::ReadOnly))
			return false;
		const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
		for (auto it = o.begin(); it != o.end(); ++it)
			texts.insert(it.key(), it.value().toString());
		return !texts.isEmpty();
	}
	QString translate(const char *, const char *source, const char *, int) const override
	{
		return texts.value(QString::fromUtf8(source));
	}
	bool isEmpty() const override { return texts.isEmpty(); }

private:
	QHash<QString, QString> texts;
};

} // namespace

class GadoPlugin : public QObject, public obsmix::Plugin {
	Q_OBJECT
	Q_PLUGIN_METADATA(IID OBSMIX_PLUGIN_IID)
	Q_INTERFACES(obsmix::Plugin)

public:
	QString name() const override { return tr("Cattle auction"); }
	QString version() const override { return QStringLiteral("1.0"); }

	void start(obsmix::Host *host) override
	{
		if (host->language() == QLatin1String("pt-BR")) {
			auto *t = new Translator;
			if (t->load())
				QCoreApplication::installTranslator(t);
			else
				delete t;
		}
		panel = new GadoPanel(host);
		host->addPanel(tr("Auction"), panel);
		QPointer<GadoPanel> p(panel);
		host->setActions(
			GadoPanel::actions(),
			[p](const QString &id, int number) {
				if (p)
					p->runAction(id, number);
			},
			[p](const QString &id, int number) { return p ? p->keyFace(id, number) : obsmix::KeyFace{}; });
	}

	bool hasSettings() const override { return true; }
	void showSettings(QWidget *parent) override
	{
		if (panel)
			panel->showSettings(parent);
	}

	void stop() override
	{
		if (panel)
			panel->saveNow();
	}

private:
	GadoPanel *panel = nullptr;
};

#include "GadoPlugin.moc"
