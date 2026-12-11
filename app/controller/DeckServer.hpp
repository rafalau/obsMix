#pragma once

#include <QObject>

class Canvas;
class QTcpServer;

// What the Stream Deck plugin's "obsMix Controller" action talks to (docs/44): a small HTTP server.
//   GET /deck                         -> {"page": "...", "widgets": [{id, name, kind, tally, actions: [{id, name}]}]}
//   GET /deck?press=<id>&action=<a>   -> does it, then the same list
//   GET /deck?key=<k>&label=<l>       -> a key with no widget chosen: Find takes it, or the widget linked to it runs
//   (the list also has "keys": {key: widget id} and "finding")
//   GET /api/streamdeck                -> the plugin's "obsMix Shortcut" keys set to the Controller (docs/27)
// Requests are tiny and answered at once (no waiting), so it lives on the UI thread with the widgets.
class DeckServer : public QObject {
	Q_OBJECT

public:
	static constexpr quint16 DefaultPort = 8098;

	DeckServer(Canvas *canvas, QObject *parent);
	bool listening() const;
	quint16 port() const;
	void setPageName(const QString &name) { page = name; }

private:
	void accept();

	Canvas *canvas;
	QTcpServer *server;
	QString page;
};
