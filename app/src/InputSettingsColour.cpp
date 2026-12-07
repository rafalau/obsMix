// Input Settings > Colour Adjust and Colour Key (docs/18):
// sliders for brightness, contrast, gamma, saturation, hue and the white balance (with Auto White
// Balance); Chroma Key (green, blue, magenta or a picked colour) or Luma Key. Changes apply right
// away; the work is done by OBS's filters (EngineColour.cpp).
#include "InputSettingsDialog.hpp"

#include "ChromaKey.hpp"

#include "Engine.hpp"
#include "InputSettingsWidgets.hpp"

#include <QDialog>
#include <QImage>
#include <QMouseEvent>
#include <QPixmap>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <memory>

using namespace SettingsWidgets;

namespace {

QGridLayout *gridIn(QWidget *holder)
{
	auto *grid = new QGridLayout(holder);
	grid->setContentsMargins(0, 0, 0, 0);
	grid->setHorizontalSpacing(10);
	grid->setVerticalSpacing(6);
	grid->setColumnStretch(1, 1);
	return grid;
}

QLabel *heading(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text, parent);
	QFont f = label->font();
	f.setBold(true);
	label->setFont(f);
	return label;
}

// "Auto Colour Key": a still frame of the input without the key (so the screen's colour is
// always there to see), at its own size when it fits; a click takes the colour under the cursor.
class PickColourDialog : public QDialog {
public:
	PickColourDialog(const QImage &frame, QWidget *parent) : QDialog(parent), frame(frame)
	{
		setWindowTitle(tr("Pick Key Colour"));
		setStyleSheet("QDialog { background: #1B1D23; } QLabel#bar { background: #3A2F6B; color: #FFFFFF; padding: 10px; }");
		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 0);
		l->setSpacing(0);
		auto *bar = new QLabel(tr("Click the colour to use as the key (the background behind the person)"), this);
		bar->setObjectName("bar");
		l->addWidget(bar);
		picture = new QLabel(this);
		picture->setCursor(Qt::CrossCursor);
		picture->setAlignment(Qt::AlignCenter);
		l->addWidget(picture, 1);
		// As large as the screen allows, keeping the frame's shape.
		const QSize room = QSize(1280, 720);
		shown = frame.size().scaled(room.boundedTo(frame.size()).expandedTo(QSize(640, 360)), Qt::KeepAspectRatio);
		picture->setPixmap(QPixmap::fromImage(frame.scaled(shown, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
		picture->setFixedSize(shown);
		picture->installEventFilter(this);
	}
	QColor picked;

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (watched == picture && event->type() == QEvent::MouseButtonPress) {
			const QPointF at = static_cast<QMouseEvent *>(event)->position();
			// The average of a few pixels of the full frame around the click.
			const int cx = std::clamp(int(at.x() * frame.width() / shown.width()), 0, frame.width() - 1);
			const int cy = std::clamp(int(at.y() * frame.height() / shown.height()), 0, frame.height() - 1);
			double r = 0, g = 0, b = 0;
			int n = 0;
			for (int y = std::max(0, cy - 3); y <= std::min(frame.height() - 1, cy + 3); y++)
				for (int x = std::max(0, cx - 3); x <= std::min(frame.width() - 1, cx + 3); x++) {
					const QColor c = frame.pixelColor(x, y);
					if (c.alpha() < 128)
						continue;
					r += c.red();
					g += c.green();
					b += c.blue();
					n++;
				}
			if (n) {
				picked = QColor(int(std::lround(r / n)), int(std::lround(g / n)), int(std::lround(b / n)));
				accept();
			}
			return true;
		}
		return QDialog::eventFilter(watched, event);
	}

private:
	QImage frame;
	QSize shown;
	QLabel *picture = nullptr;
};

} // namespace

QWidget *InputSettingsDialog::colourAdjustPage()
{
	auto *page = new QWidget;
	page->setObjectName("form");
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(18, 14, 18, 14);
	outer->setSpacing(8);

	auto *holder = new QWidget(page);
	QGridLayout *grid = gridIn(holder);
	outer->addWidget(holder);

	auto rows = std::make_shared<std::vector<std::pair<ValueRow, double ColourAdjust::*>>>();
	auto edit = [this](double ColourAdjust::*field, double v) {
		ColourAdjust a = input->colourAdjust;
		a.*field = v;
		engine->setColourAdjust(input, a);
	};
	auto row = [&](int at, const QString &name, double sMin, double sMax, double bMin, double bMax, int decimals,
		       double ColourAdjust::*field) {
		ValueRow r = addValueRow(grid, at, name, sMin, sMax, bMin, bMax, decimals, 0.0,
					 [edit, field](double v) { edit(field, v); });
		rows->push_back({r, field});
	};
	row(0, tr("Brightness:"), -1, 1, -1, 1, 2, &ColourAdjust::brightness);
	row(1, tr("Contrast:"), -1, 1, -2, 2, 2, &ColourAdjust::contrast);
	row(2, tr("Gamma:"), -1, 1, -1, 1, 2, &ColourAdjust::gamma);
	row(3, tr("Saturation:"), -1, 1, -1, 5, 2, &ColourAdjust::saturation);
	row(4, tr("Hue:"), -180, 180, -180, 180, 0, &ColourAdjust::hue);
	grid->addWidget(heading(tr("White Balance"), holder), 5, 0, 1, 4);
	row(6, tr("Red:"), -1, 1, -1, 1, 2, &ColourAdjust::red);
	row(7, tr("Green:"), -1, 1, -1, 1, 2, &ColourAdjust::green);
	row(8, tr("Blue:"), -1, 1, -1, 1, 2, &ColourAdjust::blue);

	auto refresh = [this, rows] {
		for (const auto &[r, field] : *rows)
			r.show(input->colourAdjust.*field);
	};
	auto *buttons = new QHBoxLayout;
	auto *autoWhite = new QPushButton(tr("Auto White Balance"), page);
	auto *reset = new QPushButton(tr("Reset"), page);
	buttons->addWidget(autoWhite);
	buttons->addWidget(reset);
	buttons->addStretch(1);
	outer->addLayout(buttons);
	connect(autoWhite, &QPushButton::clicked, this, [this, refresh] {
		ColourAdjust a;
		if (engine->autoWhiteBalance(input, &a)) {
			engine->setColourAdjust(input, a);
			refresh();
		}
	});
	connect(reset, &QPushButton::clicked, this, [this, refresh] {
		engine->setColourAdjust(input, ColourAdjust());
		refresh();
	});

	outer->addWidget(previewOf(engine, input, page), 1);
	refresh();
	return page;
}

QWidget *InputSettingsDialog::colourKeyPage()
{
	auto *page = new QWidget;
	page->setObjectName("form");
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(18, 14, 18, 14);
	outer->setSpacing(8);

	// Off, Chroma Key or Luma Key.
	auto *top = new QHBoxLayout;
	top->addWidget(heading(tr("Colour Key:"), page));
	auto *mode = new QComboBox(page);
	mode->addItems({tr("Off"), tr("Chroma Key"), tr("Luma Key")});
	mode->setMinimumWidth(200);
	top->addWidget(mode);
	top->addStretch(1);
	auto *reset = new QPushButton(tr("Reset"), page);
	top->addWidget(reset);
	outer->addLayout(top);

	auto edit = [this](const std::function<void(ColourKey &)> &change) {
		ColourKey k = input->colourKey;
		change(k);
		engine->setColourKey(input, k);
	};

	// Chroma Key (obsMix's own, ChromaKey.hpp): which colour, how many of its shades go
	// (tolerance), the soft edge, the spill (the colour reflected on the person), smooth edges.
	auto *chroma = new QWidget(page);
	QGridLayout *cg = gridIn(chroma);
	auto *colourLabel = new QLabel(tr("Key Colour:"), chroma);
	colourLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	// The colour in a box and the eyedropper next to it (the box opens it too).
	auto *swatch = new QPushButton(chroma);
	swatch->setObjectName("swatch");
	auto *pick = new QPushButton(tr("Eyedropper"), chroma);
	auto *colourRow = new QHBoxLayout;
	colourRow->addWidget(swatch);
	colourRow->addWidget(pick);
	colourRow->addStretch(1);
	cg->addWidget(colourLabel, 0, 0);
	cg->addLayout(colourRow, 0, 1, 1, 3);
	auto intRow = [&](int at, const QString &name, int fallback, int ColourKey::*field) {
		return addValueRow(cg, at, name, 0, 100, 0, 100, 0, fallback,
				   [edit, field](double v) { edit([&](ColourKey &k) { k.*field = int(std::lround(v)); }); });
	};
	const ValueRow tolerance = intRow(1, tr("Tolerance:"), ChromaKey::DefaultTolerance, &ColourKey::tolerance);
	const ValueRow softness = intRow(2, tr("Softness:"), ChromaKey::DefaultSoftness, &ColourKey::softness);
	const ValueRow spill = intRow(3, tr("Spill Removal:"), ChromaKey::DefaultSpill, &ColourKey::spill);
	// Fine control of the matte (the precise cut): its levels, the edge in / out and its softness.
	auto rangeRow = [&](int at, const QString &name, int lo, int hi, int fallback, int ColourKey::*field) {
		return addValueRow(cg, at, name, lo, hi, lo, hi, 0, fallback,
				   [edit, field](double v) { edit([&](ColourKey &k) { k.*field = int(std::lround(v)); }); });
	};
	const ValueRow clipBlack = rangeRow(4, tr("Clip Black:"), 0, 100, 0, &ColourKey::clipBlack);
	const ValueRow clipWhite = rangeRow(5, tr("Clip White:"), 0, 100, 100, &ColourKey::clipWhite);
	const ValueRow shrink = rangeRow(6, tr("Shrink Edge (px):"), -10, 10, 0, &ColourKey::shrink);
	const ValueRow edgeBlur = rangeRow(7, tr("Edge Blur (px):"), 0, 10, 1, &ColourKey::edgeBlur);
	auto *viewMatte = new QCheckBox(tr("Show Matte: white = kept, black = transparent (also on the Output while ticked)"), chroma);
	cg->addWidget(viewMatte, 8, 1, 1, 3);
	connect(viewMatte, &QCheckBox::toggled, this, [edit](bool on) { edit([on](ColourKey &k) { k.viewMatte = on; }); });
	auto *howTo = new QLabel(tr("Precise cut: pick the screen with the Eyedropper, tick Show Matte, raise Tolerance until the "
				    "screen is black, Clip Black until no grey is left on it, Clip White until the person is "
				    "solid white, then Shrink Edge 1-2 px for a screen-coloured line and Edge Blur for a soft edge."),
				 chroma);
	howTo->setWordWrap(true);
	howTo->setStyleSheet(QStringLiteral("color: #7A8794;"));
	cg->addWidget(howTo, 9, 1, 1, 3);
	// Show Matte is only for adjusting: off again when this window closes.
	connect(chroma, &QObject::destroyed, engine, [engine = engine, id = input->id] {
		Input *in = engine->findInput(id); // (the input may be gone already)
		if (in && in->colourKey.viewMatte) {
			ColourKey k = in->colourKey;
			k.viewMatte = false;
			engine->setColourKey(in, k);
		}
	});
	cg->setRowStretch(10, 1);
	outer->addWidget(chroma);

	// Luma Key: darker than the black level or brighter than the white level becomes transparent.
	auto *luma = new QWidget(page);
	QGridLayout *lg = gridIn(luma);
	auto lumaRow = [&](int at, const QString &name, double fallback, double ColourKey::*field) {
		return addValueRow(lg, at, name, 0, 1, 0, 1, 3, fallback,
				   [edit, field](double v) { edit([&](ColourKey &k) { k.*field = v; }); });
	};
	const ValueRow lumaMin = lumaRow(0, tr("Black Level:"), 0, &ColourKey::lumaMin);
	const ValueRow lumaMinSmooth = lumaRow(1, tr("Black Smoothness:"), 0, &ColourKey::lumaMinSmooth);
	const ValueRow lumaMax = lumaRow(2, tr("White Level:"), 1, &ColourKey::lumaMax);
	const ValueRow lumaMaxSmooth = lumaRow(3, tr("White Smoothness:"), 0, &ColourKey::lumaMaxSmooth);
	lg->setRowStretch(4, 1);
	outer->addWidget(luma);

	// Background: another input or an asset under this one, seen where the key takes the picture out.
	auto *bgRow = new QHBoxLayout;
	auto *bgLabel = heading(tr("Background:"), page);
	auto *background = new QComboBox(page);
	background->setMinimumWidth(320);
	bgRow->addWidget(bgLabel);
	bgRow->addWidget(background);
	bgRow->addStretch(1);
	outer->addLayout(bgRow);

	auto *hint = new QLabel(tr("What is taken out shows black here, or the Background; on Output it is transparent."), page);
	hint->setStyleSheet("color: #A3ABBA;");
	outer->addWidget(hint);
	outer->addWidget(previewOf(engine, input, page), 1);

	// Inputs by id, assets by minus their id (like the Layers page).
	auto fillBackground = [this, background] {
		const QSignalBlocker block(background);
		background->clear();
		background->addItem(tr("None"), 0);
		for (const auto &in : engine->inputs())
			if (in.get() != input)
				background->addItem(QStringLiteral("%1  %2").arg(engine->numberText(in.get())).arg(in->name), in->id);
		if (!engine->assets().empty()) {
			background->insertSeparator(background->count());
			for (const Asset *asset : engine->assetsInOrder())
				background->addItem(tr("Asset: %1").arg(engine->assetLabel(asset)), -asset->id);
		}
		const Input *source = engine->layerInput(input, Input::KeyBackground);
		const Asset *asset = engine->layerAsset(input, Input::KeyBackground);
		background->setCurrentIndex(std::max(0, background->findData(source ? source->id : asset ? -asset->id : 0)));
	};
	fillBackground();
	for (auto changed : {&Engine::inputsChanged, &Engine::assetsChanged})
		connect(engine, changed, this, fillBackground);
	connect(background, &QComboBox::activated, this, [this, background] {
		const int id = background->currentData().toInt();
		engine->setKeyBackground(input, id > 0 ? engine->findInput(id) : nullptr, id < 0 ? engine->findAsset(-id) : nullptr);
	});

	auto refresh = [this, mode, chroma, luma, swatch, tolerance, softness, spill, clipBlack, clipWhite, shrink, edgeBlur, viewMatte,
			lumaMin, lumaMinSmooth, lumaMax, lumaMaxSmooth] {
		const ColourKey &k = input->colourKey;
		{
			const QSignalBlocker b1(mode);
			mode->setCurrentIndex(k.mode == ColourKey::Mode::Chroma ? 1 : k.mode == ColourKey::Mode::Luma ? 2 : 0);
		}
		chroma->setVisible(k.mode == ColourKey::Mode::Chroma);
		luma->setVisible(k.mode == ColourKey::Mode::Luma);
		paintSwatch(swatch, k.keyType == QLatin1String("custom") ? k.colour : ColourKey::presetColour(k.keyType));
		tolerance.show(k.tolerance);
		softness.show(k.softness);
		spill.show(k.spill);
		clipBlack.show(k.clipBlack);
		clipWhite.show(k.clipWhite);
		shrink.show(k.shrink);
		edgeBlur.show(k.edgeBlur);
		{
			const QSignalBlocker block(viewMatte);
			viewMatte->setChecked(k.viewMatte);
		}
		lumaMin.show(k.lumaMin);
		lumaMinSmooth.show(k.lumaMinSmooth);
		lumaMax.show(k.lumaMax);
		lumaMaxSmooth.show(k.lumaMaxSmooth);
	};
	connect(mode, &QComboBox::activated, this, [edit, refresh](int index) {
		edit([index](ColourKey &k) {
			k.mode = index == 1 ? ColourKey::Mode::Chroma : index == 2 ? ColourKey::Mode::Luma : ColourKey::Mode::Off;
		});
		refresh();
	});
	// Eyedropper: a still frame without the key; the colour clicked becomes the key (any colour).
	auto pickColour = [this, edit, refresh] {
		const QImage frame = engine->pictureWithoutKey(input);
		if (frame.isNull())
			return;
		PickColourDialog dialog(frame, this);
		if (dialog.exec() != QDialog::Accepted || !dialog.picked.isValid() || dialog.picked.toHsv().hsvHue() < 0)
			return; // cancelled, or a grey (no colour to key)
		const QColor picked = dialog.picked;
		edit([picked](ColourKey &k) {
			k.keyType = QStringLiteral("custom");
			k.colour = picked; // the screen's own shade: the key works relative to it
		});
		refresh();
	};
	connect(pick, &QPushButton::clicked, this, pickColour);
	connect(swatch, &QPushButton::clicked, this, pickColour);
	connect(reset, &QPushButton::clicked, this, [this, refresh] {
		engine->setColourKey(input, ColourKey());
		refresh();
	});
	refresh();
	return page;
}
