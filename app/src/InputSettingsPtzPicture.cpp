// Input Settings > PTZ > "PTZ Picture" tab (docs/26): the camera's own picture settings (exposure,
// colour, sharpness, noise reduction...) over VISCA, read from the camera when the tab opens and sent
// to it as they change. The camera is the one set up at the top of the PTZ page; a camera driven
// through NDI is reached over VISCA at the same address (most NDI PTZ cameras also accept VISCA).
//
// Layout:
//   [ status · VISCA port (NDI cameras only) · Read from camera ]
//   [ the camera's picture (see the change) ] [ Exposure / Colour / Picture, scrolling ]
#include "InputSettingsDialog.hpp"

#include "Engine.hpp"
#include "Ptz.hpp"
#include "PtzManager.hpp"
#include "PtzPicture.hpp"
#include "InputSettingsWidgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <memory>

namespace {

// What the tab keeps: the camera it talks to, and one control per setting.
struct PictureTab : QObject {
	using QObject::QObject;
	std::unique_ptr<Ptz::Camera> own; // a VISCA connection of this tab's own (NDI cameras)
	QPointer<Ptz::Camera> shared;     // the input's PTZ camera when it speaks VISCA
	struct Row {
		const PtzPicture::Setting *setting = nullptr;
		QWidget *field = nullptr;
		QLabel *label = nullptr;
		QSpinBox *number = nullptr;
		QTimer *send = nullptr; // a slider sends its value a moment after it stops moving
		int value = -1;
	};
	std::vector<Row> rows;
	bool loading = false;
	bool readOnce = false;
	Ptz::Camera *camera() const { return own ? own.get() : shared.data(); }
};

// Reads the settings the first time the tab is shown (not while the PTZ page opens on Control).
class ShowWatch : public QObject {
public:
	ShowWatch(QWidget *watched, std::function<void()> shown) : QObject(watched), onShown(std::move(shown))
	{
		watched->installEventFilter(this);
	}

protected:
	bool eventFilter(QObject *, QEvent *event) override
	{
		if (event->type() == QEvent::Show && onShown)
			onShown();
		return false;
	}

private:
	std::function<void()> onShown;
};

// The camera's picture in the output's shape, as large as fits the space it is given, at the top.
// Asks nothing of the window (no height-for-width): the window never changes size on this tab.
class FitPicture : public QWidget {
public:
	FitPicture(QWidget *picture, Engine *engine, QWidget *parent) : QWidget(parent), picture(picture), engine(engine)
	{
		picture->setParent(this);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored); // all the width the settings leave
		setMinimumSize(320, 180);
	}

protected:
	void resizeEvent(QResizeEvent *) override
	{
		const double aspect = double(engine->baseWidth()) / double(std::max(1u, engine->baseHeight()));
		int w = width(), h = int(std::lround(w / aspect));
		if (h > height()) {
			h = height();
			w = int(std::lround(h * aspect));
		}
		picture->setGeometry(0, 0, w, h);
	}

private:
	QWidget *picture;
	Engine *engine;
};

QFrame *groupBox(const QString &title, QWidget *parent, QGridLayout **grid)
{
	auto *box = new QFrame(parent);
	box->setObjectName("ptzGroup");
	box->setStyleSheet(QStringLiteral("QFrame#ptzGroup { background: #262C33; border-radius: 6px; }"));
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(14, 10, 14, 14);
	v->setSpacing(10);
	auto *heading = new QLabel(title, box);
	heading->setStyleSheet(QStringLiteral("font-weight: 700; font-size: 11pt; color: #FFFFFF; background: transparent;"));
	v->addWidget(heading);
	*grid = new QGridLayout;
	(*grid)->setHorizontalSpacing(10);
	(*grid)->setVerticalSpacing(9);
	(*grid)->setColumnStretch(1, 1);
	v->addLayout(*grid);
	v->addStretch(1);
	return box;
}

} // namespace

QWidget *InputSettingsDialog::ptzPictureTab(std::function<QString()> address)
{
	PtzManager *ptz = engine->ptz();
	const int selfId = input->id;
	auto *tab = new QWidget;
	auto *outer = new QVBoxLayout(tab);
	outer->setContentsMargins(10, 10, 10, 10);
	outer->setSpacing(10);
	auto *state = new PictureTab(tab);

	// --- One line: where it is talking, the VISCA port for NDI cameras, Read --------------------
	auto *top = new QHBoxLayout;
	auto *status = new QLabel(tab);
	status->setStyleSheet(QStringLiteral("font-weight: 600;"));
	status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // never widens the window
	auto *portLabel = new QLabel(tr("VISCA port"), tab);
	auto *port = new QSpinBox(tab);
	port->setRange(1, 65535);
	port->setValue(Ptz::defaultPort(Ptz::Protocol::ViscaSony));
	port->setButtonSymbols(QAbstractSpinBox::NoButtons);
	port->setFixedWidth(68);
	auto *connect = new QPushButton(tr("Connect"), tab);
	auto *read = new QPushButton(tr("Read from camera"), tab);
	top->addWidget(status, 1);
	top->addWidget(portLabel);
	top->addWidget(port);
	top->addWidget(connect);
	top->addSpacing(10);
	top->addWidget(read);
	outer->addLayout(top);
	auto *note = new QLabel(tr("The camera's own settings: kept in the camera, not in the project. What the camera does not have is "
				   "greyed out."),
				tab);
	note->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); // one line; never widens the window
	note->setStyleSheet(QStringLiteral("color: #AEB7C2;"));
	outer->addWidget(note);

	// --- The camera's picture on the left (to see each change), the settings on the right ---------
	auto *body = new QHBoxLayout;
	body->setSpacing(14);
	outer->addLayout(body, 1);
	auto *left = new QVBoxLayout;
	left->addWidget(new FitPicture(SettingsWidgets::previewOf(engine, input, tab), engine, tab), 1);
	body->addLayout(left, 1); // the picture takes all the room the settings leave
	auto *scroll = new QScrollArea(tab);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *inner = new QWidget(scroll);
	auto *column = new QVBoxLayout(inner);
	column->setContentsMargins(0, 0, 6, 0);
	column->setSpacing(10);
	scroll->setWidget(inner);
	// Its width comes from the split, never from its contents (the window must not grow on this tab).
	scroll->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
	scroll->setFixedWidth(410);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	body->addWidget(scroll);
	QHash<QString, QGridLayout *> grids;
	for (const char *g : {"Exposure", "Colour", "Focus", "Picture"}) {
		QGridLayout *grid = nullptr;
		column->addWidget(groupBox(tr(g), inner, &grid));
		grids.insert(QString::fromLatin1(g), grid);
	}
	column->addStretch(1);

	// Rows whose meaning depends on another setting (Iris only in Manual / Iris priority...).
	auto showDepending = [state] {
		for (PictureTab::Row &row : state->rows) {
			const QStringList &needs = row.setting->needs;
			if (needs.size() < 2)
				continue;
			bool shown = true;
			for (const PictureTab::Row &other : state->rows)
				if (other.setting->name == needs.first() && other.value >= 0)
					shown = needs.mid(1).contains(other.setting->choices.value(other.value));
			row.field->setVisible(shown);
			row.label->setVisible(shown);
		}
	};
	auto send = [state](PictureTab::Row &row, int value) {
		if (state->loading)
			return;
		row.value = value;
		Ptz::Camera *cam = state->camera();
		if (!cam)
			return;
		if (row.setting->command == 0x38 && row.setting->kind == PtzPicture::Setting::Choice)
			cam->setAutoFocus(value == 0); // the camera's own path: the PTZ Control tab's "Auto" follows
		else
			cam->command(PtzPicture::commandFor(*row.setting, value));
	};

	for (const PtzPicture::Setting &s : PtzPicture::settings()) {
		QGridLayout *grid = grids.value(s.group);
		const int at = grid->rowCount();
		PictureTab::Row row;
		row.setting = &s;
		row.label = new QLabel(s.kind == PtzPicture::Setting::Button ? QString() : s.name, tab);
		row.label->setStyleSheet(QStringLiteral("background: transparent;"));
		const size_t index = state->rows.size();
		switch (s.kind) {
		case PtzPicture::Setting::Choice: {
			auto *combo = new QComboBox(tab);
			combo->addItems(s.choices);
			QObject::connect(combo, &QComboBox::activated, state, [state, index, send, showDepending](int i) {
				send(state->rows[index], i);
				showDepending();
			});
			row.field = combo;
			break;
		}
		case PtzPicture::Setting::Toggle: {
			auto *box = new QCheckBox(tab);
			box->setStyleSheet(QStringLiteral("background: transparent;"));
			QObject::connect(box, &QCheckBox::toggled, state, [state, index, send](bool on) { send(state->rows[index], on ? 1 : 0); });
			row.field = box;
			break;
		}
		case PtzPicture::Setting::Value: {
			auto *line = new QWidget(tab);
			line->setStyleSheet(QStringLiteral("background: transparent;"));
			auto *h = new QHBoxLayout(line);
			h->setContentsMargins(0, 0, 0, 0);
			h->setSpacing(8);
			auto *slider = new QSlider(Qt::Horizontal, line);
			slider->setRange(s.min, s.max);
			row.number = new QSpinBox(line);
			row.number->setRange(s.min, s.max);
			row.number->setButtonSymbols(QAbstractSpinBox::NoButtons);
			row.number->setFixedWidth(s.max > 999 ? 64 : 46);
			row.number->setAlignment(Qt::AlignCenter);
			h->addWidget(slider, 1);
			h->addWidget(row.number);
			row.send = new QTimer(state);
			row.send->setSingleShot(true);
			row.send->setInterval(80);
			QObject::connect(slider, &QSlider::valueChanged, row.number, &QSpinBox::setValue);
			QObject::connect(row.number, &QSpinBox::valueChanged, slider, &QSlider::setValue);
			QObject::connect(row.number, &QSpinBox::valueChanged, state, [state, index](int) {
				if (!state->loading)
					state->rows[index].send->start();
			});
			QObject::connect(row.send, &QTimer::timeout, state, [state, index, send] {
				send(state->rows[index], state->rows[index].number->value());
			});
			row.field = line;
			break;
		}
		case PtzPicture::Setting::Button: {
			auto *button = new QPushButton(s.name, tab);
			QObject::connect(button, &QPushButton::clicked, state, [state, index] {
				if (Ptz::Camera *cam = state->camera())
					cam->command(PtzPicture::commandFor(*state->rows[index].setting, 0));
			});
			row.field = button;
			break;
		}
		}
		row.label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		grid->addWidget(row.label, at, 0);
		grid->addWidget(row.field, at, 1);
		state->rows.push_back(row);
	}

	// Reads every setting from the camera, one after the other (a camera answers one at a time).
	auto readAll = std::make_shared<std::function<void()>>();
	*readAll = [state, status, showDepending] {
		Ptz::Camera *cam = state->camera();
		if (!cam || cam->state() != Ptz::Camera::State::Connected)
			return;
		state->readOnce = true;
		status->setText(tr("Reading the camera's settings..."));
		auto pending = std::make_shared<int>(0);
		for (size_t i = 0; i < state->rows.size(); i++) {
			const QByteArray q = PtzPicture::inquiryFor(*state->rows[i].setting);
			if (q.isEmpty())
				continue;
			(*pending)++;
			QPointer<QObject> alive(state);
			cam->inquire(q, [alive, state, i, pending, status, showDepending](const QByteArray &reply) {
				if (!alive)
					return;
				PictureTab::Row &row = state->rows[i];
				const int v = PtzPicture::valueFrom(*row.setting, reply);
				row.value = v;
				state->loading = true;
				row.field->setEnabled(v >= 0);
				row.label->setEnabled(v >= 0);
				if (v >= 0) {
					if (auto *combo = qobject_cast<QComboBox *>(row.field))
						combo->setCurrentIndex(v);
					else if (auto *box = qobject_cast<QCheckBox *>(row.field))
						box->setChecked(v == 1);
					else if (row.number)
						row.number->setValue(v);
				}
				state->loading = false;
				if (--*pending == 0) {
					status->setText(QStringLiteral("●  ") + tr("Settings read from the camera"));
					showDepending();
				}
			});
		}
	};

	// The camera: the PTZ page's when it speaks VISCA; otherwise VISCA over IP to the address at the top
	// (or where the NDI picture comes from).
	auto cameraInput = [this, selfId]() -> Input * { return engine->findInput(selfId); };
	auto lastTarget = std::make_shared<QString>();
	auto setUp = [state, ptz, cameraInput, address, port, portLabel, connect, status, readAll, lastTarget](bool force) {
		Input *cam = cameraInput();
		Ptz::Camera *shared = cam ? ptz->camera(cam) : nullptr;
		const bool ownLink = !(shared && shared->speaksVisca());
		// Only when where it talks changed (the PTZ manager also reports moves, states...).
		QString target = ownLink ? QStringLiteral("visca:%1:%2").arg(address ? address() : QString()).arg(port->value())
					 : QStringLiteral("shared:%1").arg(quintptr(shared));
		if (!force && target == *lastTarget)
			return;
		*lastTarget = target;
		state->own.reset();
		state->shared = nullptr;
		for (QWidget *w : std::initializer_list<QWidget *>{portLabel, port, connect})
			w->setVisible(ownLink); // only an NDI camera needs its own VISCA port here
		if (!ownLink) {
			state->shared = shared;
		} else {
			Ptz::Settings s;
			s.protocol = Ptz::Protocol::ViscaSony;
			s.host = address ? address() : QString();
			if (s.host.isEmpty() && cam)
				s.host = ptz->suggestedHost(cam);
			s.port = port->value();
			if (s.host.isEmpty()) {
				status->setText(tr("Type the camera's IP at the top first."));
				return;
			}
			state->own = ptz->makeCamera(s);
		}
		Ptz::Camera *camera = state->camera();
		auto showState = [status, camera] {
			const bool on = camera->state() == Ptz::Camera::State::Connected;
			status->setStyleSheet(QStringLiteral("font-weight: 600; color: %1;").arg(on ? QStringLiteral("#3CC864") : QStringLiteral("#E8A33C")));
			status->setText(QStringLiteral("●  ") + camera->stateText() + QStringLiteral("  ·  VISCA ") + camera->settings().host);
		};
		QObject::connect(camera, &Ptz::Camera::stateChanged, status, showState);
		showState();
		state->readOnce = false;
		QObject::connect(camera, &Ptz::Camera::stateChanged, status, [state, camera, readAll] {
			if (!state->readOnce && camera->state() == Ptz::Camera::State::Connected)
				(*readAll)();
		});
		if (camera->state() == Ptz::Camera::State::Connected)
			(*readAll)();
	};
	QObject::connect(connect, &QPushButton::clicked, tab, [setUp] { setUp(true); });
	QObject::connect(read, &QPushButton::clicked, tab, [readAll] { (*readAll)(); });
	// Set up when the tab is first shown, and again when the PTZ connection at the top changes.
	auto started = std::make_shared<bool>(false);
	new ShowWatch(tab, [started, setUp] {
		if (!*started) {
			*started = true;
			setUp(true);
		}
	});
	QObject::connect(ptz, &PtzManager::changed, tab, [started, setUp] {
		if (*started)
			setUp(false);
	});
	return tab;
}
