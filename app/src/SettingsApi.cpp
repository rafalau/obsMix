// Settings > Web Controller / API (docs/15): the control API on or off, its HTTP and TCP ports, and
// what it is doing now (listening, or the port is taken - e.g. another switcher on this computer).

#include "SettingsDialog.hpp"

#include "ApiFunctions.hpp"
#include "ApiServer.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QNetworkInterface>
#include <QSettings>
#include <QSpinBox>

QWidget *SettingsDialog::apiPage()
{
	auto *page = new FormPage;
	QSettings s;
	auto *enabled = new QCheckBox(tr("Enable the control API (other apps control obsMix over the network)"), page);
	enabled->setChecked(s.value(QStringLiteral("api/enabled"), true).toBool());
	page->addField(enabled);

	auto port = [page](int value) {
		auto *box = new QSpinBox(page);
		box->setRange(1, 65535);
		box->setValue(value);
		box->setMinimumWidth(120);
		return box;
	};
	auto *http = port(s.value(QStringLiteral("api/httpPort"), 8088).toInt());
	auto *tcp = port(s.value(QStringLiteral("api/tcpPort"), 8099).toInt());
	page->addRow(tr("HTTP port:"), http, true);
	page->addRow(tr("TCP port:"), tcp, true);

	ApiServer *api = ApiServer::instance();
	page->addRow(tr("Now:"), new QLabel(api ? api->status() : tr("off"), page));

	// Where other apps find it: http://<this computer>:<port>/api
	QStringList addresses{QStringLiteral("127.0.0.1")};
	for (const QHostAddress &a : QNetworkInterface::allAddresses())
		if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback() && !a.isLinkLocal())
			addresses << a.toString();
	QStringList urls;
	for (const QString &a : addresses)
		urls << QStringLiteral("http://%1:%2/api").arg(a).arg(http->value());
	auto *where = new QLabel(urls.join(QLatin1Char('\n')), page);
	where->setTextInteractionFlags(Qt::TextSelectableByMouse);
	page->addRow(tr("Address:"), where);
	connect(http, &QSpinBox::valueChanged, where, [where, addresses](int value) {
		QStringList list;
		for (const QString &a : addresses)
			list << QStringLiteral("http://%1:%2/api").arg(a).arg(value);
		where->setText(list.join(QLatin1Char('\n')));
	});
	// PowerPoint (docs/37): the page a phone on this network opens to change the slides.
	QStringList slideUrls;
	for (const QString &a : addresses.mid(1))
		slideUrls << QStringLiteral("http://%1:%2/slides").arg(a).arg(http->value());
	auto *slides = new QLabel(slideUrls.isEmpty() ? tr("(no network)") : slideUrls.join(QLatin1Char('\n')), page);
	slides->setTextInteractionFlags(Qt::TextSelectableByMouse);
	page->addRow(tr("Slides (phone):"), slides);
	page->addNote(tr("Other switchers use 8088 and 8099 too: with one open on this computer, pick other ports here "
			 "(and the same in the app that controls obsMix)."));
	auto *compatible = new QCheckBox(tr("Compatible with other controllers (state XML in the reference format)"), page);
	compatible->setChecked(ApiFunctions::compatibleXml());
	page->addField(compatible);
	page->addNote(tr("Turn it on for a controller or panel made for another switcher that does not read obsMix's "
			 "state (tally, inputs). obsMix's own Stream Deck plugins work either way."));

	applyChanges.push_back([enabled, http, tcp, compatible] {
		if (compatible->isChecked() != ApiFunctions::compatibleXml())
			ApiFunctions::setCompatibleXml(compatible->isChecked());
		QSettings settings;
		const bool changed = settings.value(QStringLiteral("api/enabled"), true).toBool() != enabled->isChecked() ||
				     settings.value(QStringLiteral("api/httpPort"), 8088).toInt() != http->value() ||
				     settings.value(QStringLiteral("api/tcpPort"), 8099).toInt() != tcp->value();
		if (!changed)
			return;
		settings.setValue(QStringLiteral("api/enabled"), enabled->isChecked());
		settings.setValue(QStringLiteral("api/httpPort"), http->value());
		settings.setValue(QStringLiteral("api/tcpPort"), tcp->value());
		if (ApiServer *server = ApiServer::instance())
			server->reconfigure(); // listens again on the new ports at once
	});
	return page;
}
