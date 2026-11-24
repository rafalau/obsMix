#pragma once

#include "Title.hpp"
#include "TitleAnim.hpp"

#include <QElapsedTimer>
#include <QImage>
#include <QLineF>
#include <QTimer>
#include <QWidget>

#include <memory>

class TitleDesigner;

// The title being designed (TitleDesigner, docs/14), like Photoshop's canvas: with the Move tool,
// click to select, drag to move (snaps to the picture's edges and centre and to the other items,
// with guide lines), Shift / Ctrl + click adds or removes an item (several move together), handles
// to resize and a round handle to turn (one item), arrows move by 1 px (Shift: 10);
// with a shape / text tool, drag to draw one. Ctrl + wheel zooms at the mouse, the wheel / middle
// button / Space + drag move the view. Also plays the animations (Preview).
class TitleCanvas : public QWidget {
	Q_OBJECT

public:
	enum Preview { PreviewIn, PreviewOut, PreviewLoop, PreviewChange, PreviewAll };

	explicit TitleCanvas(TitleDesigner *designer);
	// Plays the animations on the canvas. PreviewChange plays the change of `element`'s value.
	void playPreview(Preview what, const QString &element = QString());
	void stopPreview();
	bool previewing() const { return timer.isActive(); }

	// -1: Move tool; otherwise the kind of item a drag draws (Text, Rectangle, Ellipse, Triangle, QRCode).
	void setTool(int kind);
	int tool() const { return toolKind; }
	void fitToWindow();
	void zoomBy(double factor, const QPointF &at);
	double zoomPercent() const { return scale() * 100.0; }
	// Safe areas (SafeAreas::Flag bits, as on the monitors; TitleCanvasGuides.cpp): dragged items snap to them.
	void setSafeAreas(uint32_t flags);
	// Rulers (Ctrl + R) and guides dragged out of them (Ctrl + ; shows / hides; kept in the title).
	void setRulers(bool on);
	bool rulers() const { return rulersOn; }
	void setGuidesShown(bool on);
	bool guidesShown() const { return guidesOn; }
	void setGuidesLocked(bool on);
	void clearGuides();

signals:
	// While a preview plays: which phase ("in", "out", "loop", "change") and how far into it.
	void previewTick(const QString &phase, double seconds);
	void previewStopped();
	void editTextRequested(); // double click on a text
	void drawRequested(int kind, const QRectF &rect); // a shape / text tool drew this box
	void viewChanged(); // zoom or position of the view
	void pointerMoved(const QPointF &title); // the mouse, in title pixels (status bar)
	void rulersChanged(bool on);             // Ctrl + R
	void guidesShownChanged(bool on);        // Ctrl + ; or a new guide made them show

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;
	void keyReleaseEvent(QKeyEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private:
	enum Drag { None, Move, Resize, Rotate, Draw, Pan };

	QRectF view() const; // where the picture is drawn in the widget
	double scale() const; // widget pixels per title pixel
	QPointF toTitle(const QPointF &widget) const;
	QTransform titleToWidget() const;
	int handleAt(const QPointF &widget) const; // 0-7 resize (clockwise from top-left), 8 turn, -1 none
	QPolygonF handlePoints(const Title::Element &e) const; // the 8 resize handles, in title pixels
	QPointF rotateHandle(const Title::Element &e) const;
	void snapMove(QRectF *rect);
	QRectF selectionBox() const; // around every selected item (title pixels)
	void paintPreview(QPainter &p);
	void paintScene(QPainter &p);
	// TitleCanvasGuides.cpp
	void paintSafeAreas(QPainter &p, const QTransform &t);
	void addSnapLines(QVector<double> *xs, QVector<double> *ys) const;
	void paintRulers(QPainter &p);
	void paintGuides(QPainter &p, const QTransform &t);
	int guideAt(const QPointF &widget, int *axis) const;
	bool onRuler(const QPointF &widget) const;
	bool guidePress(const QPointF &widget);
	bool guideMove(const QPointF &widget);
	bool guideRelease(const QPointF &widget);
	bool guideHover(const QPointF &widget);
	void tick();

	TitleDesigner *designer;
	QImage image;
	bool stale = true;

	Drag drag = None;
	int handle = -1;
	QPointF pressTitle;
	QRectF startRect;
	QVector<int> clickedInGroup; // pressed (no modifier) on one of several selected items
	double startRotation = 0.0;
	QVector<QLineF> guides; // snapping lines shown while dragging (title pixels)
	QPointF pressWidget;
	QPointF panStart;
	int toolKind = -1;
	double zoom = 0.0; // widget pixels per title pixel; 0 = fit the window
	QPointF pan;       // where the picture's top-left is when zoomed (widget pixels)
	bool space = false;
	uint32_t safeFlags = 0;
	bool rulersOn = false, guidesOn = true, guidesLocked = false;
	int guideDrag = -1;  // a guide being dragged: 0 vertical (x), 1 horizontal (y)
	int guideIndex = -1; // which (-1: a new one out of a ruler)
	double guidePos = 0.0;
	bool guideOffRuler = false; // over a ruler: dropping removes it

	QTimer timer;
	QElapsedTimer clock;
	Preview mode = PreviewAll;
	QString changeElement;
	std::shared_ptr<TitleAnim::Plan> plan;
	QVector<Title::Sprite> sprites;
	TitleAnim::Phase phase = TitleAnim::Phase::Still;
	double phaseTime = 0.0, loopClock = 0.0;
	bool changeOld = false;
};
