#pragma once

#include <QComboBox>

// The styles a font family really has (Thin, Light, Regular, Black, Condensed Black... and their italics),
// as a font program shows them next to the family. The title keeps the style's name and also its weight
// and slant, so a machine without that file still gets the nearest style.
class FontStyleBox : public QComboBox {
	Q_OBJECT
public:
	explicit FontStyleBox(QWidget *parent = nullptr);
	// Lists the family's styles and selects `style`, or the nearest to weight / italic (no styleChosen).
	void show(const QString &family, const QString &style, int weight, bool italic);
	// The family has a style of that name.
	static bool has(const QString &family, const QString &style);

signals:
	void styleChosen(const QString &style, int weight, bool italic);

private:
	QString family;
	bool filling = false;
};
