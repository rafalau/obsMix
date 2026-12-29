#include "PtzBridgeScan.hpp"

#include <QElapsedTimer>
#include <QFile>
#include <QNetworkInterface>
#include <QProcess>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QThread>
#include <QUdpSocket>
#include <QUrl>
#include <QUuid>

#include <memory>
#include <vector>

namespace {

const QByteArray Inquiry = QByteArray::fromHex("81090002ff");
const QByteArray SonyInquiry = QByteArray::fromHex("0110000500000001") + Inquiry; // VISCA over IP header

bool isViscaReply(const QByteArray &b)
{
	return b.size() >= 3 && uchar(b[0]) >= 0x90 && (uchar(b[0]) & 0x0F) == 0 && uchar(b.back()) == 0xFF;
}

QByteArray onvifProbe()
{
	return QStringLiteral(
		       "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
		       "<e:Envelope xmlns:e=\"http://www.w3.org/2003/05/soap-envelope\" "
		       "xmlns:w=\"http://schemas.xmlsoap.org/ws/2004/08/addressing\" "
		       "xmlns:d=\"http://schemas.xmlsoap.org/ws/2005/04/discovery\" "
		       "xmlns:dn=\"http://www.onvif.org/ver10/network/wsdl\">"
		       "<e:Header><w:MessageID>uuid:%1</w:MessageID>"
		       "<w:To>urn:schemas-xmlsoap-org:ws:2005:04:discovery</w:To>"
		       "<w:Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</w:Action>"
		       "</e:Header><e:Body><d:Probe><d:Types>dn:NetworkVideoTransmitter</d:Types></d:Probe></e:Body></e:Envelope>")
		.arg(QUuid::createUuid().toString(QUuid::WithoutBraces))
		.toUtf8();
}

QString onvifName(const QByteArray &reply)
{
	static const QRegularExpression scope(QStringLiteral("onvif://www\\.onvif\\.org/name/([^\\s<]+)"));
	return QUrl::fromPercentEncoding(scope.match(QString::fromUtf8(reply)).captured(1).toUtf8()).left(60);
}

bool isVirtual(const QString &name)
{
	static const QRegularExpression re(
		QStringLiteral("^(docker|br-|veth|virbr|vethernet|tailscale|tun|tap|wg|vmnet)|virtualbox|vmware"),
		QRegularExpression::CaseInsensitiveOption);
	return re.match(name).hasMatch();
}

// The sockets of one network while it is searched.
struct Probe {
	PtzBridgeScan::Network network;
	QUdpSocket plain, sony, onvif;
};

} // namespace

bool PtzBridgeScan::isZeroTier(const QString &name)
{
	return (name.startsWith(QLatin1String("zt")) && name.size() == 10) ||
	       name.contains(QLatin1String("zerotier"), Qt::CaseInsensitive);
}

bool PtzBridgeScan::isPrivate(const QHostAddress &address)
{
	return address.protocol() == QAbstractSocket::IPv4Protocol &&
	       (address.isInSubnet(QHostAddress(QStringLiteral("10.0.0.0")), 8) ||
		address.isInSubnet(QHostAddress(QStringLiteral("172.16.0.0")), 12) ||
		address.isInSubnet(QHostAddress(QStringLiteral("192.168.0.0")), 16));
}

bool PtzBridgeScan::onZeroTier(const QString &text)
{
	const QHostAddress address(text.trimmed());
	if (address.protocol() != QAbstractSocket::IPv4Protocol)
		return false;
	for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
		if (!i.flags().testFlag(QNetworkInterface::IsUp) || !isZeroTier(i.humanReadableName()))
			continue;
		for (const QNetworkAddressEntry &e : i.addressEntries())
			if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && address.isInSubnet(e.ip(), e.prefixLength()))
				return true;
	}
	return false;
}

QStringList PtzBridgeScan::zeroTierAddresses()
{
	QStringList out;
	for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
		if (!i.flags().testFlag(QNetworkInterface::IsUp) || !isZeroTier(i.humanReadableName()))
			continue;
		for (const QNetworkAddressEntry &e : i.addressEntries())
			if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.ip().isLinkLocal())
				out << e.ip().toString();
	}
	return out;
}

QVector<PtzBridgeScan::Network> PtzBridgeScan::localNetworks()
{
	QVector<Network> out;
	for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
		const QString name = i.humanReadableName();
		if (!i.flags().testFlag(QNetworkInterface::IsUp) || i.flags().testFlag(QNetworkInterface::IsLoopBack) ||
		    isZeroTier(name) || isVirtual(name))
			continue;
		for (const QNetworkAddressEntry &e : i.addressEntries()) {
			if (!isPrivate(e.ip()) || e.prefixLength() < 1 || e.prefixLength() > 30)
				continue;
			// Larger than a /22: only the 256 addresses around this computer.
			const int prefix = e.prefixLength() < 22 ? 24 : e.prefixLength();
			const quint32 mask = ~quint32(0) << (32 - prefix), base = e.ip().toIPv4Address() & mask;
			out.push_back({e.ip(), base + 1, (base | ~mask) - 1, i.index()});
		}
	}
	return out;
}

QHash<QString, QString> PtzBridgeScan::parseArp(const QString &text)
{
	static const QRegularExpression entry(
		QStringLiteral("(\\d+\\.\\d+\\.\\d+\\.\\d+)\\s.*?((?:[0-9a-fA-F]{2}[:-]){5}[0-9a-fA-F]{2})"));
	QHash<QString, QString> out;
	for (const QString &line : text.split(QLatin1Char('\n'))) {
		const auto m = entry.match(line);
		if (!m.hasMatch())
			continue;
		const QString mac = m.captured(2).toLower().replace(QLatin1Char('-'), QLatin1Char(':'));
		if (mac != QLatin1String("00:00:00:00:00:00"))
			out.insert(m.captured(1), mac);
	}
	return out;
}

QHash<QString, QString> PtzBridgeScan::arpTable()
{
#ifdef _WIN32
	QProcess arp;
	arp.start(QStringLiteral("arp"), {QStringLiteral("-a")});
	if (!arp.waitForFinished(3000))
		return {};
	return parseArp(QString::fromLocal8Bit(arp.readAllStandardOutput()));
#else
	QFile f(QStringLiteral("/proc/net/arp"));
	return f.open(QIODevice::ReadOnly) ? parseArp(QString::fromLatin1(f.readAll())) : QHash<QString, QString>();
#endif
}

QVector<PtzBridge::Found> PtzBridgeScan::run(const QVector<Network> &networks, const QSet<QString> &skip,
					     const std::atomic_bool &cancel)
{
	QHash<QString, PtzBridge::Found> found;
	auto note = [&](const QHostAddress &from, const QString &name, bool visca) {
		const QString address = QHostAddress(from.toIPv4Address()).toString();
		if (skip.contains(address))
			return;
		PtzBridge::Found &f = found[address];
		f.address = address;
		f.visca = f.visca || visca;
		if (!name.isEmpty())
			f.name = name;
	};

	std::vector<std::unique_ptr<Probe>> probes;
	for (const Network &n : networks) {
		auto p = std::make_unique<Probe>();
		p->network = n;
		p->plain.bind(n.local, 0);
		// Some Sony cameras answer to port 52381 whatever port asked.
		if (!p->sony.bind(n.local, 52381, QAbstractSocket::DontShareAddress))
			p->sony.bind(n.local, 0);
		p->onvif.bind(n.local, 0);
		if (n.interfaceIndex)
			p->onvif.setMulticastInterface(QNetworkInterface::interfaceFromIndex(n.interfaceIndex));
		probes.push_back(std::move(p));
	}
	auto read = [&] {
		QHostAddress from;
		quint16 port = 0;
		QByteArray data;
		auto each = [&](QUdpSocket &s, auto &&handle) {
			while (s.hasPendingDatagrams()) {
				data.resize(qMax<qint64>(0, s.pendingDatagramSize()));
				const qint64 size = s.readDatagram(data.data(), data.size(), &from, &port);
				if (size < 0)
					break;
				data.resize(size);
				handle();
			}
		};
		for (auto &p : probes) {
			each(p->plain, [&] {
				if (port == 1259 && isViscaReply(data))
					note(from, {}, true);
			});
			each(p->sony, [&] {
				if (port == 52381 && isViscaReply(data.mid(8)))
					note(from, {}, true);
			});
			each(p->onvif, [&] {
				if (data.contains("ProbeMatch"))
					note(from, onvifName(data), false);
			});
		}
	};

	const QByteArray probe = onvifProbe();
	for (int round = 0; round < 2; round++) { // UDP may lose one
		for (auto &p : probes) {
			p->onvif.writeDatagram(probe, QHostAddress(QStringLiteral("239.255.255.250")), 3702);
			int sent = 0;
			for (quint32 a = p->network.first; a <= p->network.last && !cancel; a++) {
				const QHostAddress to(a);
				if (to == p->network.local || skip.contains(to.toString()))
					continue;
				p->plain.writeDatagram(Inquiry, to, 1259);
				p->sony.writeDatagram(SonyInquiry, to, 52381);
				if (++sent % 16 == 0) {
					QThread::msleep(15);
					read();
				}
			}
		}
	}
	QElapsedTimer waited;
	waited.start();
	while (waited.elapsed() < 2000 && !cancel) {
		QThread::msleep(20);
		read();
	}

	// Cameras with VISCA only over TCP: asked one by one, but just the machines that exist (the search above
	// filled the system's ARP table).
	const QHash<QString, QString> macs = arpTable();
	for (auto it = macs.begin(); it != macs.end() && !cancel; ++it) {
		const quint32 a = QHostAddress(it.key()).toIPv4Address();
		bool here = false;
		for (const Network &n : networks)
			here = here || (a >= n.first && a <= n.last);
		if (!here || skip.contains(it.key()) || found.value(it.key()).visca)
			continue;
		QTcpSocket s;
		s.connectToHost(it.key(), 5678);
		if (!s.waitForConnected(300))
			continue;
		s.write(Inquiry);
		if (s.waitForReadyRead(700) && isViscaReply(s.readAll()))
			note(QHostAddress(a), {}, true);
		s.abort();
	}
	QVector<PtzBridge::Found> out;
	for (PtzBridge::Found f : found) {
		f.mac = macs.value(f.address);
		out.push_back(f);
	}
	return out;
}
