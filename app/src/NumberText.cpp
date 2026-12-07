#include "NumberText.hpp"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace {

constexpr int MaxDigits = 15; // whole sum in 64 bits, with room

// Digits as an integer (no decimal point: `decimals` of them are after it) and how it was written.
struct Number {
	qint64 digits = 0;
	int decimals = 0;
	QChar thousands, decimal; // null: not used
	qsizetype from = 0, length = 0;
	int leadingWidth = 0; // "007": kept at 3 digits
};

bool find(const QString &text, Number *n)
{
	// A minus sign only at the start or after a space or currency sign ("Lot-5" is lot 5).
	static const QRegularExpression re(QStringLiteral("(?:(?<![\\p{L}\\p{N}])-)?\\d+(?:[.,]\\d+)*"),
					   QRegularExpression::UseUnicodePropertiesOption);
	const QRegularExpressionMatch m = re.match(text);
	if (!m.hasMatch())
		return false;
	QString s = m.captured();
	n->from = m.capturedStart();
	n->length = m.capturedLength();
	const bool negative = s.startsWith(QLatin1Char('-'));
	if (negative)
		s.remove(0, 1);
	const qsizetype dot = s.lastIndexOf(QLatin1Char('.')), comma = s.lastIndexOf(QLatin1Char(','));
	if (dot >= 0 && comma >= 0) { // both: the last one is the decimal one
		n->decimal = dot > comma ? QLatin1Char('.') : QLatin1Char(',');
		n->thousands = dot > comma ? QLatin1Char(',') : QLatin1Char('.');
	} else if (dot >= 0 || comma >= 0) {
		// One kind: "1.500.000" and "1.500" are thousands, "2.5", "1500.000" and "0.125" decimals.
		const QChar sep = dot >= 0 ? QLatin1Char('.') : QLatin1Char(',');
		const qsizetype at = std::max(dot, comma);
		const bool grouped = s.count(sep) > 1 || (s.size() - at - 1 == 3 && at <= 3 && !s.startsWith(QLatin1Char('0')));
		(grouped ? n->thousands : n->decimal) = sep;
	}
	if (!n->decimal.isNull())
		n->decimals = int(s.size() - s.lastIndexOf(n->decimal) - 1);
	s.remove(QLatin1Char('.')).remove(QLatin1Char(','));
	if (s.size() > MaxDigits)
		return false;
	if (n->decimal.isNull() && n->thousands.isNull() && s.size() > 1 && s.startsWith(QLatin1Char('0')))
		n->leadingWidth = int(s.size());
	n->digits = s.toLongLong() * (negative ? -1 : 1);
	return true;
}

bool scale(Number *n, int decimals)
{
	for (; n->decimals < decimals; n->decimals++) {
		if (std::abs(n->digits) > Q_INT64_C(100000000000000000))
			return false;
		n->digits *= 10;
	}
	return true;
}

QString write(const Number &n)
{
	QString s = QString::number(std::abs(n.digits)).rightJustified(std::max(n.decimals + 1, n.leadingWidth), QLatin1Char('0'));
	QString whole = s.left(s.size() - n.decimals);
	if (!n.thousands.isNull())
		for (qsizetype i = whole.size() - 3; i > 0; i -= 3)
			whole.insert(i, n.thousands);
	if (n.decimals)
		whole += n.decimal + s.right(n.decimals);
	return n.digits < 0 ? QLatin1Char('-') + whole : whole;
}

} // namespace

bool NumberText::isChange(const QString &value)
{
	return value.startsWith(QLatin1String("+=")) || value.startsWith(QLatin1String("-="));
}

bool NumberText::apply(const QString &text, const QString &change, QString *result, QString *error)
{
	const QString amount = change.mid(2).trimmed();
	Number by;
	if (!find(amount, &by) || by.from != 0 || by.length != amount.size()) {
		*error = QStringLiteral("Not a number: %1").arg(change);
		return false;
	}
	if (change.startsWith(QLatin1Char('-')))
		by.digits = -by.digits;

	Number now;
	const bool empty = text.trimmed().isEmpty();
	if (!empty && !find(text, &now)) {
		*error = QStringLiteral("No number to change in \"%1\"").arg(text);
		return false;
	}
	// Under a thousand the separator does not show: the decimal one or the currency tells it ("R$ 900" -> "R$ 1.400").
	if (now.thousands.isNull() && std::abs(now.digits) < 1000 * std::max<qint64>(1, qint64(std::pow(10, now.decimals)))) {
		const bool real = text.contains(QLatin1String("R$")) || text.contains(QChar(0x20AC));
		if (real && now.decimal != QLatin1Char('.'))
			now.thousands = QLatin1Char('.');
		else if (!real && (text.contains(QLatin1Char('$')) || text.contains(QChar(0xA3))) && now.decimal != QLatin1Char(','))
			now.thousands = QLatin1Char(',');
		else if (now.decimal == QLatin1Char(','))
			now.thousands = QLatin1Char('.');
	}
	const int decimals = std::max(now.decimals, by.decimals);
	if (decimals && now.decimal.isNull())
		now.decimal = now.thousands == QLatin1Char('.')	  ? QLatin1Char(',')
			      : now.thousands == QLatin1Char(',') ? QLatin1Char('.')
								  : by.decimal;
	if (!scale(&now, decimals) || !scale(&by, decimals)) {
		*error = QStringLiteral("Number too large");
		return false;
	}
	now.digits += by.digits;
	QString out = empty ? QString() : text;
	*result = empty ? write(now) : out.replace(now.from, now.length, write(now));
	return true;
}
