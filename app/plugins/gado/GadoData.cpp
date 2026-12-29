#include "GadoData.hpp"

#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>

#include <cmath>

namespace Gado {

namespace {
QJsonArray actionsJson(const QVector<GcAction> &actions)
{
	QJsonArray result;
	for (const auto &a : actions) {
		result.append(QJsonObject{{"function", a.function},
					  {"input", a.input},
					  {"value", a.value},
					  {"durationMs", a.durationMs}});
	}
	return result;
}
QVector<GcAction> readActions(const QJsonArray &array)
{
	QVector<GcAction> result;
	for (const QJsonValue &v : array) {
		result.push_back({v["function"].toString(), v["input"].toString(), v["value"].toString(),
				  v["durationMs"].toInt()});
	}
	return result;
}
} // namespace

QJsonObject Data::toJson() const
{
	QJsonArray list;
	for (const Auction &a : auctions) {
		QJsonArray lots;
		for (const Lot &l : a.lots)
			lots.append(QJsonObject{{"number", l.number}, {"animals", l.animals}, {"weight", l.weight}});
		QJsonArray phones;
		for (const Phone &p : a.phones)
			phones.append(QJsonObject{{"description", p.description}, {"number", p.number}});
		list.append(QJsonObject{{"id", a.id},
					{"name", a.name},
					{"place", a.place},
					{"phones", phones},
					{"lots", lots}});
	}
	QJsonArray names;
	for (const Presenter &p : presenters) {
		names.append(QJsonObject{{"name", p.name}, {"profession", p.profession}});
	}
	const Recording &r = recording;
	return QJsonObject{{"mesaPhones", QJsonArray::fromStringList(mesaPhones)},
			   {"mesaDescriptions", QJsonArray::fromStringList(mesaDescriptions)},
			   {"selectedMesaPhone", selectedMesaPhone},
			   {"selectedMesaDescription", selectedMesaDescription},
			   {"version", 1},
			   {"presenters", names},
			   {"selectedPresenter", selectedPresenter},
			   {"showCurrency", showCurrency},
			   {"auctions", list},
			   {"current", currentId},
			   {"recording", QJsonObject{{"folder", r.folder},
						     {"gcInput", r.gcInput},
						     {"output", r.output},
						     {"width", r.width},
						     {"height", r.height},
						     {"videoKbps", r.videoKbps},
						     {"audioKbps", r.audioKbps},
						     {"inActions", actionsJson(r.inActions)},
						     {"outActions", actionsJson(r.outActions)}}}};
}

Data Data::fromJson(const QJsonObject &o)
{
	Data d;
	d.selectedMesaPhone = o["selectedMesaPhone"].toInt(-1);
	d.selectedMesaDescription = o["selectedMesaDescription"].toInt(-1);
	for (const QJsonValue &v : o["mesaPhones"].toArray()) {
		if (v.isString()) {
			d.mesaPhones.append(v.toString());
		}
	}
	for (const QJsonValue &v : o["mesaDescriptions"].toArray()) {
		if (v.isString()) {
			d.mesaDescriptions.append(v.toString());
		}
	}
	d.selectedPresenter = o["selectedPresenter"].toInt(-1);
	d.showCurrency = o["showCurrency"].toBool(false);
	for (const QJsonValue v : o["presenters"].toArray()) {
		d.presenters.push_back({v["profession"].toString(), v["name"].toString()});
	}
	for (const QJsonValue &v : o["auctions"].toArray()) {
		Auction a;
		a.id = v["id"].toString();
		a.name = v["name"].toString();
		a.place = v["place"].toString();
		for (const QJsonValue &p : v["phones"].toArray())
			a.phones.push_back(p.isString() ? Phone{QString(), p.toString()} : Phone{p["description"].toString(), p["number"].toString()});
		for (const QJsonValue &l : v["lots"].toArray())
			a.lots.push_back({l["number"].toString(), l["animals"].toString(), l["weight"].toDouble()});
		if (!a.id.isEmpty())
			d.auctions.push_back(a);
	}
	d.currentId = o["current"].toString();
	const QJsonObject r = o["recording"].toObject();
	d.recording.folder = r["folder"].toString();
	d.recording.gcInput = r["gcInput"].toString();
	d.recording.output = r["output"].toInt(1);
	d.recording.width = r["width"].toInt();
	d.recording.height = r["height"].toInt();
	d.recording.videoKbps = r["videoKbps"].toInt(8000);
	d.recording.audioKbps = r["audioKbps"].toInt(160);
	if (r.contains("inActions")) {
		d.recording.inActions = readActions(r["inActions"].toArray());
	}
	if (r.contains("outActions")) {
		d.recording.outActions = readActions(r["outActions"].toArray());
	}
	return d;
}

Auction *Data::current()
{
	for (Auction &a : auctions)
		if (a.id == currentId)
			return &a;
	return auctions.isEmpty() ? nullptr : &auctions.first();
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

QString phone(const QString &text)
{
	QString d;
	for (QChar c : text)
		if (c.isDigit() && c.unicode() < 128)
			d += c;
	d = d.left(11);
	const QString ddd = d.left(2), rest = d.mid(2);
	if (rest.isEmpty())
		return ddd;
	if (d.size() <= 10) {
		const QString p1 = rest.left(4), p2 = rest.mid(4, 4);
		return p2.isEmpty() ? ddd + QLatin1Char(' ') + p1 : ddd + QLatin1Char(' ') + p1 + QLatin1Char('-') + p2;
	}
	QString r = ddd + QLatin1Char(' ') + rest.left(1) + QLatin1Char('.') + rest.mid(1, 4);
	if (!rest.mid(5, 4).isEmpty())
		r += QLatin1Char('-') + rest.mid(5, 4);
	return r;
}

QString fileName(const Lot &lot)
{
	QString name = QStringLiteral("%1-%2-%3").arg(lot.number.trimmed(), lot.animals.trimmed(), weight(lot.weight));
	static const QRegularExpression bad(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1F]"));
	name.replace(bad, QStringLiteral(" "));
	name = name.simplified();
	while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
		name.chop(1);
	return name.isEmpty() ? QStringLiteral("lote") : name;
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
