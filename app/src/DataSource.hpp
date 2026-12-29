#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <memory>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// "Data Sources" (docs/14): tables read from a JSON / Excel / CSV file or web address,
// refreshed every N ms, with a selected row (Next / Previous / Auto Next / Loop) that feeds the
// title fields bound to it. Reading and parsing never run on the UI thread: web addresses go
// through Qt's asynchronous network access and are parsed on a worker thread; files are read and
// parsed on a worker thread.

struct DataTable {
	QStringList columns;
	QVector<QStringList> rows;
	bool operator==(const DataTable &o) const { return columns == o.columns && rows == o.rows; }
	bool operator!=(const DataTable &o) const { return !(*this == o); }
	QString value(int row, int column) const;
};

namespace DataParse {
// Each returns false with a message when the data cannot be read.
bool json(const QByteArray &data, DataTable *out, QString *error);
bool csv(const QByteArray &data, bool firstRowHeaders, DataTable *out, QString *error);
// Excel 2007+ (.xlsx): the sheet names, and the table of one sheet (empty = the first).
// XML: every element the XPath selects is a row; its attributes and child elements are columns
// Supported XPath: /a/b, //b, *, [@attr='value'], [@attr], [n]. Empty = the root's children.
bool xml(const QByteArray &data, const QString &xpath, DataTable *out, QString *error);
bool xlsx(const QByteArray &data, const QString &sheet, bool firstRowHeaders, DataTable *out,
	  QStringList *sheets, QString *error);
} // namespace DataParse

class DataSource : public QObject {
	Q_OBJECT

public:
	enum class Type { Json, Excel, Xml }; // Excel covers .xlsx and .csv

	struct Settings {
		Type type = Type::Json;
		QString name;
		QString location; // http(s) address or file path
		bool firstRowHeaders = true; // Excel/CSV
		QString table;               // Excel: sheet name (empty = first)
		QString xpath;               // XML: which elements are the rows
		int refreshMs = 1000;        // "Update data every"
		bool paused = false;
		bool autoNext = false;
		int autoNextSeconds = 5;
		bool loop = true;
	};

	DataSource(const QString &id, const Settings &settings, QNetworkAccessManager *network, QObject *parent);
	~DataSource() override;

	QString id() const { return sourceId; }
	const Settings &settings() const { return config; }
	void setSettings(const Settings &settings); // re-reads the data when the location changes
	QString typeName() const;

	const DataTable &table() const { return data; }
	QStringList tables() const { return sheetNames.isEmpty() ? QStringList{typeName()} : sheetNames; }
	int selectedRow() const { return selected; }
	QString error() const { return lastError; }

	void selectRow(int row);
	void next();
	void previous();
	void setAutoNext(bool on);
	void setAutoNextSeconds(int seconds);
	void setLoop(bool on);
	void setPaused(bool paused);
	void setRefreshMs(int ms);
	void refresh(); // read now
	bool acceptPublished(const QString &url, const QByteArray &json); // a plugin's JSON (Plugins.cpp)

	QJsonObject toJson() const;
	static bool fromJson(const QJsonObject &o, QString *id, Settings *settings, int *row);

signals:
	void dataChanged();     // new rows / columns
	void selectionChanged(); // another row selected
	void statusChanged();   // error / paused / timers changed

private:
	void startRead();
	void finishRead(DataTable table, QStringList sheets, QString error, bool unchanged);
	void restartTimers();

	QString sourceId;
	Settings config;
	QNetworkAccessManager *network;
	QTimer *refreshTimer;
	QTimer *autoNextTimer;
	DataTable data;
	QStringList sheetNames;
	int selected = 0;
	QString lastError;
	bool reading = false;
	QPointer<QNetworkReply> reply;
	// Size and time of the file last read (0 = read it again); written by the reader thread.
	std::shared_ptr<std::atomic<quint64>> fileStamp = std::make_shared<std::atomic<quint64>>(0);
};

class DataSources : public QObject {
	Q_OBJECT

public:
	explicit DataSources(QObject *parent = nullptr);

	const std::vector<DataSource *> &all() const { return list; }
	DataSource *find(const QString &id) const;
	DataSource *add(const DataSource::Settings &settings, const QString &id = {}, int row = 0);
	void remove(DataSource *source);
	void clear();

	QJsonArray toJson() const;
	void load(const QJsonArray &array); // replaces the current sources

signals:
	void listChanged();                   // added / removed / renamed
	void sourceChanged(DataSource *source); // its data or selected row changed

private:
	QNetworkAccessManager *network;
	std::vector<DataSource *> list;
};
