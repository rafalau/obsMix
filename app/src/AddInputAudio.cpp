// Add Input > Audio Input (docs/23): Audio Device, Audio Channels, Mute in Headphones.
// The device list also has System Audio (the computer's sound) and Application Audio (one program).
#include "AddInputDialog.hpp"

#include "Engine.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

QWidget *AddInputDialog::audioInputPage()
{
	auto *w = new QWidget;
	auto *outer = new QVBoxLayout(w);
	outer->setContentsMargins(60, 36, 60, 20);
	auto *form = new QFormLayout;
	form->setHorizontalSpacing(16);
	form->setVerticalSpacing(14);
	outer->addLayout(form);
	outer->addStretch(1);

	auto *device = new QComboBox(w);
	device->setMinimumWidth(460);
	auto *app = new QComboBox(w);
	auto *appLabel = new QLabel(tr("Application:"), w);
	auto *channels = new QComboBox(w);
	channels->addItem(tr("1 + 2"), int(AudioEngine::ChannelMode::Stereo));
	channels->addItem(tr("1 (mono)"), int(AudioEngine::ChannelMode::MonoLeft));
	channels->addItem(tr("2 (mono)"), int(AudioEngine::ChannelMode::MonoRight));
	auto *mute = new QCheckBox(tr("Mute in Headphones"), w);
	form->addRow(tr("Audio Device:"), device);
	form->addRow(appLabel, app);
	form->addRow(tr("Audio Channels:"), channels);
	form->addRow(QString(), mute);

	// Filled when the page is shown (devices come and go): devices, then the computer / a program.
	onShow[AudioInput] = [device, app, appLabel] {
		const QString was = device->currentData().toString();
		device->clear();
		device->addItem(tr("None"), QString());
		QStringList ids;
		const QStringList names = Engine::audioInputDevices(&ids);
		for (int i = 0; i < names.size(); i++)
			// OBS names the system's default device in its own language ("Padrão"): ours is English.
			device->addItem(ids[i] == QLatin1String("default") ? tr("Default") : names[i],
					QStringLiteral("device:") + ids[i]);
		device->addItem(tr("System Audio"), QStringLiteral("system:default"));
		if (Engine::applicationAudioAvailable())
			device->addItem(tr("Application Audio"), QStringLiteral("app:"));
		device->setCurrentIndex(std::max(0, device->findData(was)));
		QStringList appIds;
		const QStringList apps = Engine::audioApplications(&appIds);
		app->clear();
		for (int i = 0; i < apps.size(); i++)
			app->addItem(apps[i], appIds[i]);
		const bool isApp = device->currentData().toString() == QLatin1String("app:");
		app->setVisible(isApp);
		appLabel->setVisible(isApp);
	};
	connect(device, &QComboBox::currentIndexChanged, w, [device, app, appLabel, channels] {
		const QString kind = device->currentData().toString();
		const bool isApp = kind == QLatin1String("app:");
		app->setVisible(isApp);
		appLabel->setVisible(isApp);
		channels->setEnabled(kind.startsWith(QLatin1String("device:")));
	});

	makers[AudioInput] = [this, device, app, channels, mute](QString *problem) -> Input * {
		const QString kind = device->currentData().toString();
		if (kind.isEmpty()) {
			*problem = tr("Choose an Audio Device.");
			return nullptr;
		}
		const auto mode = AudioEngine::ChannelMode(channels->currentData().toInt());
		Input *in = nullptr;
		// The same device twice would mix its sound twice: point to the input that has it.
		const AudioInputKind used = kind.startsWith(QLatin1String("device:"))	 ? AudioInputKind::Device
					    : kind.startsWith(QLatin1String("system:")) ? AudioInputKind::System
											: AudioInputKind::Application;
		const QString usedId = used == AudioInputKind::Device ? kind.mid(7) : QStringLiteral("default");
		if (const Input *other = engine->inputUsingAudioDevice(used, usedId)) {
			*problem = tr("This audio is already input %1 (%2).").arg(engine->numberText(other)).arg(other->name);
			return nullptr;
		}
		if (kind.startsWith(QLatin1String("device:"))) {
			const QString id = kind.mid(7);
			in = engine->addAudioInput(AudioInputKind::Device, id,
						   id == QLatin1String("default") ? tr("Default Microphone") : device->currentText(),
						   mode, mute->isChecked());
		} else if (kind.startsWith(QLatin1String("system:"))) {
			in = engine->addAudioInput(AudioInputKind::System, QStringLiteral("default"), tr("System Audio"),
						   AudioEngine::ChannelMode::Stereo, mute->isChecked());
		} else {
			if (app->currentIndex() < 0) {
				*problem = tr("Choose the application.");
				return nullptr;
			}
			// "[program.exe]: Window title" -> the program's name
			QString name = app->currentText();
			const qsizetype colon = name.indexOf(QLatin1String("]: "));
			if (name.startsWith(QLatin1Char('[')) && colon > 0)
				name = name.mid(1, colon - 1);
			in = engine->addAudioInput(AudioInputKind::Application, app->currentData().toString(), name,
						   AudioEngine::ChannelMode::Stereo, mute->isChecked());
		}
		if (!in)
			*problem = tr("Could not create the Audio Input.");
		return in;
	};
	return w;
}
