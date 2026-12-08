#include "AudioDialogs.hpp"
#include "Widgets.hpp"

#include "AudioEngine.hpp"
#include "AudioMixer.hpp"
#include "Engine.hpp"
#include "PageDialog.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <functional>
#include <memory>

namespace {

// Slider in tenths, with a live value label and a Reset button.
QWidget *sliderRow(QWidget *parent, double min, double max, double value, double resetTo, const QString &unit,
		   std::function<void(double)> onChange)
{
	auto *w = new QWidget(parent);
	auto *l = new QHBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	auto *slider = new QSlider(Qt::Horizontal, w);
	slider->setRange(int(min * 10.0), int(max * 10.0));
	slider->setValue(int(value * 10.0));
	slider->setMinimumWidth(220);
	auto *label = new QLabel(w);
	label->setMinimumWidth(70);
	auto *reset = new QPushButton(QObject::tr("Reset"), w);
	auto show = [label, unit](int v) { label->setText(QStringLiteral("%1 %2").arg(v / 10.0, 0, 'f', 1).arg(unit)); };
	show(slider->value());
	QObject::connect(slider, &QSlider::valueChanged, w, [show, onChange](int v) {
		show(v);
		onChange(v / 10.0);
	});
	QObject::connect(reset, &QPushButton::clicked, w, [slider, resetTo] { slider->setValue(int(resetTo * 10.0)); });
	l->addWidget(slider, 1);
	l->addWidget(label);
	l->addWidget(reset);
	return w;
}

} // namespace

InputAudioDialog::InputAudioDialog(Engine *engine, Input *input, QWidget *parent) : PageDialog(parent)
{
	AudioEngine *audio = engine->audio();
	obs_source_t *src = input->source;
	setWindowTitle(tr("Audio Settings — %1").arg(input->name));
	resize(980, 600);

	auto updateDsp = [audio, src](const std::function<void(AudioEngine::Dsp &)> &change) {
		AudioEngine::Dsp d = audio->dsp(src);
		change(d);
		audio->setDsp(src, d);
	};

	// --- General -------------------------------------------------------------
	auto *generalPage = new QWidget;
	auto *generalRow = new QHBoxLayout(generalPage);
	generalRow->setContentsMargins(0, 0, 18, 18);
	auto *general = new FormPage(generalPage);
	generalRow->addWidget(general, 1);
	// Post-fader meter.
	auto *meterBox = new QVBoxLayout;
	auto *meter = new FaderMeter(generalPage, false);
	auto tap = std::make_shared<VolMeterTap>(src);
	meter->setLevelSource([tap] { return tap->levels(); });
	meter->setMinimumHeight(260);
	meterBox->addSpacing(18);
	meterBox->addWidget(new QLabel(tr("Post"), generalPage), 0, Qt::AlignHCenter);
	meterBox->addWidget(meter, 1, Qt::AlignHCenter);
	generalRow->addLayout(meterBox);

	auto *name = new QLineEdit(input->name, general);
	name->setMinimumWidth(320);
	connect(name, &QLineEdit::editingFinished, this, [this, engine, input, name] {
		const QString text = name->text().trimmed();
		if (text.isEmpty() || text == input->name)
			return;
		engine->renameInput(input, text);
		setWindowTitle(tr("Audio Settings — %1").arg(input->name));
	});
	general->addRow(tr("Name"), name, true);
	general->addSpacing(8);
	general->addRow(tr("Gain"),
			sliderRow(general, 0.0, 24.0, audio->gainDb(src), 0.0, QStringLiteral("dB"),
				  [audio, src](double v) { audio->setGainDb(src, float(v)); }),
			true);
	auto *pad = new QCheckBox(tr("-20 dB Pad"), general);
	pad->setChecked(audio->pad(src));
	connect(pad, &QCheckBox::toggled, this, [audio, src](bool on) { audio->setPad(src, on); });
	general->addField(pad);
	general->addSpacing(8);

	auto *channel = new QComboBox(general);
	channel->addItems({tr("Stereo"), tr("Mono Left"), tr("Mono Right"), tr("Mono (L+R)")});
	channel->setCurrentIndex(int(audio->channelMode(src)));
	connect(channel, &QComboBox::currentIndexChanged, this,
		[audio, src](int i) { audio->setChannelMode(src, AudioEngine::ChannelMode(i)); });
	general->addRow(tr("Channel"), channel, true);

	auto *delayRow = new QHBoxLayout;
	auto *delay = new QSpinBox(general);
	delay->setRange(-2000, 2000);
	delay->setValue(audio->delayMs(src));
	connect(delay, &QSpinBox::valueChanged, this, [audio, src](int ms) { audio->setDelayMs(src, ms); });
	delayRow->addWidget(delay);
	delayRow->addWidget(new QLabel(tr("milliseconds"), general));
	delayRow->addStretch(1);
	general->addRow(tr("Delay"), delayRow, true);
	general->addSpacing(8);

	auto *visible = new QCheckBox(tr("Visible in Mixer"), general);
	visible->setChecked(audio->visibleInMixer(src));
	connect(visible, &QCheckBox::toggled, this, [audio, src](bool on) { audio->setVisibleInMixer(src, on); });
	general->addField(visible);
	addPage(tr("General"), generalPage);

	// --- Equaliser -------------------------------------------------------------
	auto *eqPage = new QWidget;
	auto *eqLayout = new QVBoxLayout(eqPage);
	eqLayout->setContentsMargins(24, 18, 24, 18);
	auto *eqOn = new QCheckBox(tr("Enable EQ"), eqPage);
	eqOn->setChecked(audio->dsp(src).eqOn);
	connect(eqOn, &QCheckBox::toggled, this, [updateDsp](bool on) { updateDsp([on](auto &d) { d.eqOn = on; }); });
	eqLayout->addWidget(eqOn);
	eqLayout->addSpacing(10);
	auto *bands = new QGridLayout;
	std::vector<QSlider *> bandSliders;
	const auto &freqs = Equalizer::frequencies();
	for (int band = 0; band < Equalizer::BandCount; band++) {
		auto *s = new QSlider(Qt::Vertical, eqPage);
		s->setRange(int(-Equalizer::MaxGainDb * 10), int(Equalizer::MaxGainDb * 10));
		s->setValue(int(audio->dsp(src).eqDb[band] * 10.0f));
		s->setMinimumHeight(220);
		auto *value = new QLabel(eqPage);
		auto show = [value](int v) { value->setText(QString::number(v / 10.0, 'f', 1)); };
		show(s->value());
		connect(s, &QSlider::valueChanged, this, [updateDsp, band, show](int v) {
			show(v);
			updateDsp([band, v](auto &d) { d.eqDb[band] = float(v) / 10.0f; });
		});
		const float f = freqs[band];
		auto *freq = new QLabel(f >= 1000.0f ? QStringLiteral("%1k").arg(f / 1000.0f) : QString::number(int(f)),
					eqPage);
		bands->addWidget(value, 0, band, Qt::AlignHCenter);
		bands->addWidget(s, 1, band, Qt::AlignHCenter);
		bands->addWidget(freq, 2, band, Qt::AlignHCenter);
		bandSliders.push_back(s);
	}
	eqLayout->addLayout(bands, 1);
	auto *eqReset = new QPushButton(tr("Reset"), eqPage);
	connect(eqReset, &QPushButton::clicked, this, [bandSliders] {
		for (QSlider *s : bandSliders)
			s->setValue(0);
	});
	eqLayout->addWidget(eqReset, 0, Qt::AlignRight);
	addPage(tr("Equaliser"), eqPage);

	// --- Compressor ----------------------------------------------------------
	auto *comp = new FormPage;
	auto *compOn = new QCheckBox(tr("Enable Compressor"), comp);
	compOn->setChecked(audio->dsp(src).compressorOn);
	connect(compOn, &QCheckBox::toggled, this,
		[updateDsp](bool on) { updateDsp([on](auto &d) { d.compressorOn = on; }); });
	comp->addField(compOn);
	comp->addSpacing(8);
	comp->addRow(tr("Ratio"),
		     sliderRow(comp, 1.0, 20.0, audio->dsp(src).compressorRatio, 4.0, QStringLiteral(":1"),
			       [updateDsp](double v) { updateDsp([v](auto &d) { d.compressorRatio = float(v); }); }),
		     true);
	comp->addRow(tr("Threshold"),
		     sliderRow(comp, -60.0, 0.0, audio->dsp(src).compressorThresholdDb, -18.0, QStringLiteral("dB"),
			       [updateDsp](double v) { updateDsp([v](auto &d) { d.compressorThresholdDb = float(v); }); }),
		     true);
	addPage(tr("Compressor"), comp);

	// --- Noise Gate ----------------------------------------------------------
	auto *gate = new FormPage;
	auto *gateOn = new QCheckBox(tr("Enable Noise Gate"), gate);
	gateOn->setChecked(audio->dsp(src).gateOn);
	connect(gateOn, &QCheckBox::toggled, this, [updateDsp](bool on) { updateDsp([on](auto &d) { d.gateOn = on; }); });
	gate->addField(gateOn);
	gate->addSpacing(8);
	gate->addRow(tr("Threshold"),
		     sliderRow(gate, -96.0, 0.0, audio->dsp(src).gateThresholdDb, -40.0, QStringLiteral("dBFS"),
			       [updateDsp](double v) { updateDsp([v](auto &d) { d.gateThresholdDb = float(v); }); }),
		     true);
	addPage(tr("Noise Gate"), gate);

	// --- Bus Mixer -------------------------------------------------------------
	auto *buses = new FormPage;
	auto addRoute = [&](uint32_t bit, const QString &label, bool enabled) {
		auto *check = new QCheckBox(label, buses);
		check->setChecked(audio->routing(src) & bit);
		check->setEnabled(enabled);
		connect(check, &QCheckBox::toggled, this, [audio, src, bit](bool on) {
			const uint32_t mask = audio->routing(src);
			audio->setRouting(src, on ? (mask | bit) : (mask & ~bit));
		});
		buses->addField(check);
	};
	addRoute(AudioEngine::MasterBit, tr("Master"), true);
	for (int b = 0; b < AudioEngine::BusCount; b++) {
		const QString letter = AudioEngine::busLetter(b);
		const QString busName = audio->bus(b).name;
		addRoute(1u << (b + 1),
			 busName.isEmpty() || busName == letter ? tr("Bus %1").arg(letter)
								: tr("Bus %1 (%2)").arg(letter, busName),
			 audio->bus(b).enabled);
	}
	buses->addSpacing(10);
	auto *autoMix = new QCheckBox(tr("Automatically mix audio (o áudio segue o vídeo)"), buses);
	autoMix->setChecked(audio->follow(src));
	connect(autoMix, &QCheckBox::toggled, this, [audio, src](bool on) { audio->setFollow(src, on); });
	buses->addField(autoMix);
	auto *solo = new QCheckBox(tr("Solo (nos fones)"), buses);
	solo->setChecked(audio->solo(src));
	connect(solo, &QCheckBox::toggled, this, [audio, src](bool on) { audio->setSolo(src, on); });
	buses->addField(solo);
	addPage(tr("Bus Mixer"), buses);

	// The input can be closed while this window is open.
	connect(engine, &Engine::inputAboutToBeRemoved, this, [this, input, meter](Input *removed) {
		if (removed != input)
			return;
		meter->setLevelSource({});
		reject();
	});

	// Changes apply right away: only Close.
	footerLayout()->addStretch(1);
	QPushButton *close = addFooterButton(tr("Close"));
	close->setDefault(true);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	setPage(0);
}

void showAudioStats(Engine *engine, QWidget *parent)
{
	AudioEngine *audio = engine->audio();
	obs_audio_info oai = {};
	obs_get_audio_info(&oai);

	QStringList ids;
	const QStringList names = AudioEngine::outputDevices(&ids);
	auto deviceLabel = [&](int output) {
		const QString id = audio->outputDevice(output);
		if (id.isEmpty())
			return QObject::tr("nenhum");
		if (id == QLatin1String(AudioEngine::SystemDefaultDevice))
			return QObject::tr("padrão do sistema");
		const int i = ids.indexOf(id);
		return i >= 0 ? names[i] : QObject::tr("dispositivo ausente");
	};

	QStringList outputs;
	outputs << QObject::tr("Master → %1").arg(deviceLabel(AudioEngine::MasterOutput));
	outputs << QObject::tr("Headphones → %1").arg(deviceLabel(AudioEngine::HeadphonesOutput));
	for (int b = 0; b < AudioEngine::BusCount; b++)
		if (audio->bus(b).enabled)
			outputs << QObject::tr("%1 → %2").arg(audio->busLabel(b), deviceLabel(AudioEngine::FirstBusOutput + b));

	showMessage(parent, QObject::tr("Audio Engine"),
				 QObject::tr("Status: Rodando\n"
					     "Sample Rate: %1 Hz\n"
					     "Canais: %2\n"
					     "Formato interno: 32-bit float\n"
					     "Solo ativo: %3\n\n"
					     "Saídas:\n%4")
					 .arg(oai.samples_per_sec)
					 .arg(int(oai.speakers))
					 .arg(audio->anySolo() ? QObject::tr("sim") : QObject::tr("não"))
					 .arg(outputs.join(QStringLiteral("\n"))));
}
