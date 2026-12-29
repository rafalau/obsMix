// Title Designer panels (docs/14): the selected item's properties and its animations.
#include "TitleDesignerPanels.hpp"

#include "FontStyleBox.hpp"
#include "Icons.hpp"
#include "TitleAnim.hpp"
#include "TitleCanvas.hpp"
#include "TitleDesigner.hpp"

#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QButtonGroup>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <cmath>

namespace {

constexpr double Pi = 3.14159265358979323846;

bool isShape(const Title::Element &e)
{
	return e.kind == Title::Element::Rectangle || e.kind == Title::Element::Ellipse ||
	       e.kind == Title::Element::Triangle || e.kind == Title::Element::RightTriangle;
}

bool hasFill(const Title::Element &e)
{
	return isShape(e) || e.kind == Title::Element::Text;
}

void setSwatch(QPushButton *b, const QColor &c)
{
	b->setText(c.alpha() == 255 ? c.name().toUpper() : c.name(QColor::HexArgb).toUpper());
	b->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid #56616C; }")
				 .arg(c.name(QColor::HexArgb), c.lightness() > 140 && c.alpha() > 100 ? "#000000" : "#FFFFFF"));
}

// Gradient direction as an angle (0 = left to right, 90 = top to bottom) and back.
double gradientAngle(const Title::Brush &b)
{
	return std::atan2(b.end.y() - b.start.y(), b.end.x() - b.start.x()) * 180.0 / Pi;
}

void setGradientAngle(Title::Brush &b, double degrees)
{
	const double a = degrees * Pi / 180.0;
	const QPointF d(std::cos(a) / 2.0, std::sin(a) / 2.0);
	b.start = QPointF(0.5, 0.5) - d;
	b.end = QPointF(0.5, 0.5) + d;
}

QColor secondColour(const Title::Brush &b)
{
	return b.stops.size() > 1 ? b.stops.last().color : QColor(Qt::black);
}

// --- effect names ----------------------------------------------------------------------------

struct EffectName {
	const char *key;
	const char *label;
};
const EffectName MoveEffects[] = {{"fade", QT_TRANSLATE_NOOP("TitleDesigner", "Fade")},
				  {"slide", QT_TRANSLATE_NOOP("TitleDesigner", "Slide")},
				  {"zoom", QT_TRANSLATE_NOOP("TitleDesigner", "Zoom")},
				  {"grow", QT_TRANSLATE_NOOP("TitleDesigner", "Grow")},
				  {"wipe", QT_TRANSLATE_NOOP("TitleDesigner", "Wipe")},
				  {"rotate", QT_TRANSLATE_NOOP("TitleDesigner", "Rotate")}};
const EffectName LoopEffects[] = {{"spin", QT_TRANSLATE_NOOP("TitleDesigner", "Spin (like a coin)")},
				  {"scroll", QT_TRANSLATE_NOOP("TitleDesigner", "Moving gradient")},
				  {"blink", QT_TRANSLATE_NOOP("TitleDesigner", "Blink")},
				  {"pulse", QT_TRANSLATE_NOOP("TitleDesigner", "Pulse")}};

QString effectLabel(const QString &key)
{
	for (const EffectName &e : MoveEffects)
		if (key == QLatin1String(e.key))
			return QCoreApplication::translate("TitleDesigner", e.label);
	for (const EffectName &e : LoopEffects)
		if (key == QLatin1String(e.key))
			return QCoreApplication::translate("TitleDesigner", e.label);
	return key;
}

QString easingLabel(const QString &key)
{
	if (key.isEmpty() || key == QLatin1String("linear"))
		return QCoreApplication::translate("TitleDesigner", "Steady (linear)");
	static const char *kinds[] = {"sine", "quad", "cubic", "quart", "quint", "expo", "circ", "back", "bounce", "elastic"};
	static const char *names[] = {QT_TRANSLATE_NOOP("TitleDesigner", "Gentle"), QT_TRANSLATE_NOOP("TitleDesigner", "Soft"),
				      QT_TRANSLATE_NOOP("TitleDesigner", "Smooth"), QT_TRANSLATE_NOOP("TitleDesigner", "Strong"),
				      QT_TRANSLATE_NOOP("TitleDesigner", "Stronger"), QT_TRANSLATE_NOOP("TitleDesigner", "Sharp"),
				      QT_TRANSLATE_NOOP("TitleDesigner", "Circular"), QT_TRANSLATE_NOOP("TitleDesigner", "Overshoot"),
				      QT_TRANSLATE_NOOP("TitleDesigner", "Bounce"), QT_TRANSLATE_NOOP("TitleDesigner", "Elastic")};
	for (int i = 0; i < 10; i++) {
		const QLatin1String k(kinds[i]);
		if (!key.startsWith(k))
			continue;
		const QString mode = key.mid(k.size());
		const QString how = mode == QLatin1String("In")	   ? QCoreApplication::translate("TitleDesigner", "speeds up")
				    : mode == QLatin1String("Out") ? QCoreApplication::translate("TitleDesigner", "slows down")
								   : QCoreApplication::translate("TitleDesigner", "speeds up, slows down");
		return QStringLiteral("%1 · %2").arg(QCoreApplication::translate("TitleDesigner", names[i]), how);
	}
	return key;
}

QString directionLabel(const QString &d)
{
	if (d == QLatin1String("right"))
		return QCoreApplication::translate("TitleDesigner", "Right");
	if (d == QLatin1String("up"))
		return QCoreApplication::translate("TitleDesigner", "Up");
	if (d == QLatin1String("down"))
		return QCoreApplication::translate("TitleDesigner", "Down");
	return QCoreApplication::translate("TitleDesigner", "Left");
}

bool usesDirection(const QString &effect)
{
	return effect == QLatin1String("slide") || effect == QLatin1String("grow") || effect == QLatin1String("wipe");
}

QString motionText(const Title::Motion &m)
{
	QString t = effectLabel(m.effect);
	if (usesDirection(m.effect))
		t += QStringLiteral(" ") + directionLabel(m.direction).toLower();
	if (m.speed > 0.0)
		return t + QStringLiteral("  ·  %1 /s").arg(m.speed);
	return t + QStringLiteral("  ·  %1 s → %2 s").arg(m.delay, 0, 'f', 2).arg(m.delay + m.duration, 0, 'f', 2);
}

} // namespace

// --- Timeline --------------------------------------------------------------------------------

// Every item animated in the phase shown, one row each: a bar from its start to its end. A click on
// a row selects that item; a line follows the preview.
class TitleTimeline : public QWidget {
public:
	TitleTimeline(TitleDesigner *designer, QWidget *parent) : QWidget(parent), designer(designer)
	{
		setMinimumHeight(90);
	}
	void setPhase(const QString &key)
	{
		phase = key;
		update();
	}
	void setPlayhead(double seconds)
	{
		playhead = seconds;
		update();
	}

protected:
	struct Row {
		QString name;
		ElementPath path;
		QVector<Title::Motion> motions;
	};
	QVector<Row> rows() const
	{
		QVector<Row> out;
		std::function<void(const QVector<Title::Element> &, const ElementPath &)> walk =
			[&](const QVector<Title::Element> &list, const ElementPath &base) {
				for (int i = 0; i < list.size(); i++) {
					ElementPath path = base;
					path << i;
					const Title::Animations &a = list[i].animations;
					const QVector<Title::Motion> &m = phase == QLatin1String("out")		? a.out
									  : phase == QLatin1String("loop")	? a.loop
									  : phase == QLatin1String("changeOut") ? a.changeOut
									  : phase == QLatin1String("changeIn")	? a.changeIn
														: a.in;
					if (!m.isEmpty())
						out.push_back({list[i].name, path, m});
					walk(list[i].children, path);
				}
			};
		walk(designer->document().elements, {});
		return out;
	}
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		QFont small = font();
		small.setPixelSize(11);
		p.setFont(small);
		p.fillRect(rect(), QColor(0x16, 0x18, 0x1D));
		const QVector<Row> list = rows();
		p.setPen(QColor(0x9A, 0xA5, 0xB1));
		if (list.isEmpty()) {
			p.drawText(rect(), Qt::AlignCenter, phase == QLatin1String("loop") ? tr("Nothing loops") : tr("Nothing animates here yet"));
			return;
		}
		double length = 1.0;
		for (const Row &r : list)
			for (const Title::Motion &m : r.motions)
				length = std::max(length, m.delay + m.duration);
		const int names = 110, rowH = std::clamp((height() - 18) / int(list.size()), 13, 22);
		const double px = (width() - names - 30) / length;
		// Seconds along the top.
		for (int s = 0; s <= int(length); s++) {
			const double x = names + s * px;
			p.setPen(QColor(0x56, 0x5D, 0x6E));
			p.drawLine(QPointF(x, 14), QPointF(x, height()));
			p.setPen(QColor(0x9A, 0xA5, 0xB1));
			p.drawText(QPointF(x + 2, 11), QStringLiteral("%1 s").arg(s));
		}
		const ElementPath selected = designer->selection();
		for (int i = 0; i < list.size(); i++) {
			const Row &r = list[i];
			const int y = 16 + i * rowH;
			if (r.path == selected)
				p.fillRect(QRect(0, y, width(), rowH), QColor(0x4B, 0x3A, 0x99));
			p.setPen(Qt::white);
			p.drawText(QRect(4, y, names - 8, rowH), Qt::AlignVCenter | Qt::AlignLeft,
				   p.fontMetrics().elidedText(r.name, Qt::ElideRight, names - 8));
			for (const Title::Motion &m : r.motions) {
				const bool loop = phase == QLatin1String("loop");
				const QRectF bar(names + (loop ? 0.0 : m.delay) * px, y + 3, std::max(3.0, (loop ? length : m.duration) * px), rowH - 6);
				p.fillRect(bar, QColor(0xFF, 0x8C, 0x00, 170));
			}
		}
		if (playhead >= 0.0) {
			const double x = names + playhead * px;
			p.setPen(QPen(QColor(0xFF, 0x3D, 0xB0), 2));
			p.drawLine(QPointF(x, 14), QPointF(x, height()));
		}
	}
	void mousePressEvent(QMouseEvent *event) override
	{
		const QVector<Row> list = rows();
		const int rowH = list.isEmpty() ? 0 : std::clamp((height() - 18) / int(list.size()), 13, 22);
		const int i = rowH ? int((event->position().y() - 16) / rowH) : -1;
		if (i >= 0 && i < list.size())
			designer->select(list[i].path);
	}

private:
	TitleDesigner *designer;
	QString phase = QStringLiteral("in");
	double playhead = -1.0;
};

// --- Properties ------------------------------------------------------------------------------

TitleProperties::TitleProperties(TitleDesigner *owner) : designer(owner)
{
	setWidgetResizable(true);
	setFrameShape(QFrame::NoFrame);
	page = new QWidget;
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(8, 8, 8, 8);
	nothing = new QLabel(tr("Select an item on the title or in Layers, or add one with the buttons on the left."), page);
	nothing->setWordWrap(true);
	l->addWidget(nothing);

	auto any = [](const Title::Element &) { return true; };
	QWidget *general = section(tr("Item"), any);
	{
		auto *name = new QLineEdit(general);
		static_cast<QFormLayout *>(general->layout())->addRow(tr("Name"), name);
		connect(name, &QLineEdit::editingFinished, this, [this, name] {
			const Title::Element *e = this->designer->selected();
			const QString wanted = name->text().trimmed();
			if (!e || wanted.isEmpty() || wanted == e->name)
				return;
			// Names must be different (fields and data sources find items by name).
			const QString unique = TitleModel::find(this->designer->document(), wanted).isEmpty()
						       ? wanted
						       : this->designer->uniqueName(wanted);
			this->designer->changeSelected([unique](Title::Element &x) { x.name = unique; });
		});
		loaders << [name](const Title::Element &e) { name->setText(e.name); };
	}
	QWidget *place = section(tr("Position and size"), any);
	number(place, tr("X"), -20000, 20000, 0, [](const Title::Element &e) { return e.rect.x(); },
	       [](Title::Element &e, double v) { TitleModel::move(e, v - e.rect.x(), 0); });
	number(place, tr("Y"), -20000, 20000, 0, [](const Title::Element &e) { return e.rect.y(); },
	       [](Title::Element &e, double v) { TitleModel::move(e, 0, v - e.rect.y()); });
	number(place, tr("Width"), 1, 20000, 0, [](const Title::Element &e) { return e.rect.width(); },
	       [](Title::Element &e, double v) { e.rect.setWidth(v); });
	number(place, tr("Height"), 1, 20000, 0, [](const Title::Element &e) { return e.rect.height(); },
	       [](Title::Element &e, double v) { e.rect.setHeight(v); });
	QWidget *look = section(tr("Look"), any);
	number(look, tr("Opacity (%)"), 0, 100, 0, [](const Title::Element &e) { return e.opacity * 100.0; },
	       [](Title::Element &e, double v) { e.opacity = v / 100.0; });
	number(look, tr("Rotation (°)"), -180, 180, 1, [](const Title::Element &e) { return e.rotation; },
	       [](Title::Element &e, double v) { e.rotation = v; });

	// Text
	QWidget *textSection = section(tr("Text"), [](const Title::Element &e) {
		return e.kind == Title::Element::Text || e.kind == Title::Element::QRCode;
	});
	{
		auto *form = static_cast<QFormLayout *>(textSection->layout());
		text = new QPlainTextEdit(textSection);
		text->setFixedHeight(70);
		form->addRow(text);
		connect(text, &QPlainTextEdit::textChanged, this, [this] {
			if (!loading)
				this->designer->changeSelected([v = text->toPlainText()](Title::Element &e) { e.text = v; }, QStringLiteral("text"));
		});
		loaders << [this](const Title::Element &e) {
			if (text->toPlainText() != e.text)
				text->setPlainText(e.text);
		};
	}
	QWidget *font = section(tr("Font"), [](const Title::Element &e) { return e.kind == Title::Element::Text; });
	{
		auto *form = static_cast<QFormLayout *>(font->layout());
		auto *family = new QFontComboBox(font);
		form->addRow(tr("Font"), family);
		connect(family, &QFontComboBox::currentFontChanged, this, [this](const QFont &f) {
			if (!loading)
				designer->changeSelected([f](Title::Element &e) {
					e.fontFamily = f.family();
					if (!FontStyleBox::has(e.fontFamily, e.fontStyle))
						e.fontStyle.clear();
				});
		});
		loaders << [family](const Title::Element &e) { family->setCurrentFont(QFont(e.fontFamily)); };
		auto *style = new FontStyleBox(font);
		form->addRow(tr("Style"), style);
		connect(style, &FontStyleBox::styleChosen, this, [this](const QString &name, int weight, bool italic) {
			if (!loading)
				designer->changeSelected([name, weight, italic](Title::Element &e) {
					e.fontStyle = name;
					e.fontWeight = weight;
					e.italic = italic;
				});
		});
		loaders << [style](const Title::Element &e) { style->show(e.fontFamily, e.fontStyle, e.fontWeight, e.italic); };
		number(font, tr("Size"), 4, 1000, 0, [](const Title::Element &e) { return e.fontSize; },
		       [](Title::Element &e, double v) { e.fontSize = v; });
		number(font, tr("Letter spacing"), -200, 1000, 1, [](const Title::Element &e) { return e.letterSpacing; },
		       [](Title::Element &e, double v) { e.letterSpacing = v; });
		auto check = [this, form, font](const QString &label, std::function<bool(const Title::Element &)> get,
					       std::function<void(Title::Element &, bool)> set) {
			auto *box = new QCheckBox(label, font);
			form->addRow(QString(), box);
			connect(box, &QCheckBox::toggled, this, [this, set](bool on) {
				if (!loading)
					designer->changeSelected([set, on](Title::Element &e) { set(e, on); });
			});
			loaders << [box, get](const Title::Element &e) { box->setChecked(get(e)); };
		};
		check(tr("Bold"), [](const Title::Element &e) { return e.fontWeight >= 600; },
		      [](Title::Element &e, bool on) {
			      e.fontWeight = on ? 700 : 400;
			      e.fontStyle.clear();
		      });
		check(tr("Italic"), [](const Title::Element &e) { return e.italic; }, [](Title::Element &e, bool on) {
			      e.italic = on;
			      e.fontStyle.clear();
		      });
		check(tr("UPPERCASE"), [](const Title::Element &e) { return e.uppercase; },
		      [](Title::Element &e, bool on) { e.uppercase = on; });
		check(tr("Shrink to fit the box"), [](const Title::Element &e) { return e.shrink; },
		      [](Title::Element &e, bool on) { e.shrink = on; });
		check(tr("Wrap long lines"), [](const Title::Element &e) { return e.wrap; }, [](Title::Element &e, bool on) { e.wrap = on; });
		auto *h = new QComboBox(font);
		h->addItems({tr("Left"), tr("Centre"), tr("Right")});
		form->addRow(tr("Across"), h);
		connect(h, &QComboBox::currentIndexChanged, this, [this](int i) {
			if (!loading)
				designer->changeSelected([i](Title::Element &e) {
					const Qt::Alignment v = e.align & Qt::AlignVertical_Mask;
					e.align = v | (i == 0 ? Qt::AlignLeft : i == 1 ? Qt::AlignHCenter : Qt::AlignRight);
				});
		});
		loaders << [h](const Title::Element &e) {
			h->setCurrentIndex(e.align & Qt::AlignHCenter ? 1 : e.align & Qt::AlignRight ? 2 : 0);
		};
		auto *v = new QComboBox(font);
		v->addItems({tr("Top"), tr("Middle"), tr("Bottom")});
		form->addRow(tr("Up / down"), v);
		connect(v, &QComboBox::currentIndexChanged, this, [this](int i) {
			if (!loading)
				designer->changeSelected([i](Title::Element &e) {
					const Qt::Alignment hz = e.align & Qt::AlignHorizontal_Mask;
					e.align = hz | (i == 0 ? Qt::AlignTop : i == 1 ? Qt::AlignVCenter : Qt::AlignBottom);
				});
		});
		loaders << [v](const Title::Element &e) {
			v->setCurrentIndex(e.align & Qt::AlignVCenter ? 1 : e.align & Qt::AlignBottom ? 2 : 0);
		};
	}

	addTickerSection();

	// Fill
	QWidget *fill = section(tr("Fill"), hasFill);
	{
		auto *form = static_cast<QFormLayout *>(fill->layout());
		auto *kind = new QComboBox(fill);
		kind->addItems({tr("None"), tr("Colour"), tr("Gradient")});
		form->addRow(tr("Fill"), kind);
		connect(kind, &QComboBox::currentIndexChanged, this, [this](int i) {
			if (loading)
				return;
			designer->changeSelected([i](Title::Element &e) {
				Title::Brush &b = e.fill;
				const QColor first = b.kind == Title::Brush::Solid ? b.color
						     : b.stops.isEmpty()	   ? QColor(0x4B, 0x3A, 0x99)
										   : b.stops.first().color;
				if (i == 0) {
					b.kind = Title::Brush::None;
				} else if (i == 1) {
					b.kind = Title::Brush::Solid;
					b.color = first;
				} else {
					const QColor second = secondColour(b);
					b.kind = Title::Brush::Linear;
					b.stops = {{0.0, first}, {1.0, second}};
					setGradientAngle(b, 0.0);
				}
			});
		});
		loaders << [kind](const Title::Element &e) {
			kind->setCurrentIndex(e.fill.kind == Title::Brush::None ? 0 : e.fill.kind == Title::Brush::Solid ? 1 : 2);
		};
		colour(fill, tr("Colour"),
		       [](const Title::Element &e) {
			       return e.fill.kind == Title::Brush::Solid ? e.fill.color
				      : e.fill.stops.isEmpty()		  ? QColor(Qt::white)
									  : e.fill.stops.first().color;
		       },
		       [](Title::Element &e, const QColor &c) {
			       if (e.fill.kind == Title::Brush::Linear || e.fill.kind == Title::Brush::Radial) {
				       if (!e.fill.stops.isEmpty())
					       e.fill.stops.first().color = c;
			       } else {
				       e.fill.kind = Title::Brush::Solid;
				       e.fill.color = c;
			       }
		       });
		QPushButton *second = colour(fill, tr("Second colour"), [](const Title::Element &e) { return secondColour(e.fill); },
		       [](Title::Element &e, const QColor &c) {
			       if (e.fill.kind != Title::Brush::Linear && e.fill.kind != Title::Brush::Radial) {
				       const QColor first = e.fill.kind == Title::Brush::Solid ? e.fill.color : QColor(Qt::white);
				       e.fill.kind = Title::Brush::Linear;
				       e.fill.stops = {{0.0, first}, {1.0, c}};
				       setGradientAngle(e.fill, 0.0);
			       } else if (e.fill.stops.size() > 1) {
				       e.fill.stops.last().color = c;
			       }
		       });
		QDoubleSpinBox *angle =
			number(fill, tr("Gradient angle (°)"), -180, 180, 0, [](const Title::Element &e) { return gradientAngle(e.fill); },
			       [](Title::Element &e, double v) { setGradientAngle(e.fill, v); });
		// The second colour and the angle only for a gradient.
		loaders << [form, second, angle](const Title::Element &e) {
			const bool gradient = e.fill.kind == Title::Brush::Linear || e.fill.kind == Title::Brush::Radial;
			form->setRowVisible(second, gradient);
			form->setRowVisible(angle, gradient);
		};
	}
	QWidget *border = section(tr("Border"), hasFill);
	{
		number(border, tr("Width"), 0, 200, 1, [](const Title::Element &e) { return e.strokeWidth; },
		       [](Title::Element &e, double v) {
			       e.strokeWidth = v;
			       if (v > 0 && e.stroke.kind == Title::Brush::None) {
				       e.stroke.kind = Title::Brush::Solid;
				       e.stroke.color = Qt::white;
			       }
		       });
		colour(border, tr("Colour"), [](const Title::Element &e) { return e.stroke.kind == Title::Brush::Solid ? e.stroke.color : QColor(Qt::white); },
		       [](Title::Element &e, const QColor &c) {
			       e.stroke.kind = Title::Brush::Solid;
			       e.stroke.color = c;
		       });
		// Outside: the whole width around the letters / shape (else centred on the edge, half over it).
		auto *outside = new QCheckBox(tr("Outside"), border);
		static_cast<QFormLayout *>(border->layout())->addRow(QString(), outside);
		connect(outside, &QCheckBox::toggled, this, [this](bool v) {
			if (!loading)
				designer->changeSelected([v](Title::Element &e) { e.strokeOutside = v; });
		});
		loaders << [outside](const Title::Element &e) { outside->setChecked(e.strokeOutside); };
	}
	QWidget *corners = section(tr("Corners"), [](const Title::Element &e) { return e.kind == Title::Element::Rectangle; });
	number(corners, tr("Rounded (px)"), 0, 2000, 0, [](const Title::Element &e) { return e.radius.width(); },
	       [](Title::Element &e, double v) { e.radius = QSizeF(v, v); });
	QWidget *shadow = section(tr("Shadow"), [](const Title::Element &e) { return e.kind != Title::Element::Group; });
	{
		auto *form = static_cast<QFormLayout *>(shadow->layout());
		auto *on = new QCheckBox(tr("Shadow"), shadow);
		form->addRow(QString(), on);
		connect(on, &QCheckBox::toggled, this, [this](bool v) {
			if (!loading)
				designer->changeSelected([v](Title::Element &e) {
					e.shadow.enabled = v;
					if (v && e.shadow.blur == 0.0 && e.shadow.offset.isNull()) {
						e.shadow.blur = 6;
						e.shadow.offset = QPointF(4, 4);
					}
				});
		});
		loaders << [on](const Title::Element &e) { on->setChecked(e.shadow.enabled); };
		QWidget *rows[] = {
			colour(shadow, tr("Colour"), [](const Title::Element &e) { return e.shadow.color; },
			       [](Title::Element &e, const QColor &c) { e.shadow.color = c; }),
			number(shadow, tr("Blur"), 0, 100, 0, [](const Title::Element &e) { return e.shadow.blur; },
			       [](Title::Element &e, double v) { e.shadow.blur = v; }),
			number(shadow, tr("Offset X"), -200, 200, 0, [](const Title::Element &e) { return e.shadow.offset.x(); },
			       [](Title::Element &e, double v) { e.shadow.offset.setX(v); }),
			number(shadow, tr("Offset Y"), -200, 200, 0, [](const Title::Element &e) { return e.shadow.offset.y(); },
			       [](Title::Element &e, double v) { e.shadow.offset.setY(v); })};
		loaders << [form, rows](const Title::Element &e) {
			for (QWidget *w : rows)
				form->setRowVisible(w, e.shadow.enabled);
		};
	}
	QWidget *image = section(tr("Image"), [](const Title::Element &e) { return e.kind == Title::Element::Image; });
	{
		auto *form = static_cast<QFormLayout *>(image->layout());
		auto *stretch = new QCheckBox(tr("Stretch to the box (else keep its shape)"), image);
		form->addRow(QString(), stretch);
		connect(stretch, &QCheckBox::toggled, this, [this](bool v) {
			if (!loading)
				designer->changeSelected([v](Title::Element &e) { e.stretch = v; });
		});
		loaders << [stretch](const Title::Element &e) { stretch->setChecked(e.stretch); };
	}
	l->addStretch();
	setWidget(page);

	connect(designer, &TitleDesigner::selectionChanged, this, &TitleProperties::rebuild);
	connect(designer, &TitleDesigner::documentChanged, this, &TitleProperties::reload);
	rebuild();
}

QWidget *TitleProperties::section(const QString &title, std::function<bool(const Title::Element &)> shownFor)
{
	auto *box = new QWidget(page);
	auto *form = new QFormLayout(box);
	form->setContentsMargins(0, 0, 0, 6);
	form->setLabelAlignment(Qt::AlignRight);
	auto *heading = new QLabel(title, box);
	heading->setObjectName("section");
	form->addRow(heading);
	page->layout()->addWidget(box);
	sections.push_back({box, std::move(shownFor)});
	return box;
}

QDoubleSpinBox *TitleProperties::number(QWidget *section, const QString &label, double min, double max, int decimals,
					std::function<double(const Title::Element &)> get,
					std::function<void(Title::Element &, double)> set)
{
	auto *box = new QDoubleSpinBox(section);
	box->setRange(min, max);
	box->setDecimals(decimals);
	box->setKeyboardTracking(false);
	static_cast<QFormLayout *>(section->layout())->addRow(label, box);
	const QString key = QStringLiteral("number%1").arg(seq++);
	connect(box, &QDoubleSpinBox::valueChanged, this, [this, set, key](double v) {
		if (!loading)
			designer->changeSelected([set, v](Title::Element &e) { set(e, v); }, key);
	});
	loaders << [box, get](const Title::Element &e) { box->setValue(get(e)); };
	return box;
}

QPushButton *TitleProperties::colour(QWidget *section, const QString &label, std::function<QColor(const Title::Element &)> get,
				     std::function<void(Title::Element &, const QColor &)> set)
{
	auto *b = new QPushButton(section);
	b->setFocusPolicy(Qt::NoFocus);
	static_cast<QFormLayout *>(section->layout())->addRow(label, b);
	connect(b, &QPushButton::clicked, this, [this, get, set, label] {
		const Title::Element *e = designer->selected();
		if (!e)
			return;
		const QColor c = QColorDialog::getColor(get(*e), this, label, QColorDialog::ShowAlphaChannel);
		if (c.isValid())
			designer->changeSelected([set, c](Title::Element &x) { set(x, c); });
	});
	loaders << [b, get](const Title::Element &e) { setSwatch(b, get(e)); };
	return b;
}

void TitleProperties::rebuild()
{
	const Title::Element *e = designer->selected();
	nothing->setVisible(!e);
	for (const auto &[box, shown] : sections)
		box->setVisible(e && shown(*e));
	designer->endMerge();
	reload();
}

void TitleProperties::reload()
{
	const Title::Element *e = designer->selected();
	if (!e)
		return;
	loading = true;
	for (const auto &load : loaders)
		load(*e);
	loading = false;
}

void TitleProperties::focusText()
{
	text->setFocus();
	text->selectAll();
}

// --- Animation -------------------------------------------------------------------------------

namespace {
const char *const PhaseKeys[] = {"in", "out", "loop", "changeOut", "changeIn"};
}

TitleAnimationPanel::TitleAnimationPanel(TitleDesigner *owner, TitleCanvas *view) : designer(owner), canvas(view)
{
	// Like a timeline panel: phases and effects | the chosen effect | the whole title in time.
	auto *outer = new QHBoxLayout(this);
	outer->setContentsMargins(8, 6, 8, 6);
	outer->setSpacing(12);
	auto *left = new QWidget(this);
	left->setFixedWidth(400);
	auto *l = new QVBoxLayout(left);
	l->setContentsMargins(0, 0, 0, 0);
	outer->addWidget(left);
	heading = new QLabel(this);
	heading->setWordWrap(true);
	l->addWidget(heading);

	// Phases
	auto *row = new QHBoxLayout;
	row->setSpacing(2);
	phases = new QButtonGroup(this);
	const QString names[] = {tr("In"), tr("Out"), tr("Loop"), tr("Change: old"), tr("Change: new")};
	for (int i = 0; i < 5; i++) {
		auto *b = new QPushButton(names[i], this);
		b->setCheckable(true);
		b->setFocusPolicy(Qt::NoFocus);
		phases->addButton(b, i);
		row->addWidget(b);
	}
	phases->button(0)->setChecked(true);
	l->addLayout(row);
	auto *explain = new QLabel(this);
	explain->setWordWrap(true);
	explain->setObjectName("section");
	l->addWidget(explain);

	// Effects of the phase
	motions = new QListWidget(this);
	l->addWidget(motions, 1);
	auto *buttons = new QHBoxLayout;
	addButton = new QPushButton(Icons::icon(Icons::Glyph::Plus), tr("Add"), this);
	removeButton = new QPushButton(Icons::icon(Icons::Glyph::Trash), tr("Remove"), this);
	auto *presets = new QPushButton(tr("Ready-made..."), this);
	auto *playButton = new QPushButton(Icons::icon(Icons::Glyph::Play), tr("Play"), this);
	for (QPushButton *b : {addButton, removeButton, presets, playButton}) {
		b->setFocusPolicy(Qt::NoFocus);
		b->setIconSize(QSize(14, 14));
		buttons->addWidget(b);
	}
	l->addLayout(buttons);

	// The chosen effect
	editor = new QWidget(this);
	editor->setFixedWidth(330);
	auto *grid = new QGridLayout(editor);
	grid->setContentsMargins(0, 4, 0, 0);
	effect = new QComboBox(editor);
	direction = new QComboBox(editor);
	for (const char *d : {"left", "right", "up", "down"})
		direction->addItem(directionLabel(QLatin1String(d)), QLatin1String(d));
	delay = new QDoubleSpinBox(editor);
	duration = new QDoubleSpinBox(editor);
	for (QDoubleSpinBox *s : {delay, duration}) {
		s->setRange(0.0, 60.0);
		s->setDecimals(2);
		s->setSingleStep(0.1);
		s->setSuffix(QStringLiteral(" s"));
		s->setKeyboardTracking(false);
	}
	easing = new QComboBox(editor);
	for (const QString &e : TitleAnim::easings())
		easing->addItem(easingLabel(e), e);
	amountLabel = new QLabel(editor);
	amount = new QDoubleSpinBox(editor);
	amount->setRange(-10000, 10000);
	amount->setKeyboardTracking(false);
	speedLabel = new QLabel(tr("Times per second"), editor);
	speed = new QDoubleSpinBox(editor);
	speed->setRange(0.0, 20.0);
	speed->setDecimals(2);
	speed->setSingleStep(0.1);
	speed->setKeyboardTracking(false);
	int r = 0;
	grid->addWidget(new QLabel(tr("Effect"), editor), r, 0);
	grid->addWidget(effect, r++, 1);
	directionTitle = new QLabel(tr("Direction"), editor);
	grid->addWidget(directionTitle, r, 0);
	grid->addWidget(direction, r++, 1);
	grid->addWidget(new QLabel(tr("Starts after"), editor), r, 0);
	grid->addWidget(delay, r++, 1);
	grid->addWidget(new QLabel(tr("Lasts"), editor), r, 0);
	grid->addWidget(duration, r++, 1);
	grid->addWidget(new QLabel(tr("Movement"), editor), r, 0);
	grid->addWidget(easing, r++, 1);
	grid->addWidget(amountLabel, r, 0);
	grid->addWidget(amount, r++, 1);
	grid->addWidget(speedLabel, r, 0);
	grid->addWidget(speed, r++, 1);
	grid->setColumnStretch(1, 1);
	grid->setRowStretch(r, 1);
	outer->addWidget(editor);
	auto *noEffect = new QLabel(tr("Choose an effect in the list, or Add one."), this);
	noEffect->setObjectName("section");
	noEffect->setFixedWidth(330);
	noEffect->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	outer->addWidget(noEffect);
	connect(this, &TitleAnimationPanel::effectShown, noEffect, [noEffect](bool shown) { noEffect->setVisible(!shown); });

	auto *right = new QVBoxLayout;
	auto *timelineHeading = new QLabel(tr("The whole title in this phase  ·  click a row to select its item"), this);
	timelineHeading->setObjectName("section");
	right->addWidget(timelineHeading);
	timeline = new TitleTimeline(designer, this);
	right->addWidget(timeline, 1);
	outer->addLayout(right, 1);

	auto explainPhase = [this, explain] {
		static const char *texts[] = {
			QT_TR_NOOP("When the title goes on air. Several effects play together (e.g. Slide + Fade)."),
			QT_TR_NOOP("Before the title leaves the air (Overlay off)."),
			QT_TR_NOOP("All the time the title is on air."),
			QT_TR_NOOP("When a value inside this item changes: the old value leaves like this..."),
			QT_TR_NOOP("...and the new value comes in like this.")};
		explain->setText(tr(texts[phases->checkedId()]));
		timeline->setPhase(phaseKey());
	};
	connect(phases, &QButtonGroup::idClicked, this, [this, explainPhase] {
		explainPhase();
		reload();
	});
	explainPhase();
	// These buttons intentionally keep focus in the editor. Commit a pending spin-box
	// edit while the OLD phase is still selected, before toggling to another phase.
	connect(phases, &QButtonGroup::idPressed, this, [this] { commitEditor(); });

	connect(motions, &QListWidget::currentRowChanged, this, [this] { loadMotion(); });
	connect(addButton, &QPushButton::clicked, this, [this] {
		QMenu menu(this);
		const bool loop = phaseKey() == QLatin1String("loop");
		if (loop)
			for (const EffectName &e : LoopEffects)
				menu.addAction(effectLabel(QLatin1String(e.key)))->setData(QLatin1String(e.key));
		else
			for (const EffectName &e : MoveEffects)
				menu.addAction(effectLabel(QLatin1String(e.key)))->setData(QLatin1String(e.key));
		if (QAction *a = menu.exec(addButton->mapToGlobal(QPoint(0, addButton->height()))))
			addEffect(a->data().toString());
	});
	connect(removeButton, &QPushButton::clicked, this, [this] {
		const int row = motions->currentRow();
		if (row < 0)
			return;
		this->designer->changeSelected([this, row](Title::Element &e) {
			if (QVector<Title::Motion> *m = list(e); m && row < m->size())
				m->removeAt(row);
		});
	});
	connect(presets, &QPushButton::clicked, this, [this, presets] {
		QMenu menu(this);
		const QString names[] = {tr("Fade in and out"),
					 tr("Slide from the left"),
					 tr("Slide from the right"),
					 tr("Rise from below"),
					 tr("Pop (zoom with overshoot)"),
					 tr("Wipe"),
					 tr("Grow from the left"),
					 tr("Drop from above with a bounce"),
					 tr("No animation")};
		for (int i = 0; i < 9; i++)
			menu.addAction(names[i])->setData(i);
		menu.addSeparator();
		QAction *staggerAction = menu.addAction(tr("Give the items inside the same In / Out, one after another"));
		const Title::Element *e = this->designer->selected();
		staggerAction->setEnabled(e && e->kind == Title::Element::Group && !e->children.isEmpty());
		QAction *chosen = menu.exec(presets->mapToGlobal(QPoint(0, presets->height())));
		if (chosen == staggerAction)
			stagger();
		else if (chosen)
			applyPreset(chosen->data().toInt());
	});
	connect(playButton, &QPushButton::clicked, this, &TitleAnimationPanel::play);

	connect(effect, &QComboBox::currentIndexChanged, this, [this] {
		editMotion([v = effect->currentData().toString()](Title::Motion &m) { m.effect = v; }, QString());
	});
	connect(direction, &QComboBox::currentIndexChanged, this, [this] {
		editMotion([v = direction->currentData().toString()](Title::Motion &m) { m.direction = v; }, QString());
	});
	connect(easing, &QComboBox::currentIndexChanged, this, [this] {
		const QString v = easing->currentData().toString();
		editMotion([v](Title::Motion &m) { m.easing = v == QLatin1String("linear") ? QString() : v; }, QString());
	});
	connect(delay, &QDoubleSpinBox::valueChanged, this, [this](double v) {
		editMotion([v](Title::Motion &m) { m.delay = v; }, QStringLiteral("delay"));
	});
	connect(duration, &QDoubleSpinBox::valueChanged, this, [this](double v) {
		editMotion([v](Title::Motion &m) { m.duration = v; }, QStringLiteral("duration"));
	});
	connect(amount, &QDoubleSpinBox::valueChanged, this, [this](double v) {
		editMotion(
			[v](Title::Motion &m) {
				// Zoom and pulse are shown in %.
				m.amount = m.effect == QLatin1String("zoom") || m.effect == QLatin1String("pulse") ? v / 100.0 : v;
			},
			QStringLiteral("amount"));
	});
	connect(speed, &QDoubleSpinBox::valueChanged, this, [this](double v) {
		editMotion([v](Title::Motion &m) { m.speed = v; }, QStringLiteral("speed"));
	});

	connect(canvas, &TitleCanvas::previewTick, this, [this](const QString &phase, double t) {
		timeline->setPlayhead(phase == phaseKey() || (phase == QLatin1String("change") && phaseKey().startsWith(QLatin1String("change"))) ? t : -1.0);
	});
	connect(canvas, &TitleCanvas::previewStopped, this, [this] { timeline->setPlayhead(-1.0); });
	connect(designer, &TitleDesigner::selectionChanged, this, &TitleAnimationPanel::reload);
	connect(designer, &TitleDesigner::documentChanged, this, &TitleAnimationPanel::reload);
	reload();
}

QString TitleAnimationPanel::phaseKey() const
{
	return QLatin1String(PhaseKeys[std::clamp(phases->checkedId(), 0, 4)]);
}

QVector<Title::Motion> *TitleAnimationPanel::list(Title::Element &e) const
{
	switch (phases->checkedId()) {
	case 1:
		return &e.animations.out;
	case 2:
		return &e.animations.loop;
	case 3:
		return &e.animations.changeOut;
	case 4:
		return &e.animations.changeIn;
	default:
		return &e.animations.in;
	}
}

const QVector<Title::Motion> *TitleAnimationPanel::list(const Title::Element &e) const
{
	return list(const_cast<Title::Element &>(e));
}

void TitleAnimationPanel::reload()
{
	const Title::Element *e = designer->selected();
	QScopedValueRollback<bool> guard(loading, true);
	const QSignalBlocker block(motions);
	const int row = motions->currentRow();
	motions->clear();
	heading->setText(e ? tr("Animations of <b>%1</b>").arg(e->name.toHtmlEscaped())
			   : tr("Select an item to animate it."));
	if (e)
		for (const Title::Motion &m : *list(*e))
			motions->addItem(motionText(m));
	addButton->setEnabled(e);
	if (motions->count())
		motions->setCurrentRow(std::clamp(row, 0, motions->count() - 1));
	loading = false;
	removeButton->setEnabled(motions->currentRow() >= 0);
	timeline->update();
	loadMotion();
}

void TitleAnimationPanel::loadMotion()
{
	const Title::Element *e = designer->selected();
	const int row = motions->currentRow();
	const QVector<Title::Motion> *m = e ? list(*e) : nullptr;
	const bool has = m && row >= 0 && row < m->size();
	editor->setVisible(has);
	emit effectShown(has);
	removeButton->setEnabled(has);
	if (!has)
		return;
	const Title::Motion x = (*m)[row]; // controls may emit signals; keep a stable copy
	const bool loop = phaseKey() == QLatin1String("loop");
	QScopedValueRollback<bool> guard(loading, true);
	effect->clear();
	if (loop)
		for (const EffectName &n : LoopEffects)
			effect->addItem(effectLabel(QLatin1String(n.key)), QLatin1String(n.key));
	else
		for (const EffectName &n : MoveEffects)
			effect->addItem(effectLabel(QLatin1String(n.key)), QLatin1String(n.key));
	effect->setCurrentIndex(std::max(0, effect->findData(x.effect)));
	direction->setCurrentIndex(std::max(0, direction->findData(x.direction.isEmpty() ? QStringLiteral("left") : x.direction)));
	direction->setVisible(usesDirection(x.effect));
	directionTitle->setVisible(usesDirection(x.effect));
	delay->setValue(x.delay);
	duration->setValue(x.duration);
	easing->setCurrentIndex(std::max(0, easing->findData(x.easing.isEmpty() ? QStringLiteral("linear") : x.easing)));
	for (QWidget *w : {static_cast<QWidget *>(delay), static_cast<QWidget *>(duration), static_cast<QWidget *>(easing)})
		w->setEnabled(!loop);
	// What "amount" means for this effect.
	QString what;
	double value = x.amount;
	if (x.effect == QLatin1String("slide"))
		what = tr("Distance (px, 0 = from outside)");
	else if (x.effect == QLatin1String("zoom"))
		what = tr("Starts at size (%)"), value *= 100.0;
	else if (x.effect == QLatin1String("rotate"))
		what = tr("Turns (°, 0 = 90)");
	else if (x.effect == QLatin1String("pulse"))
		what = tr("Grows by (%)"), value *= 100.0;
	amountLabel->setText(what);
	amountLabel->setVisible(!what.isEmpty());
	amount->setVisible(!what.isEmpty());
	amount->setValue(value);
	speedLabel->setVisible(loop);
	speed->setVisible(loop);
	speed->setValue(x.speed);
	loading = false;
}

void TitleAnimationPanel::editMotion(const std::function<void(Title::Motion &)> &edit, const QString &key)
{
	if (loading)
		return;
	const int row = motions->currentRow();
	designer->changeSelected(
		[this, row, edit](Title::Element &e) {
			if (QVector<Title::Motion> *m = list(e); m && row >= 0 && row < m->size())
				edit((*m)[row]);
		},
		key.isEmpty() ? QString() : phaseKey() + key + QString::number(row));
}

void TitleAnimationPanel::addEffect(const QString &key)
{
	Title::Motion m;
	m.effect = key;
	if (key == QLatin1String("slide") || key == QLatin1String("grow") || key == QLatin1String("wipe"))
		m.direction = key == QLatin1String("slide") ? QStringLiteral("left") : QStringLiteral("right");
	if (phaseKey() == QLatin1String("in") || phaseKey() == QLatin1String("changeIn"))
		m.easing = QStringLiteral("cubicOut"); // arrives and settles
	else if (phaseKey() != QLatin1String("loop"))
		m.easing = QStringLiteral("cubicIn"); // leaves picking up speed
	if (key == QLatin1String("spin"))
		m.speed = 0.25;
	else if (key == QLatin1String("scroll") || key == QLatin1String("blink") || key == QLatin1String("pulse"))
		m.speed = 1.0;
	if (key == QLatin1String("pulse"))
		m.amount = 0.05;
	designer->changeSelected([this, m](Title::Element &e) {
		if (QVector<Title::Motion> *list = this->list(e))
			list->push_back(m);
	});
	motions->setCurrentRow(motions->count() - 1);
}

void TitleAnimationPanel::applyPreset(int preset)
{
	auto motion = [](const char *effect, const char *dir, double duration, const char *ease, double amount = 0.0) {
		Title::Motion m;
		m.effect = QLatin1String(effect);
		m.direction = QLatin1String(dir);
		m.duration = duration;
		m.easing = QLatin1String(ease);
		m.amount = amount;
		return m;
	};
	QVector<Title::Motion> in, out;
	switch (preset) {
	case 0:
		in = {motion("fade", "", 0.4, "")};
		out = {motion("fade", "", 0.4, "")};
		break;
	case 1:
		in = {motion("slide", "left", 0.6, "cubicOut"), motion("fade", "", 0.3, "")};
		out = {motion("slide", "left", 0.5, "cubicIn"), motion("fade", "", 0.5, "")};
		break;
	case 2:
		in = {motion("slide", "right", 0.6, "cubicOut"), motion("fade", "", 0.3, "")};
		out = {motion("slide", "right", 0.5, "cubicIn"), motion("fade", "", 0.5, "")};
		break;
	case 3:
		in = {motion("slide", "down", 0.5, "cubicOut", 60), motion("fade", "", 0.5, "")};
		out = {motion("slide", "down", 0.4, "cubicIn", 60), motion("fade", "", 0.4, "")};
		break;
	case 4:
		in = {motion("zoom", "", 0.5, "backOut"), motion("fade", "", 0.2, "")};
		out = {motion("zoom", "", 0.3, "backIn"), motion("fade", "", 0.3, "")};
		break;
	case 5:
		in = {motion("wipe", "right", 0.6, "cubicInOut")};
		out = {motion("wipe", "right", 0.5, "cubicInOut")};
		break;
	case 6:
		in = {motion("grow", "right", 0.6, "cubicOut")};
		out = {motion("grow", "right", 0.4, "cubicIn")};
		break;
	case 7:
		in = {motion("slide", "up", 0.8, "bounceOut")};
		out = {motion("slide", "up", 0.4, "cubicIn")};
		break;
	default:
		break;
	}
	designer->changeSelected([in, out](Title::Element &e) {
		e.animations.in = in;
		e.animations.out = out;
	});
}

// The group's In / Out given to each item inside it, 0.1 s apart (top of the list first), so they
// come in one after another; the group itself then stays still.
void TitleAnimationPanel::stagger()
{
	designer->changeSelected([](Title::Element &g) {
		QVector<Title::Motion> in = g.animations.in, out = g.animations.out;
		if (in.isEmpty())
			in = {Title::Motion{QStringLiteral("slide"), QStringLiteral("left"), 0.0, 0.5, QStringLiteral("cubicOut"), 0.0, 0.0},
			      Title::Motion{QStringLiteral("fade"), QString(), 0.0, 0.3, QString(), 0.0, 0.0}};
		if (out.isEmpty())
			out = {Title::Motion{QStringLiteral("fade"), QString(), 0.0, 0.3, QString(), 0.0, 0.0}};
		for (int i = 0; i < g.children.size(); i++) {
			const double step = 0.1 * (g.children.size() - 1 - i); // the front-most (last) item first
			QVector<Title::Motion> ci = in, co = out;
			for (Title::Motion &m : ci)
				m.delay += step;
			for (Title::Motion &m : co)
				m.delay += step;
			g.children[i].animations.in = ci;
			g.children[i].animations.out = co;
		}
		g.animations.in.clear();
		g.animations.out.clear();
	});
}

void TitleAnimationPanel::play()
{
	commitEditor();
	const QString key = phaseKey();
	if (key == QLatin1String("out"))
		canvas->playPreview(TitleCanvas::PreviewOut);
	else if (key == QLatin1String("loop"))
		canvas->playPreview(TitleCanvas::PreviewLoop);
	else if (key.startsWith(QLatin1String("change"))) {
		const Title::Element *e = designer->selected();
		// The change of a value inside the item: its own, or its first text.
		QString name = e ? e->name + (e->kind == Title::Element::Image ? QStringLiteral(".Source")
									       : QStringLiteral(".Text"))
				 : QString();
		if (e && e->kind == Title::Element::Group) {
			std::function<QString(const Title::Element &)> firstText = [&](const Title::Element &x) -> QString {
				for (const Title::Element &c : x.children) {
					if (c.kind == Title::Element::Text)
						return c.name;
					const QString inner = firstText(c);
					if (!inner.isEmpty())
						return inner;
				}
				return QString();
			};
			const QString inner = firstText(*e);
			if (!inner.isEmpty())
				name = inner + QStringLiteral(".Text");
		}
		if (e) {
			const QVector<Title::Motion> *m = list(*e);
			const int row = motions->currentRow();
			if (m && row >= 0 && row < m->size() && !(*m)[row].field.isEmpty()) {
				name = (*m)[row].field;
			}
		}
		canvas->playPreview(TitleCanvas::PreviewChange, name);
	} else {
		canvas->playPreview(TitleCanvas::PreviewIn);
	}
}

void TitleAnimationPanel::commitEditor()
{
	QWidget *focus = QApplication::focusWidget();
	for (QDoubleSpinBox *spin : {delay, duration, amount, speed}) {
		if (focus && (spin == focus || spin->isAncestorOf(focus))) {
			spin->interpretText();
			break;
		}
	}
}
