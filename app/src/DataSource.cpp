#include "DataSource.hpp"

#include "ApiServer.hpp"

#include <QApplication>
#include <QSettings>
#include <QBuffer>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStringDecoder>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QXmlStreamReader>
#include <QtCore/private/qzipreader_p.h>

#include <algorithm>
#include <thread>

QString DataTable::value(int row, int column) const
{
	if (row < 0 || row >= rows.size() || column < 0)
		return {};
	const QStringList &r = rows[row];
	return column < r.size() ? r[column] : QString();
}

// ---------------------------------------------------------------------------
// Parsing

namespace {

QString text(const QJsonValue &v)
{
	switch (v.type()) {
	case QJsonValue::String:
		return v.toString();
	case QJsonValue::Double: {
		const double d = v.toDouble();
		return d == double(qint64(d)) ? QString::number(qint64(d)) : QString::number(d, 'g', 15);
	}
	case QJsonValue::Bool:
		return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
	case QJsonValue::Array:
		return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
	case QJsonValue::Object:
		return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
	default:
		return {};
	}
}

QString decodeText(QByteArray data)
{
	if (data.startsWith("\xEF\xBB\xBF"))
		data.remove(0, 3);
	QStringDecoder utf8(QStringDecoder::Utf8);
	QString s = utf8(data);
	if (utf8.hasError()) // spreadsheets saved as "CSV" on Windows are often Latin-1
		s = QString::fromLatin1(data);
	return s;
}

void fillHeaders(const QVector<QStringList> &grid, bool firstRowHeaders, DataTable *out)
{
	int width = 0;
	for (const QStringList &r : grid)
		width = std::max(width, int(r.size()));
	out->columns.clear();
	out->rows.clear();
	int first = 0;
	if (firstRowHeaders && !grid.isEmpty()) {
		out->columns = grid[0];
		first = 1;
	}
	for (int c = int(out->columns.size()); c < width; c++)
		out->columns << QStringLiteral("Column%1").arg(c + 1);
	for (int c = 0; c < out->columns.size(); c++)
		if (out->columns[c].trimmed().isEmpty())
			out->columns[c] = QStringLiteral("Column%1").arg(c + 1);
	for (int r = first; r < grid.size(); r++) {
		QStringList row = grid[r];
		while (row.size() < width)
			row << QString();
		bool empty = true;
		for (const QString &v : row)
			if (!v.isEmpty())
				empty = false;
		if (!empty)
			out->rows.push_back(row);
	}
}

// The keys of the objects at `depth` (1 = the root object, 2 = objects in the root array...), in
// the order they appear in the text: QJsonObject sorts its keys; the file's order is kept.
QStringList keyOrder(const QByteArray &data, int depth)
{
	QStringList keys;
	int level = 0;
	std::vector<char> stack; // '{' or '['
	for (qsizetype i = 0; i < data.size(); i++) {
		const char c = data[i];
		if (c == '"') {
			const qsizetype start = i;
			for (i++; i < data.size() && data[i] != '"'; i++)
				if (data[i] == '\\')
					i++;
			qsizetype j = i + 1;
			while (j < data.size() && (data[j] == ' ' || data[j] == '\t' || data[j] == '\n' || data[j] == '\r'))
				j++;
			if (level == depth && !stack.empty() && stack.back() == '{' && j < data.size() && data[j] == ':') {
				const QJsonDocument one = QJsonDocument::fromJson("[" + data.mid(start, i - start + 1) + "]");
				const QString key = one.array().first().toString();
				if (!keys.contains(key))
					keys << key;
			}
		} else if (c == '{' || c == '[') {
			stack.push_back(c);
			level++;
		} else if (c == '}' || c == ']') {
			if (!stack.empty())
				stack.pop_back();
			level--;
		}
	}
	return keys;
}

// Column letters of a cell reference ("BC12") → zero-based column index.
int columnIndex(const QString &ref)
{
	int c = 0;
	for (QChar ch : ref) {
		if (!ch.isLetter())
			break;
		c = c * 26 + (ch.toUpper().unicode() - 'A' + 1);
	}
	return c - 1;
}

} // namespace

bool DataParse::json(const QByteArray &data, DataTable *out, QString *error)
{
	QJsonParseError parseError;
	const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
	if (doc.isNull()) {
		*error = QStringLiteral("JSON: %1").arg(parseError.errorString());
		return false;
	}
	// Expects an array of objects (one row each). A single object is one row; an object
	// holding an array of objects uses that array.
	QJsonArray array;
	int depth = 2; // where the row objects are in the text
	if (doc.isArray()) {
		array = doc.array();
	} else {
		const QJsonObject o = doc.object();
		for (auto it = o.begin(); it != o.end(); ++it)
			if (it->isArray() && !it->toArray().isEmpty() && it->toArray().first().isObject()) {
				array = it->toArray();
				depth = 3;
				break;
			}
		if (array.isEmpty()) {
			array.append(o);
			depth = 1;
		}
	}
	out->columns.clear();
	out->rows.clear();
	QHash<QString, int> index;
	for (const QString &key : keyOrder(data, depth)) {
		bool used = false;
		for (const QJsonValue &v : array)
			if (v.toObject().contains(key))
				used = true;
		if (used && !index.contains(key)) {
			index.insert(key, int(out->columns.size()));
			out->columns << key;
		}
	}
	for (const QJsonValue &v : array) {
		const QJsonObject o = v.toObject();
		for (auto it = o.begin(); it != o.end(); ++it)
			if (!index.contains(it.key())) {
				index.insert(it.key(), int(out->columns.size()));
				out->columns << it.key();
			}
	}
	for (const QJsonValue &v : array) {
		const QJsonObject o = v.toObject();
		QStringList row;
		for (const QString &c : out->columns)
			row << text(o.value(c));
		out->rows.push_back(row);
	}
	return true;
}

namespace {

struct XmlNode {
	QString name;
	QVector<QPair<QString, QString>> attributes;
	QString text;
	QVector<XmlNode> children;
	QString attribute(const QString &key, bool *found = nullptr) const
	{
		for (const auto &a : attributes)
			if (a.first == key) {
				if (found)
					*found = true;
				return a.second;
			}
		if (found)
			*found = false;
		return {};
	}
};

struct XmlStep {
	bool descendant = false; // "//name"
	QString name;            // "*" = any
	QString attribute;       // [@attr] / [@attr='value']
	QString value;
	bool hasValue = false;
	int index = 0; // [n], 1-based; 0 = all
};

bool parseXmlTree(const QByteArray &data, XmlNode *root, QString *error)
{
	QXmlStreamReader xml(data);
	QVector<XmlNode *> stack;
	XmlNode document;
	stack.push_back(&document);
	while (!xml.atEnd()) {
		xml.readNext();
		if (xml.isStartElement()) {
			XmlNode node;
			node.name = xml.name().toString();
			for (const QXmlStreamAttribute &a : xml.attributes())
				node.attributes.push_back({a.name().toString(), a.value().toString()});
			stack.back()->children.push_back(node);
			stack.push_back(&stack.back()->children.back());
		} else if (xml.isEndElement()) {
			if (stack.size() > 1)
				stack.pop_back();
		} else if (xml.isCharacters() && !xml.isWhitespace()) {
			stack.back()->text += xml.text().toString();
		}
	}
	if (xml.hasError() || document.children.isEmpty()) {
		*error = QStringLiteral("XML: %1").arg(xml.hasError() ? xml.errorString() : QStringLiteral("empty"));
		return false;
	}
	*root = document; // a synthetic node holding the root element
	return true;
}

QVector<XmlStep> parseXPath(QString path)
{
	QVector<XmlStep> steps;
	path = path.trimmed();
	int i = 0;
	while (i < path.size()) {
		XmlStep step;
		if (path.mid(i, 2) == QLatin1String("//")) {
			step.descendant = true;
			i += 2;
		} else if (path[i] == QLatin1Char('/')) {
			i++;
		}
		int j = i;
		while (j < path.size() && path[j] != QLatin1Char('/') && path[j] != QLatin1Char('['))
			j++;
		step.name = path.mid(i, j - i).trimmed();
		i = j;
		while (i < path.size() && path[i] == QLatin1Char('[')) {
			const int end = int(path.indexOf(QLatin1Char(']'), i));
			if (end < 0)
				break;
			const QString pred = path.mid(i + 1, end - i - 1).trimmed();
			i = end + 1;
			if (pred.startsWith(QLatin1Char('@'))) {
				const int eq = int(pred.indexOf(QLatin1Char('=')));
				step.attribute = (eq < 0 ? pred.mid(1) : pred.mid(1, eq - 1)).trimmed();
				if (eq >= 0) {
					step.hasValue = true;
					step.value = pred.mid(eq + 1).trimmed();
					if (step.value.size() >= 2 && (step.value.startsWith(QLatin1Char('\'')) || step.value.startsWith(QLatin1Char('"'))))
						step.value = step.value.mid(1, step.value.size() - 2);
				}
				// Several attribute predicates: keep each as its own step filter.
				if (i < path.size() && path[i] == QLatin1Char('[')) {
					steps.push_back(step);
					XmlStep filter;
					filter.name = QStringLiteral("."); // same node, more conditions
					step = filter;
				}
			} else {
				step.index = pred.toInt();
			}
		}
		if (!step.name.isEmpty())
			steps.push_back(step);
	}
	return steps;
}

bool matches(const XmlNode &n, const XmlStep &s)
{
	if (s.name != QLatin1String("*") && s.name != QLatin1String(".") && n.name != s.name)
		return false;
	if (!s.attribute.isEmpty()) {
		bool found = false;
		const QString v = n.attribute(s.attribute, &found);
		if (!found || (s.hasValue && v != s.value))
			return false;
	}
	return true;
}

void collectDescendants(const XmlNode &n, const XmlStep &s, QVector<const XmlNode *> *out)
{
	for (const XmlNode &c : n.children) {
		if (matches(c, s))
			out->push_back(&c);
		collectDescendants(c, s, out);
	}
}

QVector<const XmlNode *> select(const XmlNode &document, const QVector<XmlStep> &steps)
{
	QVector<const XmlNode *> current{&document};
	for (const XmlStep &s : steps) {
		QVector<const XmlNode *> next;
		for (const XmlNode *n : current) {
			QVector<const XmlNode *> found;
			if (s.name == QLatin1String(".")) {
				if (matches(*n, s))
					found.push_back(n);
			} else if (s.descendant) {
				collectDescendants(*n, s, &found);
			} else {
				for (const XmlNode &c : n->children)
					if (matches(c, s))
						found.push_back(&c);
			}
			if (s.index > 0)
				found = s.index <= found.size() ? QVector<const XmlNode *>{found[s.index - 1]} : QVector<const XmlNode *>{};
			next += found;
		}
		current = next;
	}
	return current;
}

} // namespace

bool DataParse::xml(const QByteArray &data, const QString &xpath, DataTable *out, QString *error)
{
	XmlNode document;
	if (!parseXmlTree(data, &document, error))
		return false;
	QVector<const XmlNode *> rows;
	if (xpath.trimmed().isEmpty()) {
		for (const XmlNode &c : document.children.first().children)
			rows.push_back(&c);
	} else {
		rows = select(document, parseXPath(xpath));
	}
	out->columns.clear();
	out->rows.clear();
	// Columns: attributes, then child elements (repeated names numbered: item, item2...), then the
	// element's own text as "Text" when it has some.
	QVector<QHash<QString, QString>> values;
	for (const XmlNode *n : rows) {
		QHash<QString, QString> v;
		auto addColumn = [out](const QString &c) {
			if (!out->columns.contains(c))
				out->columns << c;
		};
		for (const auto &a : n->attributes) {
			addColumn(a.first);
			v.insert(a.first, a.second);
		}
		QHash<QString, int> seen;
		for (const XmlNode &c : n->children) {
			const int count = ++seen[c.name];
			const QString key = count == 1 ? c.name : c.name + QString::number(count);
			addColumn(key);
			v.insert(key, c.text.trimmed());
		}
		if (!n->text.trimmed().isEmpty()) {
			addColumn(QStringLiteral("Text"));
			v.insert(QStringLiteral("Text"), n->text.trimmed());
		}
		values.push_back(v);
	}
	for (const auto &v : values) {
		QStringList row;
		for (const QString &c : out->columns)
			row << v.value(c);
		out->rows.push_back(row);
	}
	if (rows.isEmpty())
		*error = QStringLiteral("XML: the XPath selects nothing");
	return rows.size() > 0;
}

bool DataParse::csv(const QByteArray &data, bool firstRowHeaders, DataTable *out, QString *error)
{
	const QString s = decodeText(data);
	// Separator: whichever of , ; tab | appears most on the first line, outside quotes (Excel in pt-BR saves ";").
	QString firstLine;
	for (const QString &line : s.split(QLatin1Char('\n'))) {
		if (!line.trimmed().isEmpty()) {
			firstLine = line;
			break;
		}
	}
	auto separators = [&firstLine](QChar separator) {
		bool quoted = false;
		int count = 0;
		for (QChar c : firstLine) {
			if (c == QLatin1Char('"')) {
				quoted = !quoted;
			} else if (!quoted && c == separator) {
				count++;
			}
		}
		return count;
	};
	QChar sep = QLatin1Char(',');
	int best = -1;
	for (QChar c :
	     {QChar(QLatin1Char(',')), QChar(QLatin1Char(';')), QChar(QLatin1Char('\t')), QChar(QLatin1Char('|'))}) {
		if (separators(c) > best) {
			best = separators(c);
			sep = c;
		}
	}
	QVector<QStringList> grid;
	QStringList row;
	QString field;
	bool quoted = false;
	for (qsizetype i = 0; i < s.size(); i++) {
		const QChar c = s[i];
		if (quoted) {
			if (c == QLatin1Char('"')) {
				if (i + 1 < s.size() && s[i + 1] == QLatin1Char('"')) {
					field += QLatin1Char('"');
					i++;
				} else {
					quoted = false;
				}
			} else {
				field += c;
			}
		} else if (c == QLatin1Char('"')) {
			quoted = true;
		} else if (c == sep) {
			row << field;
			field.clear();
		} else if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
			if (c == QLatin1Char('\r') && i + 1 < s.size() && s[i + 1] == QLatin1Char('\n'))
				i++;
			row << field;
			field.clear();
			grid.push_back(row);
			row.clear();
		} else {
			field += c;
		}
	}
	if (!field.isEmpty() || !row.isEmpty()) {
		row << field;
		grid.push_back(row);
	}
	if (grid.isEmpty()) {
		*error = QStringLiteral("CSV: empty file");
		return false;
	}
	fillHeaders(grid, firstRowHeaders, out);
	return true;
}

bool DataParse::xlsx(const QByteArray &data, const QString &sheet, bool firstRowHeaders, DataTable *out,
		     QStringList *sheets, QString *error)
{
	QByteArray copy = data;
	QBuffer buffer(&copy);
	buffer.open(QIODevice::ReadOnly); // QZipReader needs an open device
	QZipReader zip(&buffer);
	if (!zip.isReadable() || zip.fileData(QStringLiteral("xl/workbook.xml")).isEmpty()) {
		*error = QStringLiteral("Excel: not an .xlsx file (old .xls files: save as .xlsx or .csv)");
		return false;
	}
	// Sheets in order, and where each one is stored.
	QHash<QString, QString> targets; // relationship id → path
	{
		QXmlStreamReader xml(zip.fileData(QStringLiteral("xl/_rels/workbook.xml.rels")));
		while (!xml.atEnd()) {
			xml.readNext();
			if (xml.isStartElement() && xml.name() == QLatin1String("Relationship")) {
				QString target = xml.attributes().value(QLatin1String("Target")).toString();
				if (target.startsWith(QLatin1Char('/')))
					target = target.mid(1);
				else
					target = QStringLiteral("xl/") + target;
				targets.insert(xml.attributes().value(QLatin1String("Id")).toString(), target);
			}
		}
	}
	QStringList names, paths;
	{
		QXmlStreamReader xml(zip.fileData(QStringLiteral("xl/workbook.xml")));
		while (!xml.atEnd()) {
			xml.readNext();
			if (xml.isStartElement() && xml.name() == QLatin1String("sheet")) {
				names << xml.attributes().value(QLatin1String("name")).toString();
				QString rid;
				for (const QXmlStreamAttribute &a : xml.attributes())
					if (a.name() == QLatin1String("id"))
						rid = a.value().toString();
				paths << targets.value(rid);
			}
		}
	}
	*sheets = names;
	if (names.isEmpty()) {
		*error = QStringLiteral("Excel: no sheets");
		return false;
	}
	const int index = std::max(0, int(names.indexOf(sheet)));

	QStringList shared;
	{
		QXmlStreamReader xml(zip.fileData(QStringLiteral("xl/sharedStrings.xml")));
		QString current;
		bool inSi = false;
		while (!xml.atEnd()) {
			xml.readNext();
			if (xml.isStartElement() && xml.name() == QLatin1String("si")) {
				inSi = true;
				current.clear();
			} else if (xml.isStartElement() && xml.name() == QLatin1String("t") && inSi) {
				current += xml.readElementText(QXmlStreamReader::IncludeChildElements);
			} else if (xml.isStartElement() && xml.name() == QLatin1String("rPh")) {
				xml.skipCurrentElement(); // phonetic hints, not text
			} else if (xml.isEndElement() && xml.name() == QLatin1String("si")) {
				shared << current;
				inSi = false;
			}
		}
	}

	QVector<QStringList> grid;
	QXmlStreamReader xml(zip.fileData(paths.value(index)));
	QStringList row;
	int rowNumber = 0;
	while (!xml.atEnd()) {
		xml.readNext();
		if (xml.isStartElement() && xml.name() == QLatin1String("row")) {
			const int r = xml.attributes().value(QLatin1String("r")).toInt();
			while (rowNumber + 1 < r && rowNumber > 0) { // keep empty rows in place
				grid.push_back({});
				rowNumber++;
			}
			rowNumber = r > 0 ? r : rowNumber + 1;
			row.clear();
		} else if (xml.isEndElement() && xml.name() == QLatin1String("row")) {
			grid.push_back(row);
		} else if (xml.isStartElement() && xml.name() == QLatin1String("c")) {
			const QString ref = xml.attributes().value(QLatin1String("r")).toString();
			const QString type = xml.attributes().value(QLatin1String("t")).toString();
			const int col = ref.isEmpty() ? int(row.size()) : columnIndex(ref);
			QString value;
			while (!(xml.isEndElement() && xml.name() == QLatin1String("c")) && !xml.atEnd()) {
				xml.readNext();
				if (xml.isStartElement() && (xml.name() == QLatin1String("v") || xml.name() == QLatin1String("t")))
					value += xml.readElementText(QXmlStreamReader::IncludeChildElements);
			}
			if (type == QLatin1String("s"))
				value = shared.value(value.toInt());
			else if (type == QLatin1String("b"))
				value = value == QLatin1String("1") ? QStringLiteral("TRUE") : QStringLiteral("FALSE");
			while (row.size() <= col)
				row << QString();
			row[col] = value;
		}
	}
	fillHeaders(grid, firstRowHeaders, out);
	return true;
}

// ---------------------------------------------------------------------------
// DataSource

namespace {

bool isWeb(const QString &location)
{
	return location.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
	       location.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
}

struct ParseResult {
	DataTable table;
	QStringList sheets;
	QString error;
	bool unchanged = false;
};

ParseResult parse(const QByteArray &bytes, const DataSource::Settings &s, const QString &location)
{
	ParseResult r;
	if (s.type == DataSource::Type::Json) {
		DataParse::json(bytes, &r.table, &r.error);
	} else if (s.type == DataSource::Type::Xml) {
		DataParse::xml(bytes, s.xpath, &r.table, &r.error);
	} else if (location.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive) ||
		   location.endsWith(QLatin1String(".txt"), Qt::CaseInsensitive) || !bytes.startsWith("PK")) {
		DataParse::csv(bytes, s.firstRowHeaders, &r.table, &r.error);
	} else {
		DataParse::xlsx(bytes, s.table, s.firstRowHeaders, &r.table, &r.sheets, &r.error);
	}
	return r;
}

} // namespace

DataSource::DataSource(const QString &id, const Settings &settings, QNetworkAccessManager *network_, QObject *parent)
	: QObject(parent), sourceId(id), config(settings), network(network_)
{
	refreshTimer = new QTimer(this);
	autoNextTimer = new QTimer(this);
	connect(refreshTimer, &QTimer::timeout, this, &DataSource::startRead);
	connect(autoNextTimer, &QTimer::timeout, this, &DataSource::next);
	restartTimers();
	QTimer::singleShot(0, this, &DataSource::startRead);
}

DataSource::~DataSource()
{
	if (reply)
		reply->abort();
}

QString DataSource::typeName() const
{
	return config.type == Type::Json  ? QStringLiteral("JSON")
	       : config.type == Type::Xml ? QStringLiteral("XML")
					  : QStringLiteral("Excel/CSV");
}

void DataSource::setSettings(const Settings &settings)
{
	const bool reread = settings.location != config.location || settings.type != config.type || settings.xpath != config.xpath ||
			    settings.table != config.table || settings.firstRowHeaders != config.firstRowHeaders;
	config = settings;
	restartTimers();
	if (reread) {
		*fileStamp = 0;
		refresh();
	}
	emit statusChanged();
}

void DataSource::restartTimers()
{
	refreshTimer->setInterval(std::max(100, config.refreshMs));
	if (config.paused)
		refreshTimer->stop();
	else
		refreshTimer->start();
	autoNextTimer->setInterval(std::max(1, config.autoNextSeconds) * 1000);
	if (config.autoNext)
		autoNextTimer->start();
	else
		autoNextTimer->stop();
}

void DataSource::refresh()
{
	startRead();
}

namespace {
// A plugin's JSON on this obsMix (http://127.0.0.1:<API port>/api/plugin/<name>): its name, else empty. Those
// are read straight from what the plugin published, not through the network.
QString localPlugin(const QString &location)
{
	const QUrl url(location);
	if (url.scheme() != QLatin1String("http") || !url.path().startsWith(QLatin1String("/api/plugin/")) ||
	    !url.query().isEmpty()) {
		return {};
	}
	const QString host = url.host();
	if (host != QLatin1String("127.0.0.1") && host != QLatin1String("localhost") && host != QLatin1String("::1")) {
		return {};
	}
	int port = 0;
	if (const ApiServer *api = ApiServer::instance()) {
		port = int(api->httpPort());
	} else { // the API not started yet: the port it is set to
		QSettings settings;
		if (settings.value("api/enabled", true).toBool()) {
			port = settings.value("api/httpPort", 8088).toInt();
		}
	}
	if (!port || url.port(80) != port) {
		return {};
	}
	return url.path().mid(12).toLower();
}
} // namespace

// A plugin published its JSON: the data source reading it has it now (no wait for its next read).
bool DataSource::acceptPublished(const QString &url, const QByteArray &json)
{
	if (config.paused || config.type != Type::Json) {
		return false;
	}
	const QString name = localPlugin(config.location);
	if (name.isEmpty() || name != localPlugin(url)) {
		return false;
	}
	DataTable table;
	QString error;
	DataParse::json(json, &table, &error);
	finishRead(std::move(table), {}, error, false);
	return true;
}

void DataSource::startRead()
{
	if (reading || config.location.isEmpty())
		return;
	const QString plugin = config.type == Type::Json ? localPlugin(config.location) : QString();
	if (!plugin.isEmpty()) { // a plugin's JSON here: small, already in memory
		const QByteArray json = ApiServer::published(plugin);
		if (!json.isEmpty()) {
			DataTable table;
			QString error;
			DataParse::json(json, &table, &error);
			finishRead(std::move(table), {}, error, false);
		}
		return;
	}
	reading = true;
	const Settings s = config;
	QPointer<DataSource> self(this);
	if (isWeb(s.location)) {
		QNetworkRequest request{QUrl(s.location)};
		request.setTransferTimeout(5000);
		request.setRawHeader("Cache-Control", "no-cache");
		reply = network->get(request);
		QNetworkReply *r = reply;
		connect(r, &QNetworkReply::finished, this, [self, r, s] {
			r->deleteLater();
			if (!self)
				return;
			if (r->error() != QNetworkReply::NoError) {
				self->finishRead({}, {}, r->errorString(), false);
				return;
			}
			const QByteArray bytes = r->readAll();
			// Parsing off the UI thread (a big sheet must not stall the interface).
			std::thread([self, bytes, s] {
				ParseResult p = parse(bytes, s, QUrl(s.location).path());
				QMetaObject::invokeMethod(
					qApp,
					[self, p] {
						if (self)
							self->finishRead(p.table, p.sheets, p.error, false);
					},
					Qt::QueuedConnection);
			}).detach();
		});
		return;
	}
	auto stamp = fileStamp;
	std::thread([self, s, stamp] {
		ParseResult p;
		const QFileInfo info(s.location);
		const quint64 now = (quint64(info.size()) << 40) ^ quint64(info.lastModified().toMSecsSinceEpoch()) ^ 1u;
		if (!info.isFile()) {
			p.error = QStringLiteral("File not found: %1").arg(s.location);
		} else if (now == *stamp) {
			p.unchanged = true; // same size and time as last read: nothing to parse
		} else {
			QFile file(s.location);
			if (!file.open(QIODevice::ReadOnly))
				p.error = file.errorString();
			else
				p = parse(file.readAll(), s, s.location);
			if (p.error.isEmpty())
				*stamp = now;
		}
		QMetaObject::invokeMethod(
			qApp,
			[self, p] {
				if (self)
					self->finishRead(p.table, p.sheets, p.error, p.unchanged);
			},
			Qt::QueuedConnection);
	}).detach();
}

void DataSource::finishRead(DataTable table, QStringList sheets, QString error, bool unchanged)
{
	reading = false;
	if (error != lastError) {
		lastError = error;
		emit statusChanged();
	}
	if (unchanged || !error.isEmpty())
		return; // keep showing the last good data while the source is unreachable
	if (sheets != sheetNames) {
		sheetNames = sheets;
		emit statusChanged();
	}
	if (table == data)
		return;
	data = std::move(table);
	const int before = selected;
	selected = std::clamp(selected, 0, std::max(0, int(data.rows.size()) - 1));
	emit dataChanged();
	if (selected != before)
		emit selectionChanged();
}

void DataSource::selectRow(int row)
{
	row = std::clamp(row, 0, std::max(0, int(data.rows.size()) - 1));
	if (row == selected)
		return;
	selected = row;
	if (config.autoNext)
		autoNextTimer->start(); // the next automatic step counts from this choice
	emit selectionChanged();
}

void DataSource::next()
{
	const int count = int(data.rows.size());
	if (count == 0)
		return;
	if (selected + 1 < count)
		selectRow(selected + 1);
	else if (config.loop)
		selectRow(0);
}

void DataSource::previous()
{
	const int count = int(data.rows.size());
	if (count == 0)
		return;
	if (selected > 0)
		selectRow(selected - 1);
	else if (config.loop)
		selectRow(count - 1);
}

void DataSource::setAutoNext(bool on)
{
	config.autoNext = on;
	restartTimers();
	emit statusChanged();
}

void DataSource::setAutoNextSeconds(int seconds)
{
	config.autoNextSeconds = std::max(1, seconds);
	restartTimers();
	emit statusChanged();
}

void DataSource::setLoop(bool on)
{
	config.loop = on;
	emit statusChanged();
}

void DataSource::setPaused(bool paused)
{
	config.paused = paused;
	restartTimers();
	emit statusChanged();
}

void DataSource::setRefreshMs(int ms)
{
	config.refreshMs = std::max(100, ms);
	restartTimers();
	emit statusChanged();
}

QJsonObject DataSource::toJson() const
{
	return QJsonObject{
		{"id", sourceId},
		{"type", config.type == Type::Json ? "json" : config.type == Type::Xml ? "xml" : "excel"},
		{"xpath", config.xpath},
		{"name", config.name},
		{"location", config.location},
		{"firstRowHeaders", config.firstRowHeaders},
		{"table", config.table},
		{"refreshMs", config.refreshMs},
		{"paused", config.paused},
		{"autoNext", config.autoNext},
		{"autoNextSeconds", config.autoNextSeconds},
		{"loop", config.loop},
		{"row", selected},
	};
}

bool DataSource::fromJson(const QJsonObject &o, QString *id, Settings *s, int *row)
{
	*id = o["id"].toString();
	const QString type = o["type"].toString();
	s->type = type == QLatin1String("excel") ? Type::Excel : type == QLatin1String("xml") ? Type::Xml : Type::Json;
	s->xpath = o["xpath"].toString();
	s->name = o["name"].toString();
	s->location = o["location"].toString();
	s->firstRowHeaders = o["firstRowHeaders"].toBool(true);
	s->table = o["table"].toString();
	s->refreshMs = std::max(100, o["refreshMs"].toInt(1000));
	s->paused = o["paused"].toBool(false);
	s->autoNext = o["autoNext"].toBool(false);
	s->autoNextSeconds = std::max(1, o["autoNextSeconds"].toInt(5));
	s->loop = o["loop"].toBool(true);
	*row = o["row"].toInt(0);
	return !id->isEmpty() && !s->location.isEmpty();
}

// ---------------------------------------------------------------------------
// DataSources

DataSources::DataSources(QObject *parent) : QObject(parent), network(new QNetworkAccessManager(this)) {}

DataSource *DataSources::find(const QString &id) const
{
	for (DataSource *s : list)
		if (s->id() == id)
			return s;
	return nullptr;
}

DataSource *DataSources::add(const DataSource::Settings &settings, const QString &id, int row)
{
	const QString key = id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : id;
	auto *source = new DataSource(key, settings, network, this);
	if (row > 0) {
		// The saved row is selected as soon as there are rows to select.
		auto pending = std::make_shared<QMetaObject::Connection>();
		*pending = connect(source, &DataSource::dataChanged, source, [source, row, pending] {
			QObject::disconnect(*pending);
			source->selectRow(row);
		});
	}
	connect(source, &DataSource::dataChanged, this, [this, source] { emit sourceChanged(source); });
	connect(source, &DataSource::selectionChanged, this, [this, source] { emit sourceChanged(source); });
	list.push_back(source);
	emit listChanged();
	return source;
}

void DataSources::remove(DataSource *source)
{
	auto it = std::find(list.begin(), list.end(), source);
	if (it == list.end())
		return;
	list.erase(it);
	source->deleteLater();
	emit listChanged();
}

void DataSources::clear()
{
	if (list.empty())
		return;
	for (DataSource *s : list)
		s->deleteLater();
	list.clear();
	emit listChanged();
}

QJsonArray DataSources::toJson() const
{
	QJsonArray array;
	for (DataSource *s : list)
		array.append(s->toJson());
	return array;
}

void DataSources::load(const QJsonArray &array)
{
	clear();
	for (const QJsonValue &v : array) {
		QString id;
		DataSource::Settings s;
		int row = 0;
		if (DataSource::fromJson(v.toObject(), &id, &s, &row))
			add(s, id, row);
	}
}
