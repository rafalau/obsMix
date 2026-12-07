// Input Settings > Position and Layers (docs/16). Position: zoom, pan, rotation, crop and border
// of the main picture or of one layer (picked at the top). Layers: 10 rows, each another input
// drawn on top, with Edit (its position) and ready-made layouts. Changes apply right away.
#include "InputSettingsDialog.hpp"

#include "Engine.hpp"
#include "InputSettingsWidgets.hpp"
#include "ObsDisplay.hpp"
#include "Widgets.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTabWidget>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>
#include <functional>
#include <memory>

using namespace SettingsWidgets;

namespace {

// Ready-made layouts for the layers (placements of layers 1..n). Own designs.
struct Layout {
	const char *name;
	std::vector<Placement> layers;
};

Placement at(double zoom, double panX, double panY)
{
	Placement p;
	p.zoom = zoom;
	p.panX = panX;
	p.panY = panY;
	return p;
}

Placement cropped(double x1, double y1, double x2, double y2, double panX, double panY)
{
	Placement p;
	p.crop = true;
	p.cropX1 = x1;
	p.cropY1 = y1;
	p.cropX2 = x2;
	p.cropY2 = y2;
	p.panX = panX;
	p.panY = panY;
	return p;
}

const std::vector<Layout> &layouts()
{
	static const std::vector<Layout> list = [] {
		Placement pip = at(0.3, 0.62, 0.58);
		pip.border = true;
		pip.thickness = 4;
		pip.radius = 12;
		return std::vector<Layout>{
			{"Picture in picture", {pip}},
			{"Side by side", {at(0.5, -0.5, 0), at(0.5, 0.5, 0)}},
			{"Side by side, cropped", {cropped(0.25, 0, 0.75, 1, -0.5, 0), cropped(0.25, 0, 0.75, 1, 0.5, 0)}},
			{"Top and bottom, cropped", {cropped(0, 0.25, 1, 0.75, 0, 0.5), cropped(0, 0.25, 1, 0.75, 0, -0.5)}},
			{"One and two", {cropped(0.25, 0, 0.75, 1, -0.5, 0), at(0.5, 0.5, 0.5), at(0.5, 0.5, -0.5)}},
			{"Four", {at(0.5, -0.5, 0.5), at(0.5, 0.5, 0.5), at(0.5, -0.5, -0.5), at(0.5, 0.5, -0.5)}},
		};
	}();
	return list;
}

// A layout drawn as boxes on the output (16:9), numbered like the layers.
QIcon layoutIcon(const Layout &layout)
{
	const QSize size(136, 76);
	QPixmap pm(size);
	pm.fill(QColor(0x3A, 0x44, 0x50)); // the output (the main picture)
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	static const QColor colours[] = {QColor(0x8B, 0x6C, 0xFF), QColor(0xE0, 0x4F, 0x4F), QColor(0x3F, 0xB9, 0x6B),
					 QColor(0xE0, 0xA8, 0x30)};
	QFont f = p.font();
	f.setPixelSize(13);
	f.setBold(true);
	p.setFont(f);
	for (size_t i = 0; i < layout.layers.size(); i++) {
		const Placement &l = layout.layers[i];
		const double w = size.width() * l.zoom * l.zoomX, h = size.height() * l.zoom * l.zoomY;
		const double cx = size.width() / 2.0 * (1 + l.panX), cy = size.height() / 2.0 * (1 - l.panY);
		QRectF box(cx - w / 2, cy - h / 2, w, h);
		if (l.crop)
			box = QRectF(box.left() + w * l.cropX1, box.top() + h * l.cropY1, w * (l.cropX2 - l.cropX1),
				     h * (l.cropY2 - l.cropY1));
		p.setPen(l.border ? QPen(Qt::white, 1.5) : Qt::NoPen);
		p.setBrush(colours[i % 4]);
		p.drawRoundedRect(box, l.border ? 3 : 0, l.border ? 3 : 0);
		p.setPen(Qt::white);
		p.drawText(box.adjusted(5, 2, 0, 0), Qt::AlignLeft | Qt::AlignTop, QString::number(i + 1));
	}
	return QIcon(pm);
}

} // namespace

QWidget *InputSettingsDialog::positionPage()
{
	auto *page = new QWidget;
	page->setObjectName("form");
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(18, 14, 18, 14);
	outer->setSpacing(10);

	// Which picture: the main one or a layer.
	auto *top = new QHBoxLayout;
	positionLayer = new QComboBox(page);
	positionLayer->setMinimumWidth(300);
	auto *copy = new QPushButton(tr("Copy"), page);
	auto *paste = new QPushButton(tr("Paste"), page);
	auto *resetAll = new QPushButton(tr("Reset All"), page);
	top->addWidget(positionLayer);
	top->addWidget(copy);
	top->addWidget(paste);
	top->addStretch(1);
	top->addWidget(resetAll);
	outer->addLayout(top);

	// Three tabs, each with its own sliders: Position, Cropping, Border. The preview is below them.
	auto *tabs = new QTabWidget(page);
	tabs->setDocumentMode(true);
	auto makeTab = [tabs](const QString &name) {
		auto *holder = new QWidget;
		auto *grid = new QGridLayout(holder);
		grid->setContentsMargins(4, 12, 4, 4);
		grid->setHorizontalSpacing(10);
		grid->setVerticalSpacing(6);
		grid->setColumnStretch(1, 1);
		tabs->addTab(holder, name);
		return grid;
	};
	QGridLayout *left = makeTab(tr("Position"));
	QGridLayout *cropGrid = makeTab(tr("Cropping"));
	QGridLayout *borderGrid = makeTab(tr("Border"));
	outer->addWidget(tabs);

	// Every change reads the current placement, changes one thing and applies it.
	auto layer = [this] { return positionLayer->currentIndex(); };
	auto edit = [this, layer](const std::function<void(Placement &)> &change) {
		Placement p = engine->placement(input, layer());
		change(p);
		engine->setPlacement(input, layer(), p);
	};
	const double W = engine->baseWidth(), H = engine->baseHeight();

	auto rows = std::make_shared<std::vector<std::pair<ValueRow, std::function<double(const Placement &)>>>>();
	auto addRow = [&](QGridLayout *grid, int row, const QString &name, double sMin, double sMax, double bMin,
			  double bMax, int decimals, double fallback, double Placement::*field, double scale, bool bold) {
		ValueRow r = addValueRow(
			grid, row, name, sMin, sMax, bMin, bMax, decimals, fallback,
			[edit, field, scale](double v) { edit([&](Placement &p) { p.*field = v / scale; }); }, bold);
		rows->push_back({r, [field, scale](const Placement &p) { return p.*field * scale; }});
		return r;
	};

	// Position: size, place and rotation.
	addRow(left, 0, tr("Zoom:"), 0, 2, 0, 5, 3, 1, &Placement::zoom, 1, true);
	addRow(left, 1, tr("Zoom X:"), 0, 2, 0, 5, 3, 1, &Placement::zoomX, 1, false);
	addRow(left, 2, tr("Zoom Y:"), 0, 2, 0, 5, 3, 1, &Placement::zoomY, 1, false);
	addRow(left, 3, tr("Pan X:"), -2, 2, -5, 5, 3, 0, &Placement::panX, 1, true);
	addRow(left, 4, tr("Pan Y:"), -2, 2, -5, 5, 3, 0, &Placement::panY, 1, true);
	const ValueRow rotate = addRow(left, 5, tr("Rotate:"), -180, 180, -360, 360, 1, 0, &Placement::rotate, 1, true);
	// Trapezoid: one side bigger than the other, like the picture turned in 3D.
	const ValueRow perspX = addRow(left, 6, tr("Perspective X:"), -1, 1, -1, 1, 2, 0, &Placement::perspectiveX, 1, false);
	const ValueRow perspY = addRow(left, 7, tr("Perspective Y:"), -1, 1, -1, 1, 2, 0, &Placement::perspectiveY, 1, false);
	auto *quarter = new QPushButton(tr("90°"), left->parentWidget());
	left->addWidget(quarter, 8, 1, Qt::AlignLeft);
	connect(quarter, &QPushButton::clicked, this, [rotate] {
		double v = rotate.box->value() + 90;
		if (v > 180)
			v -= 360;
		rotate.box->setValue(v);
	});
	left->setRowStretch(9, 1);

	// Cropping, in output pixels of the picture's width / height (like the rest of the page).
	auto *cropping = new QCheckBox(tr("Cropping"), cropGrid->parentWidget());
	cropGrid->addWidget(cropping, 0, 0, 1, 4);
	std::vector<ValueRow> cropRows;
	cropRows.push_back(addRow(cropGrid, 1, tr("Crop X1:"), 0, W, 0, W, 0, 0, &Placement::cropX1, W, false));
	cropRows.push_back(addRow(cropGrid, 2, tr("Crop Y1:"), 0, H, 0, H, 0, 0, &Placement::cropY1, H, false));
	cropRows.push_back(addRow(cropGrid, 3, tr("Crop X2:"), 0, W, 0, W, 0, W, &Placement::cropX2, W, false));
	cropRows.push_back(addRow(cropGrid, 4, tr("Crop Y2:"), 0, H, 0, H, 0, H, &Placement::cropY2, H, false));
	// Both sides at once: the same amount off left and right / off top and bottom (pixels per side).
	auto bothSides = [&](int row, const QString &name, double size, double Placement::*first, double Placement::*second) {
		ValueRow r = addValueRow(cropGrid, row, name, 0, size / 2, 0, size / 2, 0, 0, [this, edit, size, first, second](double v) {
			edit([&](Placement &p) {
				p.crop = true;
				p.*first = v / size;
				p.*second = 1.0 - v / size;
			});
			if (refreshPosition)
				refreshPosition(); // X1 / X2 (or Y1 / Y2) follow
		});
		rows->push_back({r, [size, first](const Placement &p) { return p.*first * size; }});
		return r;
	};
	cropRows.push_back(bothSides(5, tr("Crop Left+Right:"), W, &Placement::cropX1, &Placement::cropX2));
	cropRows.push_back(bothSides(6, tr("Crop Top+Bottom:"), H, &Placement::cropY1, &Placement::cropY2));
	for (const ValueRow &r : cropRows)
		r.slider->setSingleStep(SliderSteps); // one pixel
	cropGrid->setRowStretch(7, 1);
	connect(cropping, &QCheckBox::toggled, this, [edit, cropRows](bool on) {
		for (const ValueRow &r : cropRows)
			r.setEnabled(on);
		edit([on](Placement &p) { p.crop = on; });
	});

	// Border: on/off, colour, then sliders like the other tabs, inside / outside and the sides.
	QWidget *borderTab = borderGrid->parentWidget();
	auto *border = new QCheckBox(tr("Border"), borderTab);
	borderGrid->addWidget(border, 0, 0, 1, 4);
	auto rightLabel = [borderTab](const QString &text) {
		auto *label = new QLabel(text, borderTab);
		label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		return label;
	};
	auto *colourLabel = rightLabel(tr("Colour:"));
	auto *swatch = new QPushButton(borderTab);
	swatch->setObjectName("swatch");
	borderGrid->addWidget(colourLabel, 1, 0);
	borderGrid->addWidget(swatch, 1, 1, Qt::AlignLeft);
	std::vector<ValueRow> borderRows;
	ValueRow opacity = addValueRow(borderGrid, 2, tr("Opacity:"), 0, 100, 0, 100, 0, 100, [edit](double v) {
		edit([v](Placement &p) { p.borderColour.setAlphaF(float(v / 100.0)); });
	});
	opacity.box->setSuffix(QStringLiteral(" %"));
	rows->push_back({opacity, [](const Placement &p) { return std::round(p.borderColour.alphaF() * 100.0); }});
	borderRows.push_back(opacity);
	borderRows.push_back(addRow(borderGrid, 3, tr("Thickness:"), 0, 100, 0, 500, 0, 0, &Placement::thickness, 1, false));
	borderRows.push_back(addRow(borderGrid, 4, tr("Radius:"), 0, 200, 0, 1000, 0, 0, &Placement::radius, 1, false));
	for (size_t i = 1; i < borderRows.size(); i++)
		borderRows[i].slider->setSingleStep(SliderSteps); // one pixel
	auto *placeLabel = rightLabel(tr("Position:"));
	auto *place = new QComboBox(borderTab);
	place->addItem(tr("Inside"));
	place->addItem(tr("Outside"));
	borderGrid->addWidget(placeLabel, 5, 0);
	borderGrid->addWidget(place, 5, 1, Qt::AlignLeft);
	auto *sidesLabel = rightLabel(tr("Sides:"));
	auto *sidesRow = new QHBoxLayout;
	sidesRow->setSpacing(18);
	auto *sideTop = new QCheckBox(tr("Top"), borderTab);
	auto *sideBottom = new QCheckBox(tr("Bottom"), borderTab);
	auto *leftSide = new QCheckBox(tr("Left"), borderTab);
	auto *rightSide = new QCheckBox(tr("Right"), borderTab);
	for (QCheckBox *c : {sideTop, sideBottom, leftSide, rightSide})
		sidesRow->addWidget(c);
	sidesRow->addStretch(1);
	borderGrid->addWidget(sidesLabel, 6, 0);
	borderGrid->addLayout(sidesRow, 6, 1, 1, 3);
	borderGrid->setRowStretch(7, 1);
	const QList<QWidget *> borderFields{colourLabel, swatch,   placeLabel, place,    sidesLabel,
					    sideTop,     sideBottom, leftSide, rightSide};
	connect(border, &QCheckBox::toggled, this, [this, edit, borderFields, borderRows](bool on) {
		for (QWidget *w : borderFields)
			w->setEnabled(on);
		for (const ValueRow &r : borderRows)
			r.setEnabled(on);
		edit([on](Placement &p) {
			p.border = on;
			if (on && p.thickness <= 0 && p.radius <= 0)
				p.thickness = 4; // something to see
		});
		if (on && refreshPosition)
			refreshPosition(); // the 4 px it may have started with
	});
	connect(place, &QComboBox::activated, this, [edit](int index) {
		edit([index](Placement &p) { p.borderOutside = index == 1; });
	});
	const std::pair<QCheckBox *, bool Placement::*> sideBoxes[] = {{sideTop, &Placement::borderTop},
								      {sideBottom, &Placement::borderBottom},
								      {leftSide, &Placement::borderLeft},
								      {rightSide, &Placement::borderRight}};
	for (const auto &[box, field] : sideBoxes)
		connect(box, &QCheckBox::toggled, this, [edit, field](bool on) { edit([on, field](Placement &p) { p.*field = on; }); });
	connect(swatch, &QPushButton::clicked, this, [this, edit, layer, swatch] {
		const QColor now = engine->placement(input, layer()).borderColour;
		QColor c = QColorDialog::getColor(now, this, tr("Border Colour"));
		if (!c.isValid())
			return;
		c.setAlpha(now.alpha()); // the opacity is its own slider
		paintSwatch(swatch, c);
		edit([c](Placement &p) { p.borderColour = c; });
	});

	ObsDisplay *display = nullptr;
	outer->addWidget(previewOf(engine, input, page, &display), 1);
	display->setCursor(Qt::SizeAllCursor);

	// Shows the placement of the chosen picture in every field.
	auto refresh = [this, layer, rows, cropping, cropRows, border, borderFields, borderRows, swatch, place, sideTop,
			sideBottom, leftSide, rightSide] {
		const Placement p = engine->placement(input, layer());
		for (const auto &[row, read] : *rows)
			row.show(read(p));
		{
			const QSignalBlocker b1(cropping), b2(border), b3(place), b4(sideTop), b5(sideBottom), b6(leftSide),
				b7(rightSide);
			cropping->setChecked(p.crop);
			border->setChecked(p.border);
			place->setCurrentIndex(p.borderOutside ? 1 : 0);
			sideTop->setChecked(p.borderTop);
			sideBottom->setChecked(p.borderBottom);
			leftSide->setChecked(p.borderLeft);
			rightSide->setChecked(p.borderRight);
		}
		for (const ValueRow &r : cropRows)
			r.setEnabled(p.crop);
		for (QWidget *w : borderFields)
			w->setEnabled(p.border);
		for (const ValueRow &r : borderRows)
			r.setEnabled(p.border);
		paintSwatch(swatch, p.borderColour);
	};
	refreshPosition = refresh;

	// Drag the picture in the preview to place it, scroll to zoom it (the one chosen at
	// the top: Main or a layer). Pan is in half-widths / half-heights, up is positive.
	auto dragFrom = std::make_shared<QPointF>(-1, -1);
	auto panFrom = std::make_shared<QPointF>();
	connect(display, &ObsDisplay::clickedAt, this, [this, layer, dragFrom, panFrom](const QPointF &at) {
		*dragFrom = at;
		const Placement p = engine->placement(input, layer());
		*panFrom = QPointF(p.panX, p.panY);
	});
	connect(display, &ObsDisplay::draggedTo, this, [edit, refresh, dragFrom, panFrom](const QPointF &at) {
		if (dragFrom->x() < 0)
			return;
		const double x = panFrom->x() + (at.x() - dragFrom->x()) * 2.0;
		const double y = panFrom->y() - (at.y() - dragFrom->y()) * 2.0;
		edit([x, y](Placement &p) {
			p.panX = std::clamp(x, -5.0, 5.0);
			p.panY = std::clamp(y, -5.0, 5.0);
		});
		refresh();
	});
	connect(display, &ObsDisplay::released, this, [dragFrom] { *dragFrom = QPointF(-1, -1); });
	// 10 % per notch; with Ctrl held 1 % (slow, for fine adjustment).
	connect(display, &ObsDisplay::wheelTurned, this, [edit, refresh](double notches, bool fine) {
		const double step = fine ? 1.01 : 1.1;
		edit([notches, step](Placement &p) { p.zoom = std::clamp(p.zoom * std::pow(step, notches), 0.01, 5.0); });
		refresh();
	});

	auto fillLayers = [this] {
		const QSignalBlocker block(positionLayer);
		const int current = std::max(0, positionLayer->currentIndex());
		positionLayer->clear();
		positionLayer->addItem(tr("Main"));
		for (int i = 1; i <= Input::LayerCount; i++) {
			const QString name = engine->layerSourceName(input, i);
			const int shown = Input::layerNumber(i);
			positionLayer->addItem(!name.isEmpty() ? tr("Layer %1 — %2").arg(shown).arg(name) : tr("Layer %1").arg(shown));
		}
		positionLayer->setCurrentIndex(current);
	};
	fillLayers();
	refillLayerNames = fillLayers;
	connect(positionLayer, &QComboBox::currentIndexChanged, this, [refresh] { refresh(); });

	connect(resetAll, &QPushButton::clicked, this, [this, layer, refresh] {
		engine->setPlacement(input, layer(), Placement());
		refresh();
	});
	// Copy / Paste go through the clipboard as JSON, so they work between inputs and layers.
	connect(copy, &QPushButton::clicked, this, [this, layer] {
		QJsonObject o = engine->placement(input, layer()).toJson();
		o["format"] = QStringLiteral("obsmix-position");
		QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
	});
	connect(paste, &QPushButton::clicked, this, [this, layer, refresh] {
		const QJsonObject o = QJsonDocument::fromJson(QApplication::clipboard()->text().toUtf8()).object();
		if (o["format"].toString() != QLatin1String("obsmix-position"))
			return;
		engine->setPlacement(input, layer(), Placement::fromJson(o));
		refresh();
	});
	refresh();
	return page;
}

QWidget *InputSettingsDialog::layersPage()
{
	auto *page = new QWidget;
	page->setObjectName("form");
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(18, 14, 18, 14);
	outer->setSpacing(10);

	auto *top = new QHBoxLayout;
	top->setSpacing(24);
	auto *gridHolder = new QWidget(page);
	auto *grid = new QGridLayout(gridHolder);
	grid->setContentsMargins(0, 0, 0, 0);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(4);
	grid->setColumnStretch(2, 1);

	struct Row {
		QCheckBox *on;
		QComboBox *input;
		QCheckBox *caption; // Show Caption on this layer only
	};
	auto rowsOf = std::make_shared<std::vector<Row>>();
	for (int i = 1; i <= Input::LayerCount; i++) {
		auto *number = new QLabel(QString::number(Input::layerNumber(i)), gridHolder);
		number->setAlignment(Qt::AlignCenter);
		number->setMinimumWidth(22);
		QFont f = number->font();
		f.setBold(true);
		number->setFont(f);
		auto *on = new QCheckBox(gridHolder);
		auto *choice = new QComboBox(gridHolder);
		choice->setMinimumWidth(260);
		auto *editButton = new QPushButton(tr("Edit"), gridHolder);
		auto *caption = new QCheckBox(tr("Caption"), gridHolder);
		grid->addWidget(number, i - 1, 0);
		grid->addWidget(on, i - 1, 1);
		grid->addWidget(choice, i - 1, 2);
		grid->addWidget(editButton, i - 1, 3);
		grid->addWidget(caption, i - 1, 4);
		rowsOf->push_back({on, choice, caption});
		connect(caption, &QCheckBox::toggled, this, [this, i](bool v) { engine->setLayerCaption(input, i, v); });

		connect(on, &QCheckBox::toggled, this, [this, i](bool v) { engine->setLayerEnabled(input, i, v); });
		connect(choice, &QComboBox::activated, this, [this, i, choice] {
			// Inputs by id, assets by minus their id.
			const int id = choice->currentData().toInt();
			if (id < 0)
				engine->setLayerAsset(input, i, engine->findAsset(-id));
			else
				engine->setLayerInput(input, i, engine->findInput(id));
			if (refillLayerNames)
				refillLayerNames();
		});
		connect(editButton, &QPushButton::clicked, this, [this, i] { showLayer(i); });
	}
	top->addWidget(gridHolder, 3);

	// Ready-made layouts: they set where layers 1..n go (not which inputs they show); layer 0 is
	// left for a background.
	auto *layoutsBox = new QVBoxLayout;
	auto *layoutsLabel = new QLabel(tr("Layouts"), page);
	QFont bold = layoutsLabel->font();
	bold.setBold(true);
	layoutsLabel->setFont(bold);
	auto *layoutList = new QListWidget(page);
	layoutList->setViewMode(QListView::IconMode);
	layoutList->setIconSize(QSize(136, 76));
	layoutList->setGridSize(QSize(150, 106));
	layoutList->setFlow(QListView::LeftToRight);
	layoutList->setWrapping(true);
	layoutList->setResizeMode(QListView::Adjust);
	layoutList->setMovement(QListView::Static);
	layoutList->setUniformItemSizes(true);
	layoutList->setWordWrap(true);
	for (const Layout &l : layouts())
		new QListWidgetItem(layoutIcon(l), tr(l.name), layoutList);
	layoutsBox->addWidget(layoutsLabel);
	layoutsBox->addWidget(layoutList, 1);
	top->addLayout(layoutsBox, 2);
	outer->addLayout(top);
	connect(layoutList, &QListWidget::itemClicked, this, [this, layoutList](QListWidgetItem *item) {
		const Layout &l = layouts()[size_t(layoutList->row(item))];
		for (size_t i = 0; i < l.layers.size(); i++)
			engine->setPlacement(input, Input::layerSlot(int(i) + 1), l.layers[i]);
		if (refreshPosition)
			refreshPosition();
	});

	outer->addWidget(previewOf(engine, input, page), 1);

	// The input lists follow the inputs (added, removed, renamed).
	auto fill = [this, rowsOf] {
		if (!refillLayerNames)
			return; // this input is being removed (the window closes)
		for (int i = 1; i <= Input::LayerCount; i++) {
			const Row &r = (*rowsOf)[size_t(i - 1)];
			const QSignalBlocker b1(r.input), b2(r.on), b3(r.caption);
			r.input->clear();
			r.input->addItem(tr("None"), 0);
			for (const auto &in : engine->inputs())
				if (in.get() != input)
					r.input->addItem(QStringLiteral("%1  %2").arg(engine->numberText(in.get())).arg(in->name),
							 in->id);
			if (!engine->assets().empty()) {
				r.input->insertSeparator(r.input->count());
				for (const Asset *asset : engine->assetsInOrder())
					r.input->addItem(tr("Asset: %1").arg(engine->assetLabel(asset)), -asset->id);
			}
			const Input *source = engine->layerInput(input, i);
			const Asset *asset = engine->layerAsset(input, i);
			const int current = source ? source->id : asset ? -asset->id : 0;
			r.input->setCurrentIndex(std::max(0, r.input->findData(current)));
			r.on->setChecked(input->layers[size_t(i - 1)].enabled);
			r.caption->setChecked(input->layers[size_t(i - 1)].caption);
		}
	};
	fill();
	for (auto changed : {&Engine::inputsChanged, &Engine::assetsChanged})
		connect(engine, changed, this, [fill, this] {
			fill();
			if (refillLayerNames)
				refillLayerNames();
		});
	return page;
}
