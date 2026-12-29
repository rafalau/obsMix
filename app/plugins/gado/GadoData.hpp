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

// Recording each lot while the GC is on (docs/48).
// An API function run by ENTER GC / TAKE GC OUT (a camera to Program, a wipe...).
struct GcAction {
	QString function, input, value;
	int durationMs = 0;
};

struct Recording {
	QString folder;  // the videos go here (and a List of the project follows it)
	QString gcInput; // the input key of the GC (Overlay 1 In / Out)
	int output = 1;
	int width = 0, height = 0; // 0: the output's size
	int videoKbps = 8000;
	int audioKbps = 160;
	QVector<GcAction> inActions, outActions; // ENTER GC / TAKE GC OUT also run these (API functions)
};

struct Presenter { // the names GC (gado-nomes)
	QString profession, name;
};

struct Data {
	QVector<Auction> auctions;
	QString currentId;
	Recording recording;
	QVector<Presenter> presenters;
	bool showCurrency = false;
	int selectedPresenter = -1;
	QStringList mesaPhones, mesaDescriptions;
	int selectedMesaPhone = -1, selectedMesaDescription = -1;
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

// "22-3 VACAS PARIDAS-450": what may not be in a file name taken out.
QString fileName(const Lot &lot);

} // namespace Gado
