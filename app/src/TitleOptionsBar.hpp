#pragma once

#include "Title.hpp"

#include <QWidget>

#include <functional>

class QDoubleSpinBox;
class QFontComboBox;
class QLabel;
class QPushButton;
class TitleDesigner;

// The bar under the top bar (Title Designer, docs/14), like Photoshop's options bar: the selected
// item's kind and name, position, size and angle, and for a text its font, size, bold / italic,
// alignment and colour; for a shape its fill colour. Same edits as Properties, at hand. Always,
// with something selected: align the items to each other (two or more) or to the title (one),
// and distribute three or more evenly.
class TitleOptionsBar : public QWidget {
	Q_OBJECT

public:
	explicit TitleOptionsBar(TitleDesigner *owner);

private:
	void reload();
	QDoubleSpinBox *number(const QString &label, double min, double max, std::function<double(const Title::Element &)> get,
			       std::function<void(Title::Element &, double)> set, QWidget *group = nullptr);
	QPushButton *toggle(int glyph, std::function<bool(const Title::Element &)> get, std::function<void(Title::Element &)> set,
			    QWidget *group);

	TitleDesigner *designer;
	QLabel *kindIcon = nullptr;
	QLabel *name = nullptr;
	QWidget *geometry = nullptr;
	QWidget *textGroup = nullptr;
	QWidget *fillGroup = nullptr;
	QWidget *alignGroup = nullptr; // align / distribute (Move tool options, like Photoshop's)
	QPushButton *distributeH = nullptr, *distributeV = nullptr;
	QFontComboBox *font = nullptr;
	QPushButton *colour = nullptr;
	QPushButton *fill = nullptr;
	QVector<std::function<void(const Title::Element &)>> loaders;
	bool loading = false;
	int seq = 0;
};
