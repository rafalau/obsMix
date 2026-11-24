// Title Designer > Properties > Ticker (docs/14): a text that runs across its box.
#include "TitleDesignerPanels.hpp"

#include "TitleDesigner.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>

void TitleProperties::addTickerSection()
{
	QWidget *ticker = section(tr("Ticker"), [](const Title::Element &e) { return e.kind == Title::Element::Text; });
	auto *form = static_cast<QFormLayout *>(ticker->layout());

	auto *on = new QCheckBox(tr("Run the text across its box"), ticker);
	form->addRow(QString(), on);
	connect(on, &QCheckBox::toggled, this, [this](bool v) {
		if (!loading)
			designer->changeSelected([v](Title::Element &e) {
				e.ticker.on = v;
				if (v)
					e.wrap = false; // one line
			});
	});
	loaders << [on](const Title::Element &e) { on->setChecked(e.ticker.on); };

	auto *direction = new QComboBox(ticker);
	direction->addItems({tr("Right to left"), tr("Left to right")});
	form->addRow(tr("Direction"), direction);
	connect(direction, &QComboBox::currentIndexChanged, this, [this](int i) {
		if (!loading)
			designer->changeSelected([i](Title::Element &e) { e.ticker.toRight = i == 1; });
	});
	loaders << [direction](const Title::Element &e) { direction->setCurrentIndex(e.ticker.toRight ? 1 : 0); };

	auto *mode = new QComboBox(ticker);
	mode->addItems({tr("Continuous (repeats with a gap)"), tr("Pass (all the way out, then again)")});
	form->addRow(tr("Mode"), mode);
	connect(mode, &QComboBox::currentIndexChanged, this, [this](int i) {
		if (!loading)
			designer->changeSelected([i](Title::Element &e) { e.ticker.continuous = i == 0; });
	});
	loaders << [mode](const Title::Element &e) { mode->setCurrentIndex(e.ticker.continuous ? 0 : 1); };

	QDoubleSpinBox *speed = number(ticker, tr("Speed (px/s)"), 1, 5000, 0, [](const Title::Element &e) { return e.ticker.speed; },
	       [](Title::Element &e, double v) { e.ticker.speed = v; });
	QDoubleSpinBox *gap = number(ticker, tr("Gap (px)"), 0, 10000, 0, [](const Title::Element &e) { return e.ticker.gap; },
				     [](Title::Element &e, double v) { e.ticker.gap = v; });

	// The settings only matter while it runs; the gap only when continuous.
	loaders << [direction, mode, speed, gap](const Title::Element &e) {
		for (QWidget *w : std::initializer_list<QWidget *>{direction, mode, speed})
			w->setEnabled(e.ticker.on);
		gap->setEnabled(e.ticker.on && e.ticker.continuous);
	};
}
