#pragma once

#include "Title.hpp"

#include <QHash>
#include <QTransform>
#include <QPolygonF>
#include <QSet>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

// Title animations (docs/14), obsMix's own model (Title::Motion, on each element): "in" plays when
// the title goes on air, "out" before it leaves an overlay, "loop" all the time, "changeOut" /
// "changeIn" around a change of the element's value. Plain math, no libobs: TitleSource asks for
// each piece's pose every frame; the self-test checks the numbers.
namespace TitleAnim {

// How a piece is drawn this frame, relative to how the design has it.
struct Pose {
	QTransform inherited; // animated parent groups, applied before this object's local transform
	QRectF referenceBox;  // the group's design box (a sprite may contain only part of it)
	QPolygonF clip;       // inherited wipes, mapped back to the sprite's composition coordinates
	bool clipping = false;
	double opacity = 1.0;
	double dx = 0.0, dy = 0.0;  // moved, in composition pixels
	double sx = 1.0, sy = 1.0;  // scaled around `anchor` (fractions of the box: 0.5,0.5 = centre)
	double ax = 0.5, ay = 0.5;
	double rotate = 0.0;        // degrees, clockwise, around `anchor`
	double left = 0.0, top = 0.0, right = 1.0, bottom = 1.0; // the part of the piece shown (fractions)
	double fillShift = 0.0;     // FillOffset: widths the fill has moved
	bool fillMoves = false;
	double turn = 0.0;          // RotateContinuous on a cube: the angle it has turned (radians)
	bool turning = false;
};

enum class Phase { Still, In, Out };

class Plan {
public:
	explicit Plan(const Title::Document &doc);

	// Every element named by any animation (TitleSource draws each of them as its own sprite).
	const QSet<QString> &animated() const { return objects; }
	// Seconds until the storyboard has played to the end (0: the title has none).
	double inLength() const { return length(in); }
	double outLength() const { return length(out); }
	double changeOutLength(const QString &field) const;
	double changeInLength(const QString &field) const;
	bool hasChange(const QString &field) const;
	// Objects animated by the change of `field` ("NAME.Text": the element NAME and the groups holding it).
	QSet<QString> changeObjects(const QString &field) const;
	bool fillMoves(const QString &object) const;

	// The pose of `object` (box = its design box) `t` seconds into `phase`, `clock` seconds after
	// the source started (Continuous).
	Pose pose(const QString &object, const QRectF &box, Phase phase, double t, double clock) const;
	// The pose during a change of `field`, `t` seconds after it started: out (old text) then in.
	Pose changePose(const QString &object, const QRectF &box, const QString &field, double t, double clock,
			bool *old) const;

private:
	using Track = QVector<Title::Motion>;
	using Board = QHash<QString, Track>; // object -> its animations
	static double length(const Board &board);
	void collect(const QVector<Title::Element> &elements, const QStringList &parents);
	Board changeBoard(const QHash<QString, Board> &boards, const QString &field) const;
	void apply(Pose *pose, const Title::Motion &m, const QRectF &box, double progress) const;
	void applyContinuous(Pose *pose, const QString &object, double clock) const;
	Pose play(const QString &object, const QRectF &box, const Board &board, bool entering, double t,
		  double clock) const;

	Pose compose(const QString &object, const QRectF &box, const Board &board, bool entering, double t,
		     double clock) const;
	QHash<QString, QRectF> groupBoxes;
	QSizeF canvas;
	QSet<QString> objects;
	QSet<QString> cubes; // elements with GT Geometry Type="Cube"
	Board in, out, continuous;
	QHash<QString, Board> changeOut, changeIn; // element -> {itself: its change animations}
	QHash<QString, QStringList> holders;       // element -> it and the groups holding it
};

// Easing curves: sine, quad, cubic, quart, quint, expo, circ, back, bounce, elastic + In / Out /
// InOut ("cubicOut"); empty or anything else is linear.
double ease(const QString &name, double t);
// The names above, for the Designer.
QStringList easings();

} // namespace TitleAnim
