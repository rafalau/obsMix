#pragma once

// Pieces shared by the Input Settings pages (Position, Colour Adjust, Colour Key): a value row
// (label, slider, number, Reset), the input's preview with the project's aspect, a colour swatch.
#include "Engine.hpp"
#include "ObsDisplay.hpp"
#include "Widgets.hpp"

#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSlider>

#include <algorithm>
#include <cmath>
#include <functional>

namespace SettingsWidgets {

constexpr int SliderSteps = 1000; // slider units per 1.0 of a value

// The input's picture with the project's aspect: the black area is exactly the output frame, so
// a transparent input (Blank) shows where its layers sit, like the Preview and Output monitors.
inline QWidget *previewOf(Engine *engine, Input *input, QWidget *parent, ObsDisplay **displayOut = nullptr)
{
	auto *display = new ObsDisplay(ObsDisplay::Mode::Source);
	if (displayOut)
		*displayOut = display;
	display->setSource(input->sceneSource());
	auto *box = new AspectBox(display, 0, parent);
	box->setCentred(true);
	box->setMinimumHeight(180);
	box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	auto aspect = [engine, box] {
		box->setAspect(double(engine->baseWidth()) / double(std::max(1u, engine->baseHeight())));
	};
	aspect();
	QObject::connect(engine, &Engine::videoFormatChanged, box, aspect);
	return box;
}

// A value with a slider, a number box and Reset, all kept in step.
struct ValueRow {
	QSlider *slider = nullptr;
	QDoubleSpinBox *box = nullptr;
	QPushButton *reset = nullptr;
	QLabel *label = nullptr;

	void show(double value) const
	{
		const QSignalBlocker b1(slider), b2(box);
		box->setValue(value);
		slider->setValue(int(std::lround(value * SliderSteps)));
	}
	void setEnabled(bool on) const
	{
		for (QWidget *w : {static_cast<QWidget *>(slider), static_cast<QWidget *>(box),
				   static_cast<QWidget *>(reset), static_cast<QWidget *>(label)})
			if (w)
				w->setEnabled(on);
	}
};

inline ValueRow addValueRow(QGridLayout *grid, int row, const QString &name, double sliderMin, double sliderMax,
		     double boxMin, double boxMax, int decimals, double fallback,
		     const std::function<void(double)> &changed, bool bold = false)
{
	ValueRow r;
	QWidget *parent = grid->parentWidget();
	r.label = new QLabel(name, parent);
	r.label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	if (bold) {
		QFont f = r.label->font();
		f.setBold(true);
		r.label->setFont(f);
	}
	r.slider = new QSlider(Qt::Horizontal, parent);
	r.slider->setRange(int(sliderMin * SliderSteps), int(sliderMax * SliderSteps));
	r.slider->setMinimumWidth(160);
	r.box = new QDoubleSpinBox(parent);
	r.box->setRange(boxMin, boxMax);
	r.box->setDecimals(decimals);
	r.box->setSingleStep(decimals ? std::pow(10.0, -std::min(decimals, 2)) : 1.0);
	r.box->setFixedWidth(84);
	r.box->setKeyboardTracking(false);
	r.reset = new QPushButton(QObject::tr("Reset"), parent);
	grid->addWidget(r.label, row, 0);
	grid->addWidget(r.slider, row, 1);
	grid->addWidget(r.box, row, 2);
	grid->addWidget(r.reset, row, 3);

	QSlider *slider = r.slider;
	QDoubleSpinBox *box = r.box;
	QObject::connect(slider, &QSlider::valueChanged, box, [box, changed](int v) {
		const double value = double(v) / SliderSteps;
		const QSignalBlocker block(box);
		box->setValue(value);
		changed(value);
	});
	QObject::connect(box, &QDoubleSpinBox::valueChanged, slider, [slider, changed](double value) {
		const QSignalBlocker block(slider);
		slider->setValue(int(std::lround(value * SliderSteps)));
		changed(value);
	});
	QObject::connect(r.reset, &QPushButton::clicked, box, [box, fallback] { box->setValue(fallback); });
	return r;
}

inline void paintSwatch(QPushButton *swatch, const QColor &c)
{
	swatch->setStyleSheet(
		QStringLiteral("QPushButton#swatch { background: %1; border: 1px solid #4A5664; }").arg(c.name()));
}


// A picture kept in the output's shape (16:9...) as wide as it is given, black around (PTZ tabs).
class PictureHolder : public QWidget {
public:
	PictureHolder(QWidget *picture, Engine *engine, QWidget *parent) : QWidget(parent), picture(picture), engine(engine)
	{
		picture->setParent(this);
		QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
		policy.setHeightForWidth(true);
		setSizePolicy(policy);
		// Paints its own (black) background: no leftovers of other pages around the picture.
		for (QWidget *w : {static_cast<QWidget *>(this), picture}) {
			w->setAutoFillBackground(true);
			QPalette p = w->palette();
			p.setColor(QPalette::Window, Qt::black);
			w->setPalette(p);
		}
	}
	bool hasHeightForWidth() const override { return true; }
	int heightForWidth(int w) const override
	{
		return int(std::lround(w * double(engine->baseHeight()) / double(std::max(1u, engine->baseWidth()))));
	}
	QSize sizeHint() const override { return QSize(640, heightForWidth(640)); }
	QSize minimumSizeHint() const override { return QSize(320, heightForWidth(320)); }

protected:
	void resizeEvent(QResizeEvent *) override { picture->setGeometry(rect()); }

private:
	QWidget *picture;
	Engine *engine;
};

} // namespace SettingsWidgets
