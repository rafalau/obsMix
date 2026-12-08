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

	// Off, Chroma Key or Luma Key, and the Background, on one line: the controls stay compact so the
	// preview below gets most of the window (the cut is judged on it).
	auto *top = new QHBoxLayout;
	top->addWidget(heading(tr("Colour Key:"), page));
	auto *mode = new QComboBox(page);
	mode->addItems({tr("Off"), tr("Chroma Key"), tr("Luma Key")});
	mode->setMinimumWidth(200);
	top->addWidget(mode);
	top->addSpacing(24);
	// Background: another input or an asset under this one, seen where the key takes the picture out.
	top->addWidget(heading(tr("Background:"), page));
	auto *background = new QComboBox(page);
	background->setMinimumWidth(320);
	top->addWidget(background);
	top->addStretch(1);
	auto *reset = new QPushButton(tr("Reset"), page);
	top->addWidget(reset);
	outer->addLayout(top);

	auto edit = [this](const std::function<void(ColourKey &)> &change) {
		ColourKey k = input->colourKey;
		change(k);
		engine->setColourKey(input, k);
	};

	// Chroma Key (obsMix's own, ChromaKey.hpp): which colour, the presets, the colour-difference
	// key's threshold, the hard key round the key colour, anti aliasing.
	// Two columns: the key itself on the left, the hard key's numbers on the right.
	auto *chroma = new QWidget(page);
	auto *columns = new QHBoxLayout(chroma);
	columns->setContentsMargins(0, 0, 0, 0);
	columns->setSpacing(28);
	auto *leftSide = new QWidget(chroma);
	auto *rightSide = new QWidget(chroma);
	columns->addWidget(leftSide, 1);
	columns->addWidget(rightSide, 1);
	QGridLayout *cg = gridIn(leftSide);
	QGridLayout *hg = gridIn(rightSide);
	auto *colourLabel = new QLabel(tr("Key Colour:"), chroma);
	colourLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	// The colour in a box and the eyedropper next to it (the box opens it too).
	auto *swatch = new QPushButton(chroma);
	swatch->setObjectName("swatch");
	auto *pick = new QPushButton(tr("Eyedropper"), chroma);
	auto *colourRow = new QHBoxLayout;
	colourRow->setSpacing(10);
	colourRow->addWidget(swatch);
	colourRow->addWidget(pick);
	colourRow->addStretch(1);
	cg->addWidget(colourLabel, 0, 0);
	cg->addLayout(colourRow, 0, 1, 1, 3);
	// Auto Chroma Key Presets: 1 the colour-difference key, 2 the same a little stronger with the
	// edge pulled in, 3 plus a hard cut round the key colour.
	auto *presetLabel = new QLabel(tr("Auto Presets:"), chroma);
	presetLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	auto *presetRow = new QHBoxLayout;
	presetRow->setSpacing(10);
	QPushButton *presetButtons[3];
	for (int i = 0; i < 3; i++) {
		presetButtons[i] = new QPushButton(QString::number(i + 1), chroma);
		presetButtons[i]->setFixedWidth(44);
		presetRow->addWidget(presetButtons[i]);
	}
	presetRow->addStretch(1);
	cg->addWidget(presetLabel, 1, 0);
	cg->addLayout(presetRow, 1, 1, 1, 3);
	auto *filter = new QCheckBox(tr("Chroma Key Filter"), chroma);
	cg->addWidget(filter, 2, 1, 1, 3);
	connect(filter, &QCheckBox::toggled, this, [edit](bool on) { edit([on](ColourKey &k) { k.keyFilter = on; }); });
	auto rangeRow = [&](QGridLayout *grid, int at, const QString &name, int lo, int hi, int fallback, int ColourKey::*field) {
		return addValueRow(grid, at, name, lo, hi, lo, hi, 0, fallback,
				   [edit, field](double v) { edit([&](ColourKey &k) { k.*field = int(std::lround(v)); }); });
	};
	const ValueRow threshold = rangeRow(cg, 3, tr("Threshold:"), 0, 100, ChromaKey::DefaultThreshold, &ColourKey::threshold);
	const ValueRow keyGap = rangeRow(hg, 0, tr("Key Gap:"), 0, 64, ChromaKey::DefaultKeyGap, &ColourKey::keyGap);
	const ValueRow tolRed = rangeRow(hg, 1, tr("Tolerance Red:"), 0, 255, 0, &ColourKey::toleranceRed);
	const ValueRow tolGreen = rangeRow(hg, 2, tr("Tolerance Green:"), 0, 255, 0, &ColourKey::toleranceGreen);
	const ValueRow tolBlue = rangeRow(hg, 3, tr("Tolerance Blue:"), 0, 255, 0, &ColourKey::toleranceBlue);
	auto *aaLabel = new QLabel(tr("Anti Aliasing:"), chroma);
	aaLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	auto *antiAlias = new QComboBox(chroma);
	antiAlias->addItems({tr("Off"), tr("Low"), tr("Medium"), tr("High")});
	cg->addWidget(aaLabel, 4, 0);
	cg->addWidget(antiAlias, 4, 1, 1, 3);
	connect(antiAlias, &QComboBox::activated, this, [edit](int index) { edit([index](ColourKey &k) { k.antiAlias = index; }); });
	auto *viewMatte = new QCheckBox(tr("Show Matte (white = kept; also on the Output while ticked)"), chroma);
	hg->addWidget(viewMatte, 4, 1, 1, 3);
	connect(viewMatte, &QCheckBox::toggled, this, [edit](bool on) { edit([on](ColourKey &k) { k.viewMatte = on; }); });
	// Show Matte is only for adjusting: off again when this window closes.
	connect(chroma, &QObject::destroyed, engine, [engine = engine, id = input->id] {
		Input *in = engine->findInput(id); // (the input may be gone already)
		if (in && in->colourKey.viewMatte) {
			ColourKey k = in->colourKey;
			k.viewMatte = false;
			engine->setColourKey(in, k);
		}
	});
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

	auto *hint = new QLabel(tr("Start with preset 1 (2: stronger, softer edge) and raise Threshold until the screen is gone. "
				   "Taken out: black here (or the Background), transparent on Output."),
				page);
	hint->setWordWrap(true);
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

	auto refresh = [this, mode, chroma, luma, swatch, filter, threshold, keyGap, tolRed, tolGreen, tolBlue, antiAlias, viewMatte,
			lumaMin, lumaMinSmooth, lumaMax, lumaMaxSmooth] {
		const ColourKey &k = input->colourKey;
		{
			const QSignalBlocker b1(mode);
			mode->setCurrentIndex(k.mode == ColourKey::Mode::Chroma ? 1 : k.mode == ColourKey::Mode::Luma ? 2 : 0);
		}
		chroma->setVisible(k.mode == ColourKey::Mode::Chroma);
		luma->setVisible(k.mode == ColourKey::Mode::Luma);
		paintSwatch(swatch, k.keyType == QLatin1String("custom") ? k.colour : ColourKey::presetColour(k.keyType));
		{
			const QSignalBlocker b1(filter), b2(antiAlias), b3(viewMatte);
			filter->setChecked(k.keyFilter);
			antiAlias->setCurrentIndex(k.antiAlias);
			viewMatte->setChecked(k.viewMatte);
		}
		threshold.show(k.threshold);
		keyGap.show(k.keyGap);
		tolRed.show(k.toleranceRed);
		tolGreen.show(k.toleranceGreen);
		tolBlue.show(k.toleranceBlue);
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
		dialog.setWindowModality(Qt::WindowModal);
		if (dialog.exec() != QDialog::Accepted || !dialog.picked.isValid() || dialog.picked.toHsv().hsvHue() < 0)
			return; // cancelled, or a grey (no colour to key)
		const QColor picked = dialog.picked;
		edit([picked](ColourKey &k) {
			k.keyType = QStringLiteral("custom");
			k.colour = picked; // the screen's own shade: the key works relative to it
		});
		refresh();
	};
	for (int i = 0; i < 3; i++)
		connect(presetButtons[i], &QPushButton::clicked, this, [edit, refresh, i] {
			edit([i](ColourKey &k) { k.applyPreset(i + 1); });
			refresh();
		});
	connect(pick, &QPushButton::clicked, this, pickColour);
	connect(swatch, &QPushButton::clicked, this, pickColour);
	connect(reset, &QPushButton::clicked, this, [this, refresh] {
		engine->setColourKey(input, ColourKey());
		refresh();
	});
	refresh();
	return page;
}
