// External (bottom bar, docs/29): the button starts / stops it, the cog chooses where the Output goes
// (virtual camera, Blackmagic DeckLink card).
#include "MainWindow.hpp"
#include "AppWindow.hpp"

#include "Engine.hpp"
#include "Widgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>

void MainWindow::toggleExternal()
{
	if (engine->externalActive()) {
		engine->stopExternal();
		refreshState();
		return;
	}
	QString error;
	const bool started = engine->startExternal(&error);
	if (!error.isEmpty())
		showMessage(this, tr("External"), error); // also when one of the two started
	if (!started && error.contains(tr("Nothing to send to")))
		showExternalSettings();
	refreshState();
}

void MainWindow::showExternalSettings()
{
	if (QDialog *open = AppWindow::find(this, QStringLiteral("externalSettings"))) {
		AppWindow::show(open);
		return;
	}
	const ExternalSettings current = engine->externalSettings();
	auto *dialog = new QDialog(this);
	dialog->setObjectName(QStringLiteral("externalSettings"));
	dialog->setWindowTitle(tr("External Output"));
	auto *form = new QFormLayout(dialog);
	form->setVerticalSpacing(10);

	auto *intro = new QLabel(tr("External sends the Output (with its sound) out of the computer while it is on."), dialog);
	intro->setWordWrap(true);
	form->addRow(intro);

	// Virtual camera: Zoom, Teams, Meet, a browser... see obsMix as a webcam.
	auto *virtualCam = new QCheckBox(tr("Virtual Camera (other programs see the Output as a webcam)"), dialog);
	virtualCam->setChecked(current.virtualCam);
	form->addRow(virtualCam);
	if (!Engine::virtualCamAvailable()) {
		auto *row = new QHBoxLayout;
		auto *state = new QLabel(tr("Not installed on this computer."), dialog);
		auto *install = new QPushButton(tr("Install Virtual Camera..."), dialog);
		row->addWidget(state, 1);
		row->addWidget(install);
		form->addRow(row);
		connect(install, &QPushButton::clicked, dialog, [this, dialog, state, install] {
			QString error;
			if (Engine::installVirtualCam(&error)) {
				state->setText(tr("Installed: restart obsMix to use it."));
				install->setEnabled(false);
			} else {
				showMessage(dialog, tr("Virtual Camera"), error);
			}
		});
	}

	// Blackmagic DeckLink (SDI / HDMI out).
	auto *device = new QComboBox(dialog);
	device->addItem(tr("None"), QString());
	if (Engine::deckLinkAvailable())
		for (const auto &[hash, name] : Engine::deckLinkDevices())
			device->addItem(name, hash);
	device->setCurrentIndex(std::max(0, device->findData(current.deckLinkDevice)));
	form->addRow(tr("Blackmagic card"), device);
	auto *mode = new QComboBox(dialog);
	form->addRow(tr("Video mode"), mode);
	auto *keyer = new QComboBox(dialog);
	keyer->addItem(tr("Off"), 0);
	keyer->addItem(tr("Internal"), 1);
	keyer->addItem(tr("External (fill + key)"), 2);
	keyer->setCurrentIndex(std::max(0, keyer->findData(current.deckLinkKeyer)));
	form->addRow(tr("Keyer"), keyer);
	auto *note = new QLabel(Engine::deckLinkAvailable()
					? tr("The card's mode must have the same frame rate as obsMix (%1).").arg(engine->formatLabel())
					: tr("No Blackmagic driver (Desktop Video) on this computer."),
				dialog);
	note->setWordWrap(true);
	form->addRow(note);
	auto fillModes = [mode, device, keyer, current] {
		mode->clear();
		const QString hash = device->currentData().toString();
		for (const auto &[id, name] : hash.isEmpty() ? std::vector<std::pair<qint64, QString>>() : Engine::deckLinkModes(hash))
			mode->addItem(name, id);
		mode->setCurrentIndex(std::max(0, mode->findData(current.deckLinkMode)));
		mode->setEnabled(!hash.isEmpty());
		keyer->setEnabled(!hash.isEmpty());
	};
	fillModes();
	connect(device, &QComboBox::currentIndexChanged, dialog, fillModes);

	if (engine->externalActive())
		form->addRow(new QLabel(tr("External is on: the changes apply the next time it starts."), dialog));
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
	connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
	form->addRow(buttons);
	AppWindow::showDialog(dialog, [this, virtualCam, device, mode, keyer](bool accepted) {
		if (!accepted)
			return;
		ExternalSettings updated;
		updated.virtualCam = virtualCam->isChecked();
		updated.deckLinkDevice = device->currentData().toString();
		updated.deckLinkMode = mode->currentData().isValid() ? mode->currentData().toLongLong() : -1;
		updated.deckLinkKeyer = keyer->currentData().toInt();
		engine->setExternalSettings(updated);
	});
}
