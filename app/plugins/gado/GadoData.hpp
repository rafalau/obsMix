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

// A phone for bids, as the GC shows it: "LANCES 1", "00 0.0000-0000".
struct Phone {
	QString description;
	QString number;
};

struct Auction {
	QString id;
	QString name, place;
	QVector<Phone> phones;
	QVector<Lot> lots;
};

struct Data {
	QVector<Auction> auctions;
	QString currentId;
	QJsonObject toJson() const;
	static Data fromJson(const QJsonObject &o);
	Auction *current();
};

// Numbers as the GC shows them (pt-BR: 1.234,56) and as the operator types them (1.234,56 / 1234,56 / 1234.56).
QString money(double v); // 2 decimals
QString weight(double v); // no decimals unless it has them
double parse(const QString &text, bool *ok = nullptr);
// A Brazilian phone as typed so far: "00 0000-0000" (10 digits) or "00 0.0000-0000" (11).
QString phone(const QString &text);

// Lots from a table (first row may be a header: lote, animais / quantidade, peso; else columns 1, 2, 3).
QVector<Lot> lotsFromTable(const QList<QStringList> &rows);

} // namespace Gado
