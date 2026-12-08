// Settings > Outputs / NDI / OMT / SRT / RTSP (docs/20, 21, 22, 34): what the Fullscreen shows, a row per
// output (4) with its source, NDI, SRT and RTSP On / Off and a gear button with the SRT and RTSP settings, and the
// MultiView layout. Output 1 is the Program with the Master audio (what recording and streaming use).
#include "SettingsDialog.hpp"
#include "Widgets.hpp"

#include "Engine.hpp"
#include "Icons.hpp"
#include "Ndi.hpp"
#include "Omt.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHostInfo>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QPushButton>
#include <QVBoxLayout>

#include <memory>

namespace {

// SRT quality list (H.264: OBS's SRT output sends H.264 + AAC).
struct Quality {
	const char *label;
	int videoKbps, audioKbps;
};
const Quality Qualities[] = {
	{"H264 10mbps AAC 384kbps", 10000, 384}, {"H264 8mbps AAC 384kbps", 8000, 384},
	{"H264 6mbps AAC 128kbps", 6000, 128},   {"H264 4mbps AAC 128kbps", 4000, 128},
	{"H264 2,5mbps AAC 128kbps", 2500, 128}, {"H264 1,5mbps AAC 128kbps", 1500, 128},
};

QPushButton *onOff(bool on, QWidget *parent)
{
	auto *b = new QPushButton(parent);
	b->setObjectName("onoff");
	b->setCheckable(true);
	b->setChecked(on);
	b->setText(on ? QObject::tr("On") : QObject::tr("Off"));
	QObject::connect(b, &QPushButton::toggled, b, [b](bool v) { b->setText(v ? QObject::tr("On") : QObject::tr("Off")); });
	return b;
}

QComboBox *qualityBox(int videoKbps, int audioKbps, QWidget *parent)
{
	auto *quality = new QComboBox(parent);
	int current = -1;
	for (const Quality &q : Qualities) {
		quality->addItem(QString::fromLatin1(q.label), QPoint(q.videoKbps, q.audioKbps));
		if (q.videoKbps == videoKbps && q.audioKbps == audioKbps)
			current = quality->count() - 1;
	}
	if (current < 0) {
		quality->addItem(QObject::tr("H264 %1kbps AAC %2kbps").arg(videoKbps).arg(audioKbps), QPoint(videoKbps, audioKbps));
		current = quality->count() - 1;
	}
	quality->setCurrentIndex(current);
	return quality;
}

// A menu that stays open while its overlays are ticked one after another.
class TickMenu : public QMenu {
public:
	using QMenu::QMenu;

protected:
	void mouseReleaseEvent(QMouseEvent *event) override
	{
		QAction *action = actionAt(event->position().toPoint());
		if (action && action->isEnabled() && action->isCheckable())
			action->trigger();
		else
			QMenu::mouseReleaseEvent(event);
	}
};

// "All On", "All Off", "1, 2 On" or "3 Off" (the shorter list); its menu ticks them. Writes to `overlays` (bit 0 =
// overlay 1), which `owner` keeps alive.
QPushButton *overlaysButton(uint8_t *overlays, std::shared_ptr<void> owner, QWidget *parent)
{
	auto *button = new QPushButton(parent);
	button->setMinimumWidth(150);
	auto *menu = new TickMenu(button);
	QList<QAction *> actions;
	for (int i = 0; i < Engine::OverlayCount; i++) {
		QAction *a = menu->addAction(QObject::tr("Overlay %1").arg(i + 1));
		a->setCheckable(true);
		actions << a;
	}
	menu->addSeparator();
	auto show = [button, overlays, actions, owner] {
		QStringList on, off;
		for (int i = 0; i < actions.size(); i++) {
			const bool ticked = *overlays & (1 << i);
			actions[i]->setChecked(ticked);
			(ticked ? on : off) << QString::number(i + 1);
		}
		button->setText(on.isEmpty()                ? QObject::tr("All Off")
				: off.isEmpty()               ? QObject::tr("All On")
				: off.size() < on.size()      ? QObject::tr("%1 Off").arg(off.join(QStringLiteral(", ")))
							      : QObject::tr("%1 On").arg(on.join(QStringLiteral(", "))));
	};
	for (int i = 0; i < actions.size(); i++)
		QObject::connect(actions[i], &QAction::triggered, button, [overlays, show, i](bool on) {
			*overlays = uint8_t(on ? *overlays | (1 << i) : *overlays & ~(1 << i));
			show();
		});
	for (const auto &[text, value] : {std::pair(QObject::tr("Turn All On"), 0xFF), std::pair(QObject::tr("Turn All Off"), 0)})
		QObject::connect(menu->addAction(text), &QAction::triggered, button, [overlays, show, value = value] {
			*overlays = uint8_t(value);
			show();
		});
	show();
	button->setMenu(menu);
	return button;
}

// The gear button of an output: SRT Settings and RTSP Settings. Edits `output` (and the RTSP port
// of all outputs) only on OK.
bool editOutput(QWidget *parent, AudioEngine *mixer, int number, OutputSettings *output, int *rtspPort)
{
	SrtSettings *settings = &output->srtSettings;
	bool enabledValue = output->srt;
	bool *enabled = &enabledValue;
	PageDialog d(parent);
	d.setWindowModality(Qt::WindowModal); // only Settings waits for it, not the main window
	d.setWindowTitle(QObject::tr("Output Settings"));
	d.resize(640, 520);
	auto *page = new FormPage;
	auto *enable = new QCheckBox(QObject::tr("Enable SRT"), page);
	enable->setChecked(*enabled);
	page->addField(enable);
	auto *type = new QComboBox(page);
	type->addItem(QObject::tr("Caller"), int(SrtSettings::Mode::Caller));
	type->addItem(QObject::tr("Listener"), int(SrtSettings::Mode::Listener));
	type->addItem(QObject::tr("Rendezvous"), int(SrtSettings::Mode::Rendezvous));
	type->setCurrentIndex(type->findData(int(settings->mode)));
	page->addRow(QObject::tr("Type"), type, true);
	auto *host = new QLineEdit(settings->host, page);
	host->setPlaceholderText(QObject::tr("IP or name of the receiver"));
	page->addRow(QObject::tr("Hostname"), host);
	auto *port = new QLineEdit(QString::number(settings->port), page);
	port->setValidator(new QIntValidator(1, 65535, port));
	page->addRow(QObject::tr("Port"), port);
	auto *latency = new QLineEdit(QString::number(settings->latencyMs), page);
	latency->setValidator(new QIntValidator(20, 8000, latency));
	page->addRow(QObject::tr("Latency (Milliseconds)"), latency);
	auto *passphrase = new QLineEdit(settings->passphrase, page);
	page->addRow(QObject::tr("Passphrase"), passphrase);
	auto *keyLength = new QComboBox(page);
	for (int k : {16, 24, 32})
		keyLength->addItem(QString::number(k), k);
	keyLength->setCurrentIndex(keyLength->findData(settings->keyLength));
	page->addRow(QObject::tr("Key Length"), keyLength);
	auto *streamId = new QLineEdit(settings->streamId, page);
	page->addRow(QObject::tr("Stream ID"), streamId);
	page->addSpacing();
	QComboBox *quality = qualityBox(settings->videoKbps, settings->audioKbps, page);
	page->addRow(QObject::tr("Quality"), quality, true);
	// Master or a bus that is on (the chosen one too when it was turned off since, marked).
	auto *sound = new QComboBox(page);
	sound->addItem(QObject::tr("Master"), 0);
	for (int b = 0; b < AudioEngine::BusCount; b++) {
		const bool on = mixer->bus(b).enabled;
		if (on || settings->audioMix == b + 1)
			sound->addItem((on ? QObject::tr("Bus %1") : QObject::tr("Bus %1 (off: no sound)")).arg(mixer->busLabel(b)), b + 1);
	}
	sound->setCurrentIndex(std::max(0, sound->findData(settings->audioMix)));
	page->addRow(QObject::tr("Audio Source"), sound, true);
	auto *hardware = new QCheckBox(QObject::tr("Use Hardware Encoder"), page);
	hardware->setChecked(settings->hardwareEncoder);
	page->addField(hardware);
	page->addNote(QObject::tr("Listener: the receiver connects to this computer on the Port. Caller: this computer "
				  "connects to the receiver. Latency: at least 4 times the ping, the same on both sides. "
				  "Audio Source lists the buses that are on in the mixer."));
	auto modeChanged = [type, host] {
		host->setEnabled(SrtSettings::Mode(type->currentData().toInt()) != SrtSettings::Mode::Listener);
	};
	modeChanged();
	QObject::connect(type, &QComboBox::currentIndexChanged, page, modeChanged);
	d.addPage(QObject::tr("SRT Settings"), page);

	auto *rtspPage = new FormPage;
	auto *rtspEnable = new QCheckBox(QObject::tr("Enable RTSP"), rtspPage);
	rtspEnable->setChecked(output->rtsp);
	rtspPage->addField(rtspEnable);
	QComboBox *rtspQuality = qualityBox(output->rtspVideoKbps, output->rtspAudioKbps, rtspPage);
	rtspPage->addRow(QObject::tr("Quality"), rtspQuality, true);
	auto *rtspPortEdit = new QLineEdit(QString::number(*rtspPort), rtspPage);
	rtspPortEdit->setValidator(new QIntValidator(1, 65535, rtspPortEdit));
	rtspPage->addRow(QObject::tr("Port (all outputs)"), rtspPortEdit);
	auto *address = new QLabel(rtspPage);
	address->setTextInteractionFlags(Qt::TextSelectableByMouse);
	auto showAddress = [address, rtspPortEdit, number] {
		address->setText(QStringLiteral("rtsp://%1:%2/output%3")
					 .arg(QObject::tr("<this computer's IP>"))
					 .arg(rtspPortEdit->text())
					 .arg(number));
	};
	showAddress();
	QObject::connect(rtspPortEdit, &QLineEdit::textChanged, address, showAddress);
	rtspPage->addRow(QObject::tr("Address"), address);
	rtspPage->addNote(QObject::tr("Other programs on the network open this address (as a network stream / IP "
				      "camera). H.264 on the GPU encoder, low latency, a keyframe every second; any number "
				      "of receivers, by UDP or TCP."));
	d.addPage(QObject::tr("RTSP Settings"), rtspPage);
	d.footerLayout()->addStretch(1);
	QPushButton *ok = d.addFooterButton(QObject::tr("OK"));
	QPushButton *cancel = d.addFooterButton(QObject::tr("Cancel"));
	ok->setDefault(true);
	QObject::connect(cancel, &QPushButton::clicked, &d, &QDialog::reject);
	QObject::connect(ok, &QPushButton::clicked, &d, [&] {
		const auto mode = SrtSettings::Mode(type->currentData().toInt());
		if (mode != SrtSettings::Mode::Listener && host->text().trimmed().isEmpty()) {
			showMessage(&d, d.windowTitle(), QObject::tr("Type the Hostname of the receiver."));
			return;
		}
		if (!passphrase->text().isEmpty() && (passphrase->text().size() < 10 || passphrase->text().size() > 79)) {
			showMessage(&d, d.windowTitle(), QObject::tr("The Passphrase must have 10 to 79 characters (or be empty)."));
			return;
		}
		d.accept();
	});
	if (d.exec() != QDialog::Accepted)
		return false;
	*enabled = enable->isChecked();
	settings->mode = SrtSettings::Mode(type->currentData().toInt());
	settings->host = host->text().trimmed();
	settings->port = std::clamp(port->text().toInt(), 1, 65535);
	settings->latencyMs = std::clamp(latency->text().toInt(), 20, 8000);
	settings->passphrase = passphrase->text();
	settings->keyLength = keyLength->currentData().toInt();
	settings->streamId = streamId->text().trimmed();
	settings->videoKbps = quality->currentData().toPoint().x();
	settings->audioKbps = quality->currentData().toPoint().y();
	settings->audioMix = sound->currentData().toInt();
	settings->hardwareEncoder = hardware->isChecked();
	output->srt = *enabled;
	output->rtsp = rtspEnable->isChecked();
	const QPoint rq = rtspQuality->currentData().toPoint();
	output->rtspVideoKbps = rq.x();
	output->rtspAudioKbps = rq.y();
	*rtspPort = std::clamp(rtspPortEdit->text().toInt(), 1, 65535);
	return true;
}

// The MultiView layouts as small drawings (layout buttons): Preview / Program on top,
// the input tiles below.
QIcon layoutIcon(MultiviewSettings::Layout layout)
{
	QPixmap pm(96, 54);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setPen(Qt::NoPen);
	p.setBrush(Qt::white);
	auto box = [&p](double x, double y, double w, double h) { p.drawRect(QRectF(x + 1, y + 1, w - 2, h - 2)); };
	switch (layout) {
	case MultiviewSettings::Layout::ProgramOnly:
		box(16, 4, 64, 46);
		break;
	case MultiviewSettings::Layout::PreviewProgram:
		box(0, 14, 48, 27);
		box(48, 14, 48, 27);
		break;
	case MultiviewSettings::Layout::Inputs8:
	case MultiviewSettings::Layout::Inputs18: {
		box(0, 0, 48, 27);
		box(48, 0, 48, 27);
		const int cols = layout == MultiviewSettings::Layout::Inputs8 ? 4 : 6;
		const int rows = layout == MultiviewSettings::Layout::Inputs8 ? 2 : 3;
		for (int r = 0; r < rows; r++)
			for (int c = 0; c < cols; c++)
				box(96.0 / cols * c, 27 + 27.0 / rows * r, 96.0 / cols, 27.0 / rows);
		break;
	}
	}
	return QIcon(pm);
}

// Customise Layout: which input goes in each tile of the MultiView.
bool customiseLayout(QWidget *parent, Engine *engine, MultiviewSettings *mv)
{
	const int count = mv->layout == MultiviewSettings::Layout::Inputs8 ? 8 : 18;
	PageDialog d(parent);
	d.setWindowModality(Qt::WindowModal);
	d.setWindowTitle(QObject::tr("Customise Layout"));
	d.resize(560, 640);
	auto *page = new FormPage;
	std::vector<QComboBox *> boxes;
	for (int t = 0; t < count; t++) {
		auto *box = new QComboBox(page);
		box->addItem(QObject::tr("None"), 0);
		const int inputs = std::max(int(engine->inputs().size()), mv->inputFor(t));
		for (int n = 1; n <= std::max(inputs, count); n++) {
			const Input *in = n <= int(engine->inputs().size()) ? engine->inputs()[size_t(n - 1)].get() : nullptr;
			box->addItem(in ? QStringLiteral("%1  %2").arg(n).arg(in->name) : QObject::tr("Input %1").arg(n), n);
		}
		box->setCurrentIndex(std::max(0, box->findData(mv->inputFor(t))));
		page->addRow(QObject::tr("Tile %1").arg(t + 1), box);
		boxes.push_back(box);
	}
	page->addNote(QObject::tr("Tiles show input numbers: when inputs are moved, a tile shows the input now at that "
				  "number."));
	d.addPage(QObject::tr("MultiView"), page);
	d.footerLayout()->addStretch(1);
	QPushButton *reset = d.addFooterButton(QObject::tr("In Order"));
	QPushButton *ok = d.addFooterButton(QObject::tr("OK"));
	QPushButton *cancel = d.addFooterButton(QObject::tr("Cancel"));
	ok->setDefault(true);
	QObject::connect(reset, &QPushButton::clicked, &d, [&boxes] {
		for (size_t t = 0; t < boxes.size(); t++)
			boxes[t]->setCurrentIndex(std::max(0, boxes[t]->findData(int(t) + 1)));
	});
	QObject::connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
	QObject::connect(cancel, &QPushButton::clicked, &d, &QDialog::reject);
	if (d.exec() != QDialog::Accepted)
		return false;
	mv->tiles.clear();
	for (QComboBox *box : boxes)
		mv->tiles.append(box->currentData().toInt());
	return true;
}

} // namespace

QWidget *SettingsDialog::outputsPage()
{
	auto *page = new QWidget;
	page->setStyleSheet(QStringLiteral("QPushButton#onoff { min-width: 52px; max-width: 52px; }"
					   "QPushButton#onoff:checked { background: #2EA043; border-color: #2EA043; }"
					   "QPushButton#layout { min-width: 104px; max-width: 104px; min-height: 62px; padding: 2px; }"));
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(24, 18, 24, 18);
	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(10);
	grid->setVerticalSpacing(8);
	outer->addLayout(grid);
	auto heading = [page](const QString &text, Qt::Alignment align = Qt::AlignCenter) {
		auto *l = new QLabel(text, page);
		l->setObjectName("heading");
		l->setAlignment(align);
		return l;
	};

	auto config = std::make_shared<NetOutputSettings>(engine->netOutputSettings());
	QString ndiError;
	const bool ndiOk = Ndi::available(&ndiError);
	const QString machine = QHostInfo::localHostName().toUpper();

	// Fullscreen
	grid->addWidget(heading(tr("Source"), Qt::AlignLeft | Qt::AlignVCenter), 0, 1);
	// Sources a row can show: Output (-1), Preview (-2), MultiView (-3) or an input (its number).
	auto fill = [this](QComboBox *box, OutputSettings::Source source, int inputNumber, bool program) {
		box->addItem(tr("Output"), -1);
		if (!program) {
			box->addItem(tr("Preview"), -2);
			box->addItem(tr("MultiView"), -3);
			const int inputs = std::max(int(engine->inputs().size()), inputNumber);
			for (int n = 1; n <= inputs; n++) {
				const Input *in = n <= int(engine->inputs().size()) ? engine->inputs()[size_t(n - 1)].get() : nullptr;
				box->addItem(in ? tr("Input %1  %2").arg(n).arg(in->name) : tr("Input %1").arg(n), n);
			}
		}
		const int current = source == OutputSettings::Source::Preview     ? -2
				    : source == OutputSettings::Source::MultiView ? -3
				    : source == OutputSettings::Source::Input     ? inputNumber
										  : -1;
		box->setCurrentIndex(std::max(0, box->findData(current)));
	};
	auto read = [](QComboBox *box, OutputSettings::Source *source, int *inputNumber) {
		const int v = box->currentData().toInt();
		*source = v == -2   ? OutputSettings::Source::Preview
			  : v == -3 ? OutputSettings::Source::MultiView
			  : v > 0   ? OutputSettings::Source::Input
				    : OutputSettings::Source::Program;
		if (v > 0)
			*inputNumber = v;
	};
	grid->addWidget(heading(tr("Overlays")), 0, 7);
	// Only the Output has overlays: Preview, MultiView and inputs go out as they are.
	auto overlaysFor = [page, config](uint8_t *overlays, QComboBox *source) {
		QPushButton *button = overlaysButton(overlays, config, page);
		auto follow = [button, source] { button->setEnabled(source->isEnabled() && source->currentData().toInt() == -1); };
		follow();
		connect(source, &QComboBox::currentIndexChanged, button, follow);
		return button;
	};
	auto fullscreens = std::make_shared<std::vector<QComboBox *>>();
	for (int d = 0; d < NetOutputSettings::FullscreenCount; d++) {
		grid->addWidget(heading(tr("%1  Fullscreen").arg(d + 1), Qt::AlignLeft | Qt::AlignVCenter), 1 + d, 0);
		auto *box = new QComboBox(page);
		box->setMinimumWidth(220);
		fill(box, config->fullscreen[size_t(d)], config->fullscreenInput[size_t(d)], false);
		grid->addWidget(box, 1 + d, 1);
		grid->addWidget(overlaysFor(&config->fullscreenOverlays[size_t(d)], box), 1 + d, 7);
		grid->addWidget(new QLabel(tr("Display %1").arg(d + 1), page), 1 + d, 8);
		fullscreens->push_back(box);
	}

	// The 4 outputs
	grid->addWidget(heading(tr("NDI")), 3, 2);
	if (Omt::Supported)
		grid->addWidget(heading(tr("OMT")), 3, 3);
	grid->addWidget(heading(tr("SRT")), 3, 4);
	grid->addWidget(heading(tr("RTSP")), 3, 5);
	grid->addWidget(heading(tr("Description"), Qt::AlignLeft | Qt::AlignVCenter), 0, 8);
	struct Row {
		QComboBox *source;
		QPushButton *ndi, *omt, *srt, *rtsp;
	};
	auto rows = std::make_shared<std::vector<Row>>();
	for (int i = 0; i < NetOutputSettings::Count; i++) {
		const OutputSettings &o = config->outputs[size_t(i)];
		const int r = 4 + i;
		grid->addWidget(heading(tr("%1  Output").arg(i + 1), Qt::AlignLeft | Qt::AlignVCenter), r, 0);
		auto *source = new QComboBox(page);
		source->setMinimumWidth(220);
		fill(source, o.source, o.inputNumber, i == 0);
		source->setEnabled(i > 0); // Output 1: always the Program, with every overlay
		auto *ndi = onOff(o.ndi, page);
		if (!ndiOk) {
			ndi->setEnabled(o.ndi);
		} else {
		}
		auto *omt = onOff(o.omt, page);
		QString omtError;
		if (!Omt::available(&omtError)) {
			omt->setEnabled(o.omt);
		} else {
		}
		auto *srt = onOff(o.srt, page);
		auto *rtsp = onOff(o.rtsp, page);
		auto *gear = new QPushButton(page);
		gear->setObjectName("onoff");
		gear->setIcon(Icons::icon(Icons::Glyph::Gear));
		grid->addWidget(source, r, 1);
		grid->addWidget(ndi, r, 2);
		grid->addWidget(omt, r, 3);
		omt->setVisible(Omt::Supported);
		grid->addWidget(srt, r, 4);
		grid->addWidget(rtsp, r, 5);
		grid->addWidget(gear, r, 6);
		grid->addWidget(overlaysFor(&config->outputs[size_t(i)].overlays, source), r, 7);
		grid->addWidget(new QLabel(i == 0 ? tr("Record / Stream / External") : tr("Record / Stream"), page), r, 8);
		rows->push_back({source, ndi, omt, srt, rtsp});
		connect(gear, &QPushButton::clicked, this, [this, config, srt, rtsp, i] {
			OutputSettings &o = config->outputs[size_t(i)];
			o.srt = srt->isChecked();
			o.rtsp = rtsp->isChecked();
			if (editOutput(this, engine->audio(), i + 1, &o, &config->rtspPort)) {
				srt->setChecked(o.srt);
				rtsp->setChecked(o.rtsp);
			}
		});
	}
	grid->setColumnStretch(9, 1);
	// The inputs in the lists follow what is added, closed and renamed while this window is open.
	connect(engine, &Engine::inputsChanged, page, [fill, read, rows, fullscreens] {
		auto again = [fill, read](QComboBox *box) {
			OutputSettings::Source source;
			int number = 1;
			read(box, &source, &number);
			const QSignalBlocker quiet(box);
			box->clear();
			fill(box, source, number, false);
		};
		for (QComboBox *box : *fullscreens)
			again(box);
		for (size_t i = 1; i < rows->size(); i++) // Output 1 is always the Program
			again((*rows)[i].source);
	});

	QStringList statusLines;
	for (const QString &t : {engine->srtStatusText(), engine->rtspStatusText()})
		if (!t.isEmpty())
			statusLines << t;
	auto *status = new QLabel(statusLines.join(QLatin1Char('\n')), page);
	status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	status->setObjectName("hint");
	status->setWordWrap(true);
	outer->addSpacing(8);
	outer->addWidget(status);

	// MultiView layout
	outer->addSpacing(14);
	auto *mvTitle = heading(tr("MultiView Layout"), Qt::AlignLeft | Qt::AlignVCenter);
	outer->addWidget(mvTitle);
	auto *layouts = new QHBoxLayout;
	layouts->setSpacing(8);
	auto *group = new QButtonGroup(page);
	const std::pair<MultiviewSettings::Layout, QString> choices[] = {
		{MultiviewSettings::Layout::Inputs8, tr("Preview, Output and 8 inputs")},
		{MultiviewSettings::Layout::Inputs18, tr("Preview, Output and 18 inputs")},
		{MultiviewSettings::Layout::PreviewProgram, tr("Preview and Output")},
		{MultiviewSettings::Layout::ProgramOnly, tr("Output only")},
	};
	for (const auto &[layout, tip] : choices) {
		auto *b = new QPushButton(page);
		b->setObjectName("layout");
		b->setCheckable(true);
		b->setIcon(layoutIcon(layout));
		b->setIconSize(QSize(96, 54));
		b->setChecked(config->multiview.layout == layout);
		group->addButton(b, int(layout));
		layouts->addWidget(b);
	}
	layouts->addStretch(1);
	outer->addLayout(layouts);
	auto *customise = new QPushButton(tr("Customise Layout"), page);
	auto *customRow = new QHBoxLayout;
	customRow->addWidget(customise);
	customRow->addStretch(1);
	outer->addLayout(customRow);
	outer->addStretch(1);
	auto enableCustomise = [config, customise] {
		customise->setEnabled(config->multiview.layout == MultiviewSettings::Layout::Inputs8 ||
				      config->multiview.layout == MultiviewSettings::Layout::Inputs18);
	};
	enableCustomise();
	connect(group, &QButtonGroup::idClicked, this, [config, enableCustomise](int id) {
		config->multiview.layout = MultiviewSettings::Layout(id);
		enableCustomise();
	});
	connect(customise, &QPushButton::clicked, this, [this, config] { customiseLayout(this, engine, &config->multiview); });

	applyChanges.push_back([this, config, rows, fullscreens, read] {
		for (int d = 0; d < NetOutputSettings::FullscreenCount; d++)
			read((*fullscreens)[size_t(d)], &config->fullscreen[size_t(d)], &config->fullscreenInput[size_t(d)]);
		for (int i = 0; i < NetOutputSettings::Count; i++) {
			OutputSettings &o = config->outputs[size_t(i)];
			const Row &row = (*rows)[size_t(i)];
			o.ndi = row.ndi->isChecked();
			o.omt = row.omt->isChecked();
			o.srt = row.srt->isChecked();
			o.rtsp = row.rtsp->isChecked();
			read(row.source, &o.source, &o.inputNumber);
		}
		engine->setNetOutputSettings(*config);
	});
	return page;
}
