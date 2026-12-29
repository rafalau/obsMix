#pragma once

#include "PtzBridge.hpp"

#include <QHostAddress>

#include <atomic>

class QNetworkInterface;

// Finding the PTZ cameras of the local networks (docs/49). Blocks for some seconds: worker thread only.
namespace PtzBridgeScan {

struct Network {
	QHostAddress local;
	quint32 first = 0, last = 0; // addresses to ask
	int interfaceIndex = 0;      // for the ONVIF multicast
};

bool isZeroTier(const QString &interfaceName);
QStringList zeroTierAddresses();
// An address on one of this computer's ZeroTier networks (SRT over ZeroTier holds well at 800 ms).
bool onZeroTier(const QString &address);
constexpr int ZeroTierLatencyMs = 800;
bool isPrivate(const QHostAddress &address);
QVector<Network> localNetworks(); // not ZeroTier's, nor virtual ones
QHash<QString, QString> arpTable(); // address -> MAC
QHash<QString, QString> parseArp(const QString &text);

// VISCA version inquiry (reads only, moves nothing) to every address, and an ONVIF probe.
// `skip`: cameras in use now, left alone.
QVector<PtzBridge::Found> run(const QVector<Network> &networks, const QSet<QString> &skip, const std::atomic_bool &cancel);

} // namespace PtzBridgeScan
