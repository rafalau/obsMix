#pragma once

#include "ControlWidget.hpp"

#include <QJsonArray>
#include <QPointer>
#include <QWidget>

#include <vector>

class Connection;

// The page the widgets sit on. In edit mode: a dot grid, widgets moved / resized on it (snapped to the
// grid), double click for properties, right click for Properties / Duplicate / Delete.
class Canvas : public QWidget {
	Q_OBJECT

public:
	static constexpr int GridStep = 10;

	Canvas(Connection *connection, QWidget *parent);

	void setEditing(bool on);
	bool editing() const { return editMode; }

	ControlWidget *add(ControlWidget::Kind kind, const QPoint &at = QPoint(-1, -1));
	void clear();
	bool isEmpty() const { return widgets.empty(); }
	QJsonArray save() const;
	void load(const QJsonArray &widgets);

	void showProperties(ControlWidget *w);
	void duplicate(ControlWidget *w);
	void remove(ControlWidget *w);
	ControlWidget *selectedWidget() const { return selected; }
	// Stream Deck: the widgets a key can use, and pressing one.
	QJsonArray deckWidgets() const;
	bool deckPress(const QString &id, const QString &action);
	// A Stream Deck key with no widget chosen on it: Find takes it, else the widget linked to it runs.
	void deckKeyPressed(const QString &key, const QString &label);
	QJsonObject deckKeys() const; // key -> widget id

signals:
	void changed();

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;

private:
	ControlWidget *adopt(ControlWidget *w);
	void select(ControlWidget *w);
	QPoint freeSpot(const QSize &size) const;
	void fitSize();

	Connection *connection;
	std::vector<QPointer<ControlWidget>> widgets;
	QPointer<ControlWidget> selected;
	bool editMode = false;
	// Dragging: the widget, how (move / resize), where the mouse and the widget started.
	QPointer<ControlWidget> dragging;
	bool resizing = false;
	QPoint dragStart;
	QRect startRect;
};
