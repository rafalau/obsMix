#pragma once

#include "Title.hpp"

#include <QScrollArea>
#include <QWidget>

#include <functional>

class QButtonGroup;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class TitleCanvas;
class TitleDesigner;

// Properties of the selected item (TitleDesigner, docs/14): only what that kind of item has, in
// plain words. Every edit is one undo step (typing and dragging a number merge into one).
class TitleProperties : public QScrollArea {
	Q_OBJECT

public:
	explicit TitleProperties(TitleDesigner *designer);
	void focusText();

private:
	void rebuild(); // the selection changed
	void reload();  // the item changed (canvas, undo)
	QWidget *section(const QString &title, std::function<bool(const Title::Element &)> shownFor);
	QDoubleSpinBox *number(QWidget *section, const QString &label, double min, double max, int decimals,
			       std::function<double(const Title::Element &)> get, std::function<void(Title::Element &, double)> set);
	void addTickerSection(); // TitlePropertiesTicker.cpp
	QPushButton *colour(QWidget *section, const QString &label, std::function<QColor(const Title::Element &)> get,
			    std::function<void(Title::Element &, const QColor &)> set);

	TitleDesigner *designer;
	QWidget *page = nullptr;
	QLabel *nothing = nullptr;
	QPlainTextEdit *text = nullptr;
	QVector<QPair<QWidget *, std::function<bool(const Title::Element &)>>> sections;
	QVector<std::function<void(const Title::Element &)>> loaders;
	bool loading = false;
	int seq = 0; // makes the undo keys of different controls differ
};

// Animations of the selected item: In / Out / Loop / Change (old value out, new value in), each a
// list of effects with delay, duration and curve; quick presets; a timeline of the whole title for
// that phase; Play shows it on the canvas.
class TitleAnimationPanel : public QWidget {
	Q_OBJECT

public:
	TitleAnimationPanel(TitleDesigner *designer, TitleCanvas *canvas);

signals:
	void effectShown(bool shown);

private:
	QVector<Title::Motion> *list(Title::Element &e) const; // of the chosen phase
	const QVector<Title::Motion> *list(const Title::Element &e) const;
	QString phaseKey() const;
	void reload();
	void loadMotion();
	void editMotion(const std::function<void(Title::Motion &)> &edit, const QString &key);
	void addEffect(const QString &effect);
	void applyPreset(int preset);
	void stagger();
	void play();
	void commitEditor();

	TitleDesigner *designer;
	TitleCanvas *canvas;
	QButtonGroup *phases = nullptr;
	QLabel *heading = nullptr;
	QListWidget *motions = nullptr;
	QPushButton *addButton = nullptr;
	QPushButton *removeButton = nullptr;
	QWidget *editor = nullptr;
	QComboBox *effect = nullptr;
	QComboBox *direction = nullptr;
	QLabel *directionTitle = nullptr;
	QDoubleSpinBox *delay = nullptr;
	QDoubleSpinBox *duration = nullptr;
	QComboBox *easing = nullptr;
	QLabel *amountLabel = nullptr;
	QDoubleSpinBox *amount = nullptr;
	QLabel *speedLabel = nullptr;
	QDoubleSpinBox *speed = nullptr;
	class TitleTimeline *timeline = nullptr;
	bool loading = false;
};
