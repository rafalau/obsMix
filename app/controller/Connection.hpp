#pragma once

#include "State.hpp"

#include <QMap>
#include <QObject>
#include <QString>
#include <QVector>

class QNetworkAccessManager;
class QTimer;

// One function of obsMix's API as GET /api/functions describes it.
struct ApiFunction {
	QString name, group;
	QString input; // "none", "optional", "required"
	QString value; // what goes in Value; empty = nothing
	QString text;  // what it does
};

// Talks to obsMix's HTTP API (docs/15): reads the state 4 times a second and sends functions. All of
// it asynchronous (QNetworkAccessManager): nothing waits on the network on the UI thread.
class Connection : public QObject {
	Q_OBJECT

public:
	explicit Connection(QObject *parent = nullptr);

	void setAddress(const QString &host, int port);
	QString host() const { return hostName; }
	int port() const { return portNumber; }
	// obsMix's Hidden Inputs are always read (H1, H2...); the input lists show them only with this on
	// (Connection window), or when one is already chosen.
	bool showHidden() const { return hiddenShown; }
	void setShowHidden(bool on);
	bool connected() const { return online; }
	const ControllerState &state() const { return current; }
	const QVector<ApiFunction> &functions() const { return functionList; }
	const ApiFunction *function(const QString &name) const;

	// Function=<name>&Input=...&Value=...; empty parameters are left out.
	void send(const QString &function, const QMap<QString, QString> &params = {});

signals:
	void stateChanged();
	void connectedChanged(bool connected);
	void functionsChanged();

private:
	void poll();
	void fetchFunctions();
	void setOnline(bool on);

	QNetworkAccessManager *net;
	QTimer *timer;
	QString hostName = QStringLiteral("127.0.0.1");
	int portNumber = 8088;
	bool hiddenShown = false;
	bool online = false;
	bool polling = false;
	int failures = 0;
	ControllerState current;
	QByteArray lastXml;
	QVector<ApiFunction> functionList;
};
