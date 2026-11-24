#include "Onvif.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QHostAddress>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <memory>

namespace {

constexpr int ProbeMs = 3000;

QString probeMessage()
{
	return QStringLiteral(
		       "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
		       "<e:Envelope xmlns:e=\"http://www.w3.org/2003/05/soap-envelope\" "
		       "xmlns:w=\"http://schemas.xmlsoap.org/ws/2004/08/addressing\" "
		       "xmlns:d=\"http://schemas.xmlsoap.org/ws/2005/04/discovery\" "
		       "xmlns:dn=\"http://www.onvif.org/ver10/network/wsdl\">"
		       "<e:Header><w:MessageID>uuid:%1</w:MessageID>"
		       "<w:To e:mustUnderstand=\"true\">urn:schemas-xmlsoap-org:ws:2005:04:discovery</w:To>"
		       "<w:Action e:mustUnderstand=\"true\">http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</w:Action>"
		       "</e:Header><e:Body><d:Probe><d:Types>dn:NetworkVideoTransmitter</d:Types></d:Probe></e:Body></e:Envelope>")
		.arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
}

QStringList matches(const QString &text, const QString &pattern)
{
	QStringList out;
	auto it = QRegularExpression(pattern, QRegularExpression::DotMatchesEverythingOption).globalMatch(text);
	while (it.hasNext())
		out << it.next().captured(1);
	return out;
}

QString first(const QString &text, const QString &pattern)
{
	const QStringList all = matches(text, pattern);
	return all.isEmpty() ? QString() : all.first();
}

// WS-Security UsernameToken (PasswordDigest = Base64(SHA1(nonce + created + password))).
QString securityHeader(const QString &user, const QString &password)
{
	if (user.isEmpty())
		return QString();
	QByteArray nonce(16, Qt::Uninitialized);
	for (char &c : nonce)
		c = char(QRandomGenerator::global()->generate() & 0xFF);
	const QByteArray created = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8();
	const QByteArray digest = QCryptographicHash::hash(nonce + created + password.toUtf8(), QCryptographicHash::Sha1).toBase64();
	return QStringLiteral(
		       "<s:Header><Security s:mustUnderstand=\"1\" "
		       "xmlns=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd\">"
		       "<UsernameToken><Username>%1</Username>"
		       "<Password Type=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest\">%2</Password>"
		       "<Nonce EncodingType=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-soap-message-security-1.0#Base64Binary\">%3</Nonce>"
		       "<Created xmlns=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd\">%4</Created>"
		       "</UsernameToken></Security></s:Header>")
		.arg(user.toHtmlEscaped(), QString::fromLatin1(digest), QString::fromLatin1(nonce.toBase64()), QString::fromLatin1(created));
}

// One search: the probe, then each camera's questions, chained; done once everything answered.
struct Search : std::enable_shared_from_this<Search> {
	QString user, password;
	QPointer<QObject> context;
	std::function<void(const QVector<Onvif::Camera> &)> done;
	QNetworkAccessManager *network = nullptr;
	QVector<QUdpSocket *> sockets;
	QMap<QString, QString> services; // address -> device service URL
	QVector<Onvif::Camera> cameras;
	int pending = 0;
	bool finished = false;

	void post(const QString &url, const QString &body, std::function<void(const QString &, bool)> then)
	{
		const QString envelope = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
							"<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\">%1<s:Body>%2</s:Body></s:Envelope>")
						 .arg(securityHeader(user, password), body);
		QNetworkRequest request{QUrl(url)};
		request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/soap+xml; charset=utf-8"));
		request.setTransferTimeout(3000);
		QNetworkReply *reply = network->post(request, envelope.toUtf8());
		pending++;
		auto self = shared_from_this();
		QObject::connect(reply, &QNetworkReply::finished, network, [self, reply, then] {
			const QString text = QString::fromUtf8(reply->readAll());
			const bool ok = reply->error() == QNetworkReply::NoError && !text.contains(QLatin1String("Fault>"));
			reply->deleteLater();
			then(text, ok);
			self->pending--;
			self->finishIfDone();
		});
	}

	void ask(const QString &address, const QString &service)
	{
		const int index = int(cameras.size());
		cameras.push_back({address, address, {}, {}});
		auto self = shared_from_this();
		post(service, QStringLiteral("<GetDeviceInformation xmlns=\"http://www.onvif.org/ver10/device/wsdl\"/>"),
		     [self, index](const QString &text, bool ok) {
			     const QString model = first(text, QStringLiteral("Model>([^<]+)<"));
			     if (ok && !model.isEmpty())
				     self->cameras[index].name = model.trimmed();
		     });
		post(service,
		     QStringLiteral("<GetCapabilities xmlns=\"http://www.onvif.org/ver10/device/wsdl\"><Category>Media</Category></GetCapabilities>"),
		     [self, index, service](const QString &text, bool ok) {
			     QString media = first(text, QStringLiteral("Media>.*?XAddr>([^<]+)<"));
			     if (!ok || media.isEmpty()) {
				     self->cameras[index].error = text.contains(QLatin1String("NotAuthorized")) || text.contains(QLatin1String("401"))
									  ? QObject::tr("needs a user and password")
									  : QObject::tr("no answer about its streams");
				     return;
			     }
			     self->askStreams(index, media);
		     });
	}

	void askStreams(int index, const QString &media)
	{
		auto self = shared_from_this();
		post(media, QStringLiteral("<GetProfiles xmlns=\"http://www.onvif.org/ver10/media/wsdl\"/>"), [self, index, media](const QString &text, bool ok) {
			if (!ok) {
				self->cameras[index].error = QObject::tr("needs a user and password");
				return;
			}
			const QStringList tokens = matches(text, QStringLiteral("Profiles[^>]*token=\"([^\"]+)\""));
			const QStringList names = matches(text, QStringLiteral("Profiles[^>]*>\\s*<[^>]*Name>([^<]+)<"));
			for (int i = 0; i < tokens.size(); i++) {
				const QString token = tokens[i], name = i < names.size() ? names[i] : token;
				self->post(media,
					   QStringLiteral("<GetStreamUri xmlns=\"http://www.onvif.org/ver10/media/wsdl\"><StreamSetup>"
							  "<Stream xmlns=\"http://www.onvif.org/ver10/schema\">RTP-Unicast</Stream>"
							  "<Transport xmlns=\"http://www.onvif.org/ver10/schema\"><Protocol>RTSP</Protocol></Transport>"
							  "</StreamSetup><ProfileToken>%1</ProfileToken></GetStreamUri>")
						   .arg(token.toHtmlEscaped()),
					   [self, index, name](const QString &reply, bool fine) {
						   const QString uri = first(reply, QStringLiteral("Uri>([^<]+)<"));
						   if (fine && uri.startsWith(QLatin1String("rtsp")))
							   self->cameras[index].streams.push_back({name, QString(uri).replace(QLatin1String("&amp;"), QLatin1String("&"))});
					   });
			}
		});
	}

	void finishIfDone()
	{
		if (finished || pending > 0 || !sockets.isEmpty())
			return;
		finished = true;
		// Main streams first (the best quality), cameras by name.
		std::sort(cameras.begin(), cameras.end(), [](const Onvif::Camera &a, const Onvif::Camera &b) { return a.name < b.name; });
		for (Onvif::Camera &c : cameras)
			std::sort(c.streams.begin(), c.streams.end(), [](const Onvif::Camera::Stream &a, const Onvif::Camera::Stream &b) {
				return a.profile.contains(QLatin1String("Main"), Qt::CaseInsensitive) && !b.profile.contains(QLatin1String("Main"), Qt::CaseInsensitive);
			});
		if (context && done)
			done(cameras);
		network->deleteLater();
	}
};

} // namespace

void Onvif::discover(const QString &user, const QString &password, QObject *context,
		     std::function<void(const QVector<Camera> &)> done)
{
	auto search = std::make_shared<Search>();
	search->user = user;
	search->password = password;
	search->context = context;
	search->done = std::move(done);
	search->network = new QNetworkAccessManager(context);
	const QByteArray probe = probeMessage().toUtf8();
	// The probe goes out on every IPv4 interface that is up (cameras on any of the networks).
	for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
		if (!(iface.flags() & QNetworkInterface::IsUp) || (iface.flags() & QNetworkInterface::IsLoopBack) ||
		    !(iface.flags() & QNetworkInterface::CanMulticast))
			continue;
		for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
			if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol)
				continue;
			auto *socket = new QUdpSocket(search->network);
			if (!socket->bind(entry.ip(), 0)) {
				socket->deleteLater();
				continue;
			}
			socket->setMulticastInterface(iface);
			socket->setSocketOption(QAbstractSocket::MulticastTtlOption, 2);
			socket->writeDatagram(probe, QHostAddress(QStringLiteral("239.255.255.250")), 3702);
			QObject::connect(socket, &QUdpSocket::readyRead, search->network, [search, socket] {
				while (socket->hasPendingDatagrams()) {
					QByteArray data(int(socket->pendingDatagramSize()), Qt::Uninitialized);
					QHostAddress from;
					socket->readDatagram(data.data(), data.size(), &from);
					const QString text = QString::fromUtf8(data);
					const QString xaddr = first(text, QStringLiteral("XAddrs>([^<]+)<")).split(QLatin1Char(' ')).value(0);
					const QString address = QHostAddress(from.toIPv4Address()).toString();
					if (!xaddr.isEmpty() && !search->services.contains(address))
						search->services.insert(address, xaddr);
				}
			});
			search->sockets.push_back(socket);
		}
	}
	// After the probe window: ask each camera that answered.
	QTimer::singleShot(ProbeMs, search->network, [search] {
		for (QUdpSocket *s : search->sockets)
			s->deleteLater();
		search->sockets.clear();
		for (auto it = search->services.begin(); it != search->services.end(); ++it)
			search->ask(it.key(), it.value());
		search->finishIfDone();
	});
}
