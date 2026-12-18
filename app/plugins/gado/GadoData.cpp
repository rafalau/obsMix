#include "GadoData.hpp"

#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>

#include <cmath>

namespace Gado {

QJsonObject Data::toJson() const
{
	QJsonArray list;
	for (const Auction &a : auctions) {
		QJsonArray lots;
		for (const Lot &l : a.lots)
			lots.append(QJsonObject{{"number", l.number}, {"animals", l.animals}, {"weight", l.weight}});
		list.append(QJsonObject{{"id", a.id},
					{"name", a.name},
					{"place", a.place},
					{"phones", QJsonArray::fromStringList(a.phones)},
					{"lots", lots}});
	}
	return QJsonObject{{"version", 1},
			   {"auctions", list},
			   {"current", currentId},
			   {"output", QJsonObject{{"title", output.titleKey}, {"fields", output.fields}}}};
}

Data Data::fromJson(const QJsonObject &o)
{
	Data d;
	for (const QJsonValue &v : o["auctions"].toArray()) {
		Auction a;
		a.id = v["id"].toString();
		a.name = v["name"].toString();
		a.place = v["place"].toString();
		for (const QJsonValue &p : v["phones"].toArray())
			a.phones << p.toString();
		for (const QJsonValue &l : v["lots"].toArray())
			a.lots.push_back({l["number"].toString(), l["animals"].toString(), l["weight"].toDouble()});
		if (!a.id.isEmpty())
			d.auctions.push_back(a);
	}
	d.currentId = o["current"].toString();
	d.output.titleKey = o["output"]["title"].toString();
	d.output.fields = o["output"]["fields"].toObject();
	return d;
}

Auction *Data::current()
{
	for (Auction &a : auctions)
		if (a.id == currentId)
			return &a;
	return auctions.isEmpty() ? nullptr : &auctions.first();
}

const QVector<Value> &values()
{
	static const QVector<Value> all = {
		{"auction", "Auction name", "LEILAO"}, {"place", "Place", "LOCAL"},        {"phone1", "Phone 1", "TELEFONE"},
		{"phone2", "Phone 2", "TELEFONE2"},     {"phone3", "Phone 3", "TELEFONE3"},  {"phone4", "Phone 4", "TELEFONE4"},
		{"lot", "Lot", "LOTE"},                 {"animals", "Animals", "ANIMAIS"},   {"weight", "Weight (kg)", "PESO"},
		{"arroba", "Weight @", "ARROBA"},       {"bid", "Current bid", "LANCE"},     {"perKg", "R$ per kg", "KG"},
		{"perArroba", "R$ per @", "R$@"},
	};
	return all;
}

QString money(double v)
{
	return QLocale(QLocale::Portuguese, QLocale::Brazil).toString(v, 'f', 2);
}

QString weight(double v)
{
	const QLocale pt(QLocale::Portuguese, QLocale::Brazil);
	return std::abs(v - std::round(v)) < 0.005 ? pt.toString(qlonglong(std::llround(v))) : pt.toString(v, 'f', 2);
}

double parse(const QString &text, bool *ok)
{
	QString t = text.trimmed();
	t.remove(QStringLiteral("R$")).remove(QLatin1Char(' ')).remove(QChar(0xA0));
	if (t.contains(QLatin1Char(','))) {
		t.remove(QLatin1Char('.'));
		t.replace(QLatin1Char(','), QLatin1Char('.'));
	} else if (t.count(QLatin1Char('.')) > 1 || QRegularExpression(QStringLiteral("^\\d{1,3}\\.\\d{3}$")).match(t).hasMatch()) {
		t.remove(QLatin1Char('.')); // 1.234 = a thousand and more, as typed in Brazil
	}
	bool good = false;
	const double v = t.isEmpty() ? 0 : t.toDouble(&good);
	if (ok)
		*ok = t.isEmpty() || good;
	return good ? v : 0;
}

QVector<Lot> lotsFromTable(const QList<QStringList> &rows)
{
	int number = 0, animals = 1, kg = 2, first = 0;
	if (!rows.isEmpty()) {
		auto find = [&](std::initializer_list<const char *> names) {
			for (int c = 0; c < rows[0].size(); c++) {
				const QString h = rows[0][c].trimmed().toLower();
				for (const char *n : names)
					if (h.contains(QLatin1String(n)))
						return c;
			}
			return -1;
		};
		const int n = find({"lote", "lot"}), a = find({"anima", "quant", "qtd", "descri"}), w = find({"peso", "weight", "kg"});
		if (n >= 0 || a >= 0 || w >= 0) {
			number = n;
			animals = a;
			kg = w;
			first = 1;
		}
	}
	QVector<Lot> lots;
	for (int r = first; r < rows.size(); r++) {
		const QStringList &row = rows[r];
		auto cell = [&row](int c) { return c >= 0 && c < row.size() ? row[c].trimmed() : QString(); };
		Lot l{cell(number), cell(animals), parse(cell(kg))};
		if (!l.number.isEmpty() || !l.animals.isEmpty())
			lots.push_back(l);
	}
	return lots;
}

} // namespace Gado
