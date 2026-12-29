// Tickers (Title Designer, docs/14): a text element that runs across its box. Drawn once as a strip
// (one copy of the text, plus the gap when continuous) and moved on the GPU every frame
// (TitleSource) or on the canvas (Preview): the text is never laid out again while it runs, and a
// long text never needs a texture longer than itself.
#include "Title.hpp"

#include <QFontMetricsF>

#include <algorithm>
#include <cmath>

namespace Title {

namespace {
constexpr int MaxStrip = 16000; // under every GPU's texture limit
}

Sprite tickerSprite(const Document &doc, const QHash<QString, QString> &values, const Element &original)
{
	const Element e = styledText(original, values);
	// The text as one line (a ticker never wraps).
	QString text = values.value(e.name + QStringLiteral(".Text"), e.text);
	text.replace(QStringLiteral("\r\n"), QStringLiteral(" ")).replace(QLatin1Char('\n'), QLatin1Char(' '));
	if (e.uppercase)
		text = text.toUpper();
	QFont font(e.fontFamily);
	font.setPixelSize(std::max(1, int(std::lround(e.fontSize))));
	font.setWeight(QFont::Weight(e.fontWeight));
	font.setItalic(e.italic);
	if (!e.fontStyle.isEmpty())
		font.setStyleName(e.fontStyle);
	if (e.letterSpacing != 0.0)
		font.setLetterSpacing(QFont::AbsoluteSpacing, e.letterSpacing);
	font.setHintingPreference(QFont::PreferNoHinting);
	const double textWidth = std::ceil(QFontMetricsF(font).horizontalAdvance(text)) + 2.0;
	const double period = e.ticker.continuous ? textWidth + std::max(0.0, e.ticker.gap) : textWidth;

	// The same element as a plain line of text from x = 0 (its own name is changed so the values
	// do not replace this text again).
	Element line = e;
	line.name = QStringLiteral("__ticker");
	line.text = text;
	line.uppercase = false;
	line.wrap = false;
	line.shrink = false;
	line.ticker.on = false;
	line.rotation = 0.0;
	line.align = Qt::AlignLeft | (e.align & Qt::AlignVertical_Mask);
	line.rect = QRectF(0.0, e.rect.top(), textWidth, e.rect.height());
	const int margin = int(std::ceil(e.strokeWidth + (e.shadow.enabled ? e.shadow.blur * 2.0 + std::abs(e.shadow.offset.y()) : 0.0))) + 4;
	const int width = std::clamp(int(std::ceil(period)), 1, MaxStrip);
	const QRect area(0, int(std::floor(e.rect.top())) - margin, width, int(std::ceil(e.rect.height())) + 2 * margin);

	Sprite s;
	s.image = drawOne(doc, values, line, area);
	s.origin = area.topLeft();
	s.box = e.rect;
	s.isTicker = true;
	s.ticker = e.ticker;
	s.textWidth = std::min(textWidth, double(width));
	s.period = std::min(period, double(width));
	return s;
}

QVector<TickerSegment> tickerSegments(const Sprite &s, double clock)
{
	QVector<TickerSegment> out;
	const QRectF &b = s.box;
	if (s.textWidth <= 0.0 || b.width() <= 0.0 || s.ticker.speed <= 0.0)
		return out;
	const double moved = s.ticker.speed * std::max(clock, 0.0);
	// The strip placed with its start at `x`, `length` of it used: the part inside the box.
	auto add = [&](double x, double length) {
		const double left = std::max(x, b.left()), right = std::min(x + length, b.right());
		if (right > left)
			out.push_back({left - x, right - x, left});
	};
	if (s.ticker.continuous) {
		// Copies one period apart, the first one starting at (or just before) the box's left edge.
		const double period = s.period > 0.0 ? s.period : s.textWidth;
		const double shift = std::fmod(moved, period);
		const double first = s.ticker.toRight ? b.left() - period + shift : b.left() - shift;
		for (double x = first; x < b.right(); x += period)
			add(x, period);
	} else {
		// In from one side, all the way out on the other, then again.
		const double run = std::fmod(moved, b.width() + s.textWidth);
		add(s.ticker.toRight ? b.left() - s.textWidth + run : b.right() - run, s.textWidth);
	}
	return out;
}

} // namespace Title
