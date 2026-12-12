#include "TitleOptionsBar.hpp"

#include "FontStyleBox.hpp"
#include "Icons.hpp"
#include "TitleDesigner.hpp"

#include <QColorDialog>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

namespace {

Icons::Glyph kindGlyph(Title::Element::Kind kind)
{
	switch (kind) {
	case Title::Element::Text:
		return Icons::Glyph::TextTool;
	case Title::Element::Ellipse:
		return Icons::Glyph::Circle;
	case Title::Element::Triangle:
	case Title::Element::RightTriangle:
		return Icons::Glyph::TriangleShape;
	case Title::Element::Image:
		return Icons::Glyph::Image;
	case Title::Element::QRCode:
		return Icons::Glyph::QrCode;
	case Title::Element::Group:
		return Icons::Glyph::Folder;
	default:
		return Icons::Glyph::Square;
	}
}

void setSwatch(QPushButton *b, const QColor &c)
{
	b->setStyleSheet(QStringLiteral("QPushButton { background: %1; border: 1px solid #8A949E; min-width: 26px; max-width: 26px; "
					"min-height: 20px; max-height: 20px; padding: 0; }")
				 .arg(c.name(QColor::HexArgb)));
}

QColor fillColour(const Title::Element &e)
{
	if (e.fill.kind == Title::Brush::Solid)
		return e.fill.color;
	return e.fill.stops.isEmpty() ? QColor(Qt::white) : e.fill.stops.first().color;
}

void setFillColour(Title::Element &e, const QColor &c)
{
	if ((e.fill.kind == Title::Brush::Linear || e.fill.kind == Title::Brush::Radial) && !e.fill.stops.isEmpty()) {
		e.fill.stops.first().color = c;
	} else {
		e.fill.kind = Title::Brush::Solid;
		e.fill.color = c;
	}
}

} // namespace

TitleOptionsBar::TitleOptionsBar(TitleDesigner *owner) : designer(owner)
{
	setObjectName("options");
	// Always the same height, whatever is selected (a text's font box is taller than nothing):
	// otherwise the canvas under it jumps up and down at every click.
	setFixedHeight(38);
	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(8, 3, 8, 3);
	l->setSpacing(6);
	kindIcon = new QLabel(this);
	kindIcon->setFixedSize(20, 20);
	l->addWidget(kindIcon);
	name = new QLabel(this);
	name->setMinimumWidth(130);
	name->setStyleSheet(QStringLiteral("font-weight: 600;"));
	l->addWidget(name);

	geometry = new QWidget(this);
	auto *g = new QHBoxLayout(geometry);
	g->setContentsMargins(0, 0, 0, 0);
	g->setSpacing(4);
	l->addWidget(geometry);
	number(QStringLiteral("X"), -20000, 20000, [](const Title::Element &e) { return e.rect.x(); },
	       [](Title::Element &e, double v) { TitleModel::move(e, v - e.rect.x(), 0); }, geometry);
	number(QStringLiteral("Y"), -20000, 20000, [](const Title::Element &e) { return e.rect.y(); },
	       [](Title::Element &e, double v) { TitleModel::move(e, 0, v - e.rect.y()); }, geometry);
	number(QStringLiteral("W"), 1, 20000, [](const Title::Element &e) { return e.rect.width(); },
	       [](Title::Element &e, double v) { e.rect.setWidth(v); }, geometry);
	number(QStringLiteral("H"), 1, 20000, [](const Title::Element &e) { return e.rect.height(); },
	       [](Title::Element &e, double v) { e.rect.setHeight(v); }, geometry);
	number(QStringLiteral("°"), -180, 180, [](const Title::Element &e) { return e.rotation; },
	       [](Title::Element &e, double v) { e.rotation = v; }, geometry);

	// Text
	textGroup = new QWidget(this);
	auto *t = new QHBoxLayout(textGroup);
	t->setContentsMargins(10, 0, 0, 0);
	t->setSpacing(4);
	font = new QFontComboBox(textGroup);
	font->setMaximumWidth(200);
	t->addWidget(font);
	connect(font, &QFontComboBox::currentFontChanged, this, [this](const QFont &f) {
		if (!loading)
			designer->changeSelected([f](Title::Element &e) {
				e.fontFamily = f.family();
				if (!FontStyleBox::has(e.fontFamily, e.fontStyle))
					e.fontStyle.clear();
			});
	});
	loaders << [this](const Title::Element &e) { font->setCurrentFont(QFont(e.fontFamily)); };
	auto *style = new FontStyleBox(textGroup);
	style->setObjectName(QStringLiteral("fontStyle"));
	t->addWidget(style);
	connect(style, &FontStyleBox::styleChosen, this, [this](const QString &name, int weight, bool italic) {
		if (!loading)
			designer->changeSelected([name, weight, italic](Title::Element &e) {
				e.fontStyle = name;
				e.fontWeight = weight;
				e.italic = italic;
			});
	});
	loaders << [style](const Title::Element &e) { style->show(e.fontFamily, e.fontStyle, e.fontWeight, e.italic); };
	number(tr("Size"), 4, 1000, [](const Title::Element &e) { return e.fontSize; },
	       [](Title::Element &e, double v) { e.fontSize = v; }, textGroup);
	toggle(int(Icons::Glyph::Bold), [](const Title::Element &e) { return e.fontWeight >= 600; },
	       [](Title::Element &e) {
		       e.fontWeight = e.fontWeight >= 600 ? 400 : 700;
		       e.fontStyle.clear();
	       }, textGroup);
	toggle(int(Icons::Glyph::Italic), [](const Title::Element &e) { return e.italic; },
	       [](Title::Element &e) {
		       e.italic = !e.italic;
		       e.fontStyle.clear();
	       }, textGroup);
	const std::pair<Icons::Glyph, Qt::Alignment> aligns[] = {{Icons::Glyph::AlignLeft, Qt::AlignLeft},
								  {Icons::Glyph::AlignCentre, Qt::AlignHCenter},
								  {Icons::Glyph::AlignRight, Qt::AlignRight}};
	for (const auto &[glyph, align] : aligns)
		toggle(int(glyph), [align](const Title::Element &e) { return (e.align & Qt::AlignHorizontal_Mask) == align; },
		       [align](Title::Element &e) { e.align = (e.align & Qt::AlignVertical_Mask) | align; }, textGroup);
	l->addWidget(textGroup);

	// Colour: the text's or the shape's fill.
	fillGroup = new QWidget(this);
	auto *f = new QHBoxLayout(fillGroup);
	f->setContentsMargins(10, 0, 0, 0);
	f->addWidget(new QLabel(tr("Colour"), fillGroup));
	fill = new QPushButton(fillGroup);
	fill->setFocusPolicy(Qt::NoFocus);
	f->addWidget(fill);
	connect(fill, &QPushButton::clicked, this, [this] {
		const Title::Element *e = designer->selected();
		if (!e)
			return;
		const QColor c = QColorDialog::getColor(fillColour(*e), this, tr("Colour"), QColorDialog::ShowAlphaChannel);
		if (c.isValid())
			designer->changeSelected([c](Title::Element &x) { setFillColour(x, c); });
	});
	loaders << [this](const Title::Element &e) { setSwatch(fill, fillColour(e)); };
	l->addWidget(fillGroup);

	// Align: left / centre / right, top / middle / bottom; distribute (equal gaps).
	alignGroup = new QWidget(this);
	auto *a = new QHBoxLayout(alignGroup);
	a->setContentsMargins(14, 0, 0, 0);
	a->setSpacing(2);
	auto *alignLabel = new QLabel(tr("Align"), alignGroup);
	alignLabel->setStyleSheet(QStringLiteral("color: #9AA5B1; padding-right: 4px;"));
	a->addWidget(alignLabel);
	auto alignButton = [this, a](Icons::Glyph glyph, TitleDesigner::Align how) {
		auto *b = new QPushButton(alignGroup);
		b->setFocusPolicy(Qt::NoFocus);
		b->setIcon(Icons::icon(glyph));
		b->setIconSize(QSize(18, 18));
		b->setFixedSize(30, 26);
		a->addWidget(b);
		connect(b, &QPushButton::clicked, this, [this, how] { designer->align(how); });
		return b;
	};
	alignButton(Icons::Glyph::ObjAlignLeft, TitleDesigner::Align::Left);
	alignButton(Icons::Glyph::ObjAlignHCentre, TitleDesigner::Align::HCentre);
	alignButton(Icons::Glyph::ObjAlignRight, TitleDesigner::Align::Right);
	a->addSpacing(6);
	alignButton(Icons::Glyph::ObjAlignTop, TitleDesigner::Align::Top);
	alignButton(Icons::Glyph::ObjAlignVCentre, TitleDesigner::Align::VCentre);
	alignButton(Icons::Glyph::ObjAlignBottom, TitleDesigner::Align::Bottom);
	a->addSpacing(6);
	distributeH = alignButton(Icons::Glyph::DistributeH, TitleDesigner::Align::DistributeH);
	distributeV = alignButton(Icons::Glyph::DistributeV, TitleDesigner::Align::DistributeV);
	l->addWidget(alignGroup);
	l->addStretch();

	connect(designer, &TitleDesigner::selectionChanged, this, &TitleOptionsBar::reload);
	connect(designer, &TitleDesigner::documentChanged, this, &TitleOptionsBar::reload);
	reload();
}

QDoubleSpinBox *TitleOptionsBar::number(const QString &label, double min, double max,
					std::function<double(const Title::Element &)> get,
					std::function<void(Title::Element &, double)> set, QWidget *group)
{
	auto *caption = new QLabel(label, group);
	caption->setStyleSheet(QStringLiteral("color: #9AA5B1;"));
	auto *box = new QDoubleSpinBox(group);
	box->setRange(min, max);
	box->setDecimals(0);
	box->setKeyboardTracking(false);
	box->setButtonSymbols(QAbstractSpinBox::NoButtons);
	box->setFixedWidth(62);
	group->layout()->addWidget(caption);
	group->layout()->addWidget(box);
	const QString key = QStringLiteral("bar%1").arg(seq++);
	connect(box, &QDoubleSpinBox::valueChanged, this, [this, set, key](double v) {
		if (!loading)
			designer->changeSelected([set, v](Title::Element &e) { set(e, v); }, key);
	});
	loaders << [box, get](const Title::Element &e) { box->setValue(get(e)); };
	return box;
}

QPushButton *TitleOptionsBar::toggle(int glyph, std::function<bool(const Title::Element &)> get,
				     std::function<void(Title::Element &)> set, QWidget *group)
{
	auto *b = new QPushButton(group);
	b->setCheckable(true);
	b->setFocusPolicy(Qt::NoFocus);
	b->setIcon(Icons::icon(Icons::Glyph(glyph)));
	b->setIconSize(QSize(16, 16));
	b->setFixedSize(28, 26);
	group->layout()->addWidget(b);
	connect(b, &QPushButton::clicked, this, [this, set] {
		if (!loading)
			designer->changeSelected([set](Title::Element &e) { set(e); });
	});
	loaders << [b, get](const Title::Element &e) { b->setChecked(get(e)); };
	return b;
}

void TitleOptionsBar::reload()
{
	const int count = int(designer->selectedPaths().size());
	alignGroup->setVisible(count >= 1);
	distributeH->setEnabled(count >= 3);
	distributeV->setEnabled(count >= 3);
	if (count > 1) {
		// Several items: what they share is moving and aligning.
		geometry->hide();
		textGroup->hide();
		fillGroup->hide();
		kindIcon->setPixmap(Icons::icon(Icons::Glyph::Copy).pixmap(QSize(18, 18)));
		name->setText(tr("%n items selected", nullptr, count));
		return;
	}
	const Title::Element *e = designer->selected();
	geometry->setVisible(e);
	textGroup->setVisible(e && e->kind == Title::Element::Text);
	fillGroup->setVisible(e && (e->kind == Title::Element::Text || e->kind == Title::Element::Rectangle ||
				    e->kind == Title::Element::Ellipse || e->kind == Title::Element::Triangle ||
				    e->kind == Title::Element::RightTriangle));
	if (!e) {
		kindIcon->clear();
		name->setText(tr("Nothing selected — pick a tool on the left, or click an item"));
		return;
	}
	kindIcon->setPixmap(Icons::icon(kindGlyph(e->kind)).pixmap(QSize(18, 18)));
	name->setText(e->name);
	loading = true;
	for (const auto &load : loaders)
		load(*e);
	loading = false;
}
