#include "CallCameraPanel.hpp"

#include <QCheckBox>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {
constexpr int SliderSteps = 1000; // at most; fewer when the camera's own step is coarser
}

CallCameraPanel::CallCameraPanel(QWidget *parent) : QGroupBox(tr("Guest Camera"), parent)
{
	auto *l = new QVBoxLayout(this);
	none = new QLabel(tr("The guest's camera has no controls the browser can set (or no guest yet)."), this);
	none->setWordWrap(true);
	none->setStyleSheet("color: #9AA4AE;");
	l->addWidget(none);
	rows = new QVBoxLayout;
	l->addLayout(rows);
	auto *reset = new QPushButton(tr("Back to Automatic"), this);
	l->addWidget(reset, 0, Qt::AlignLeft);
	connect(reset, &QPushButton::clicked, this, [this] {
		wanted = {};
		emit changed(wanted);
	});
	send = new QTimer(this);
	send->setSingleShot(true);
	send->setInterval(120); // a dragged slider: a few updates a second, not one per pixel
	connect(send, &QTimer::timeout, this, [this] { emit changed(wanted); });
}

void CallCameraPanel::emitSoon()
{
	if (!updating)
		send->start();
}

double CallCameraPanel::valueOf(const Row &row) const
{
	const int steps = row.slider->maximum();
	return row.min + (row.max - row.min) * row.slider->value() / std::max(steps, 1);
}

void CallCameraPanel::showValue(Row &row, double v)
{
	if (row.valueKey == QLatin1String("colorTemperature"))
		row.value->setText(QStringLiteral("%1 K").arg(std::lround(v)));
	else if (row.valueKey == QLatin1String("exposureTime")) // in 100 microseconds
		row.value->setText(QStringLiteral("%1 ms").arg(v / 10.0, 0, 'f', 1));
	else if (row.step > 0 && row.step < 1)
		row.value->setText(QString::number(v, 'f', 2));
	else
		row.value->setText(QString::number(std::lround(v)));
}

void CallCameraPanel::addRow(const QJsonObject &caps, const QString &title, const QString &modeKey, const QString &valueKey)
{
	const QJsonObject range = caps[valueKey].toObject();
	const QJsonArray modes = caps[modeKey].toObject()["modes"].toArray();
	const bool hasMode = !modeKey.isEmpty() && modes.contains(QStringLiteral("manual"));
	const bool hasValue = range.contains(QStringLiteral("min"));
	if (!hasValue && !hasMode)
		return;
	Row row;
	row.modeKey = hasMode ? modeKey : QString();
	row.valueKey = hasValue ? valueKey : QString();
	auto *grid = new QGridLayout;
	grid->setColumnStretch(2, 1);
	auto *name = new QLabel(title, this);
	name->setMinimumWidth(110);
	grid->addWidget(name, 0, 0);
	if (hasMode) {
		row.automatic = new QCheckBox(tr("Auto"), this);
		grid->addWidget(row.automatic, 0, 1);
	}
	if (hasValue) {
		row.min = range["min"].toDouble();
		row.max = range["max"].toDouble();
		row.step = range["step"].toDouble();
		const int steps = row.step > 0 ? int(std::min<double>(SliderSteps, std::round((row.max - row.min) / row.step)))
						: SliderSteps;
		row.slider = new QSlider(Qt::Horizontal, this);
		row.slider->setRange(0, std::max(steps, 1));
		row.value = new QLabel(this);
		row.value->setMinimumWidth(70);
		grid->addWidget(row.slider, 0, 2);
		grid->addWidget(row.value, 0, 3);
	}
	rows->addLayout(grid);
	const int index = int(list.size());
	list.append(row);
	if (row.automatic)
		connect(row.automatic, &QCheckBox::toggled, this, [this, index](bool on) {
			Row &r = list[index];
			// Auto: the old fixed value is forgotten. Manual: only the mode - the camera stays where its
			// automatic was, the page reports that value and the slider starts there.
			if (!r.valueKey.isEmpty())
				wanted.remove(r.valueKey);
			if (on)
				wanted.remove(r.modeKey);
			else
				wanted[r.modeKey] = QStringLiteral("manual");
			if (r.slider)
				r.slider->setEnabled(!on);
			emitSoon();
		});
	if (row.slider)
		connect(row.slider, &QSlider::valueChanged, this, [this, index] {
			Row &r = list[index];
			const double v = valueOf(r);
			showValue(r, v);
			if (updating)
				return;
			wanted[r.valueKey] = v;
			if (!r.modeKey.isEmpty())
				wanted[r.modeKey] = QStringLiteral("manual"); // a fixed value needs its manual mode
			emitSoon();
		});
}

void CallCameraPanel::rebuild(const QJsonObject &caps)
{
	// Out with the old camera's rows.
	while (QLayoutItem *item = rows->takeAt(0)) {
		if (QLayout *grid = item->layout()) {
			while (QLayoutItem *child = grid->takeAt(0)) {
				delete child->widget();
				delete child;
			}
		}
		delete item;
	}
	list.clear();
	addRow(caps, tr("White balance"), QStringLiteral("whiteBalanceMode"), QStringLiteral("colorTemperature"));
	addRow(caps, tr("Exposure"), QStringLiteral("exposureMode"), QStringLiteral("exposureTime"));
	addRow(caps, tr("Exposure level"), QString(), QStringLiteral("exposureCompensation"));
	addRow(caps, tr("Focus"), QStringLiteral("focusMode"), QStringLiteral("focusDistance"));
	addRow(caps, tr("Brightness"), QString(), QStringLiteral("brightness"));
	addRow(caps, tr("Contrast"), QString(), QStringLiteral("contrast"));
	addRow(caps, tr("Saturation"), QString(), QStringLiteral("saturation"));
	addRow(caps, tr("Sharpness"), QString(), QStringLiteral("sharpness"));
	addRow(caps, tr("Zoom"), QString(), QStringLiteral("zoom"));
	none->setVisible(list.isEmpty());
}

void CallCameraPanel::show(const QJsonObject &caps, const QJsonObject &now, const QJsonObject &wantedNow)
{
	const QString capsText = QString::fromUtf8(QJsonDocument(caps).toJson(QJsonDocument::Compact));
	if (capsText != shownCaps) {
		shownCaps = capsText;
		rebuild(caps);
	}
	// Not while the operator is moving something (the page has not answered yet).
	if (send->isActive())
		return;
	for (const Row &r : list)
		if (r.slider && r.slider->isSliderDown())
			return;
	updating = true;
	wanted = wantedNow;
	for (Row &r : list) {
		const bool manual = !r.modeKey.isEmpty() && wanted[r.modeKey].toString() == QLatin1String("manual");
		if (r.automatic) {
			r.automatic->setChecked(!manual);
			if (r.slider)
				r.slider->setEnabled(manual);
		}
		if (r.slider) {
			// The value asked for, else what the camera is doing now (its automatic value).
			const double v = wanted.contains(r.valueKey) ? wanted[r.valueKey].toDouble() : now[r.valueKey].toDouble(r.min);
			const int pos = int(std::lround((v - r.min) / std::max(r.max - r.min, 1e-9) * r.slider->maximum()));
			r.slider->setValue(std::clamp(pos, 0, r.slider->maximum()));
			showValue(r, v);
		}
	}
	updating = false;
}
