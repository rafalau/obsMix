// Input Settings > Camera (docs/12): the webcam's own controls, as in the camera settings window the
// operator knows - exposure (auto / manual time), white balance (auto / temperature), focus (auto /
// distance), brightness, contrast, saturation, sharpness, gain, backlight, power-line frequency, zoom.
// Linux: the camera's picture on top and the V4L2 controls the driver offers (CameraControls), read when
// the page opens and written as they change, kept with the project and set again when the camera opens. Windows: a button opens the
// camera driver's own settings window.
#include "InputSettingsDialog.hpp"

#include "CameraControls.hpp"
#include "Engine.hpp"
#include "InputSettingsWidgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <map>
#include <memory>

namespace {

// One row per control, to show what the device says after each change.
struct ControlRow {
	CameraControls::Control control;
	SettingsWidgets::ValueRow value; // Integer
	QCheckBox *check = nullptr;      // Boolean
	QComboBox *menu = nullptr;       // Menu
	QLabel *label = nullptr;

	void show(const CameraControls::Control &c)
	{
		control = c;
		if (value.slider)
			value.show(double(c.value));
		if (check) {
			const QSignalBlocker block(check);
			check->setChecked(c.value != 0);
		}
		if (menu) {
			const QSignalBlocker block(menu);
			menu->setCurrentIndex(std::max(0, menu->findData(c.value)));
		}
		// Greyed while the driver ignores it (a manual value while its automatic mode is on).
		const bool on = !c.inactive;
		if (value.slider)
			value.setEnabled(on);
		for (QWidget *w : {static_cast<QWidget *>(check), static_cast<QWidget *>(menu), static_cast<QWidget *>(label)})
			if (w)
				w->setEnabled(on);
	}
};

struct CameraPage : QObject {
	using QObject::QObject;
	std::map<uint32_t, std::shared_ptr<ControlRow>> rows;
};

} // namespace

QWidget *InputSettingsDialog::cameraPage()
{
	auto *page = new QWidget;
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(16, 14, 16, 14);
	l->setSpacing(10);

	if (!CameraControls::supported()) {
		auto *info = new QLabel(tr("The camera's own settings (exposure, white balance, focus...) are in its "
					   "driver's window."),
					page);
		info->setWordWrap(true);
		auto *open = new QPushButton(tr("Camera Settings..."), page);
		l->addWidget(info);
		l->addWidget(open, 0, Qt::AlignLeft);
		l->addStretch(1);
		connect(open, &QPushButton::clicked, this, [this] { engine->openCameraDriverWindow(input); });
		return page;
	}

	auto *top = new QHBoxLayout;
	auto *status = new QLabel(tr("Reading the camera..."), page);
	auto *defaults = new QPushButton(tr("Defaults"), page);
	top->addWidget(status, 1);
	top->addWidget(defaults);
	l->addLayout(top);
	// The camera's picture, to see each change while adjusting it.
	l->addWidget(SettingsWidgets::previewOf(engine, input, page), 2);

	auto *scroll = new QScrollArea(page);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *holder = new QWidget;
	auto *grid = new QGridLayout(holder);
	grid->setColumnStretch(1, 1);
	grid->setVerticalSpacing(6);
	scroll->setWidget(holder);
	l->addWidget(scroll, 3);

	auto *state = new CameraPage(page);
	const QString device = engine->cameraDeviceOf(input);
	QPointer<QWidget> guard(page);

	// Reads the controls again (after a change: an automatic mode greys or frees others) and shows them.
	auto reread = std::make_shared<std::function<void()>>();
	*reread = [this, device, state, guard] {
		engine->askDevices(
			state, [device] { return QVariant::fromValue(CameraControls::list(device)); },
			[state, guard](const QVariant &v) {
				if (!guard)
					return;
				for (const CameraControls::Control &c : v.value<QList<CameraControls::Control>>())
					if (auto it = state->rows.find(c.id); it != state->rows.end())
						it->second->show(c);
			});
	};

	auto change = [this, reread, guard](uint32_t id, int value) {
		engine->setCameraControl(input, id, value, [reread, guard] {
			if (guard)
				(*reread)();
		});
	};

	engine->askDevices(
		state, [device] { return QVariant::fromValue(CameraControls::list(device)); },
		[this, state, grid, holder, status, change, guard](const QVariant &v) {
			if (!guard)
				return;
			const QList<CameraControls::Control> controls = v.value<QList<CameraControls::Control>>();
			if (controls.isEmpty()) {
				status->setText(input->deviceMissing ? tr("The camera is not connected.")
								     : tr("This camera has no settings of its own."));
				return;
			}
			status->setText(tr("Changes go to the camera at once and are kept with the project."));
			int r = 0;
			QString group;
			for (const CameraControls::Control &c : controls) {
				if (c.group != group) {
					group = c.group;
					auto *heading = new QLabel(group, holder);
					QFont f = heading->font();
					f.setBold(true);
					heading->setFont(f);
					grid->addWidget(heading, r++, 0, 1, 4);
				}
				auto row = std::make_shared<ControlRow>();
				const uint32_t id = c.id;
				switch (c.kind) {
				case CameraControls::Control::Kind::Integer:
					row->value = SettingsWidgets::addValueRow(
						grid, r, c.name, c.minimum, c.maximum, c.minimum, c.maximum, 0, c.defaultValue,
						[change, id](double value) { change(id, int(std::lround(value))); });
					break;
				case CameraControls::Control::Kind::Boolean:
					row->label = new QLabel(c.name, holder);
					row->label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
					row->check = new QCheckBox(holder);
					grid->addWidget(row->label, r, 0);
					grid->addWidget(row->check, r, 1);
					connect(row->check, &QCheckBox::toggled, holder, [change, id](bool on) { change(id, on ? 1 : 0); });
					break;
				case CameraControls::Control::Kind::Menu:
					row->label = new QLabel(c.name, holder);
					row->label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
					row->menu = new QComboBox(holder);
					for (const auto &[value, name] : c.choices)
						row->menu->addItem(name, value);
					grid->addWidget(row->label, r, 0);
					grid->addWidget(row->menu, r, 1, 1, 2);
					connect(row->menu, &QComboBox::currentIndexChanged, holder, [change, id, menu = row->menu] {
						change(id, menu->currentData().toInt());
					});
					break;
				}
				row->show(c);
				state->rows[id] = row;
				r++;
			}
			grid->setRowStretch(r, 1);
		});

	// Every control back to the camera's default, and nothing of the operator's kept.
	connect(defaults, &QPushButton::clicked, page, [this, state, change] {
		for (const auto &[id, row] : state->rows)
			change(id, row->control.defaultValue);
		engine->forgetCameraControls(input);
	});
	return page;
}
