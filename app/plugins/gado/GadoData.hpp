#pragma once

// Cattle auction plugin (docs/48): the auctions and their lots, kept in gado.json in the plugin's folder.

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace Gado {

struct Lot {
	QString number;  // "22"
	QString animals; // "3 VACAS PARIDAS"
	double weight = 0; // kg
};

struct Auction {
	QString id;
	QString name, place;
	QStringList phones;
	QVector<Lot> lots;
};

// Which title gets the values, and the field of each value ("" = not sent).
struct Output {
	QString titleKey;
	QJsonObject fields; // value id -> field name
};

struct Data {
	QVector<Auction> auctions;
	QString currentId;
	Output output;
	QJsonObject toJson() const;
	static Data fromJson(const QJsonObject &o);
	Auction *current();
};

// The values sent to the title, in this order.
struct Value {
	const char *id;
	const char *label;     // English; translated in the panel
	const char *fieldHint; // the field name it matches by itself
};
const QVector<Value> &values();

// Numbers as the GC shows them (pt-BR: 1.234,56) and as the operator types them (1.234,56 / 1234,56 / 1234.56).
QString money(double v); // 2 decimals
QString weight(double v); // no decimals unless it has them
double parse(const QString &text, bool *ok = nullptr);

// Lots from a table (first row may be a header: lote, animais / quantidade, peso; else columns 1, 2, 3).
QVector<Lot> lotsFromTable(const QList<QStringList> &rows);

} // namespace Gado
