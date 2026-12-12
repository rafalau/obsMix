#include "FontStyleBox.hpp"

#include <QFontDatabase>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <vector>

namespace {

constexpr int ItalicFlag = 0x1000;

// Width variants (a variable font's named instances, or a family with them) are listed after the
// normal width, each group light to heavy.
bool otherWidth(const QString &style)
{
	static const char *words[] = {"Condensed", "Narrow", "Compressed", "Expanded", "Extended", "Wide"};
	return std::any_of(std::begin(words), std::end(words),
			   [&](const char *w) { return style.contains(QLatin1String(w), Qt::CaseInsensitive); });
}

// Weight for the order of the list, from the style's name where it says one (the weights a font reports
// are not always in order: here Thin 250 and ExtraLight 200), else the reported one.
int orderWeight(const QString &style, int reported)
{
	static const std::pair<const char *, int> words[] = {
		{"ExtraLight", 200}, {"UltraLight", 200}, {"SemiBold", 600}, {"DemiBold", 600}, {"ExtraBold", 800},
		{"UltraBold", 800}, {"Thin", 100},        {"Hairline", 100}, {"Light", 300},    {"Book", 400},
		{"Regular", 400},    {"Normal", 400},     {"Medium", 500},   {"Bold", 700},     {"Black", 900},
		{"Heavy", 900}};
	for (const auto &[word, weight] : words)
		if (style.contains(QLatin1String(word), Qt::CaseInsensitive))
			return weight;
	return reported;
}

} // namespace

FontStyleBox::FontStyleBox(QWidget *parent) : QComboBox(parent)
{
	setMinimumContentsLength(12);
	setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	setMaxVisibleItems(24);
	connect(this, &QComboBox::currentIndexChanged, this, [this](int i) {
		if (filling || i < 0)
			return;
		const int v = itemData(i).toInt();
		emit styleChosen(itemText(i), v & ~ItalicFlag, (v & ItalicFlag) != 0);
	});
}

bool FontStyleBox::has(const QString &family, const QString &style)
{
	return !style.isEmpty() && QFontDatabase::styles(family).contains(style);
}

void FontStyleBox::show(const QString &newFamily, const QString &style, int weight, bool italic)
{
	filling = true;
	if (newFamily != family || count() == 0) {
		family = newFamily;
		clear();
		struct Style {
			QString name;
			int weight;
			bool italic;
			bool wide;
			int order;
		};
		std::vector<Style> styles;
		for (const QString &s : QFontDatabase::styles(family)) {
			const int w = QFontDatabase::weight(family, s);
			const int weight = w > 0 ? w : 400;
			styles.push_back({s, weight, QFontDatabase::italic(family, s), otherWidth(s), orderWeight(s, weight)});
		}
		std::sort(styles.begin(), styles.end(), [](const Style &a, const Style &b) {
			if (a.wide != b.wide)
				return !a.wide;
			if (a.order != b.order)
				return a.order < b.order;
			if (a.italic != b.italic)
				return !a.italic;
			return a.name < b.name;
		});
		for (const Style &s : styles)
			addItem(s.name, s.weight | (s.italic ? ItalicFlag : 0));
	}
	// The style by name; else the nearest: same slant, normal width, closest weight.
	int best = style.isEmpty() ? -1 : findText(style);
	if (best < 0) {
		int bestScore = INT_MAX;
		for (int i = 0; i < count(); i++) {
			const int v = itemData(i).toInt();
			const int score = std::abs((v & ~ItalicFlag) - weight) +
					  (((v & ItalicFlag) != 0) != italic ? 10000 : 0) + (otherWidth(itemText(i)) ? 5000 : 0);
			if (score < bestScore) {
				bestScore = score;
				best = i;
			}
		}
	}
	setCurrentIndex(best);
	filling = false;
}
