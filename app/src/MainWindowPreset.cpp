// Preset buttons of the top bar ("Preset: New, Open, Save, Save As, Last"). The project itself
// is kept by ProjectStore (also saved by itself, so obsMix reopens as it was closed). docs/11.
#include "MainWindow.hpp"

#include "Toast.hpp"

#include "Engine.hpp"
#include "MissingFiles.hpp"
#include "OpenPresetDialog.hpp"
#include "ProjectStore.hpp"
#include "Widgets.hpp"

#include <QDir>
#include <QJsonObject>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>

namespace {

const QString Filter = QStringLiteral("obsMix Preset (*.obsmix)");

QString presetFolder(const QString &current)
{
	if (!current.isEmpty())
		return QFileInfo(current).absolutePath();
	return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

} // namespace

void MainWindow::setProjectStore(ProjectStore *store)
{
	projectStore = store;
	enum { New, Open, Save, SaveAs, Last };
	for (QPushButton *b : presetButtons)
		b->setEnabled(true);

	connect(presetButtons[New], &QPushButton::clicked, this, [this] {
		if (confirmReplaceInputs(tr("Novo preset")))
			projectStore->newProject();
	});

	connect(presetButtons[Open], &QPushButton::clicked, this, [this] {
		const QString path = QFileDialog::getOpenFileName(this, tr("Abrir preset"),
								  presetFolder(projectStore->presetFile()), Filter);
		if (!path.isEmpty())
			openPreset(path); // the Open Preset window asks Open / Append / Cancel
	});

	auto saveAs = [this] {
		QString path = QFileDialog::getSaveFileName(this, tr("Salvar preset como"),
							    presetFolder(projectStore->presetFile()), Filter);
		if (path.isEmpty())
			return;
		if (!path.endsWith(QLatin1String(".obsmix"), Qt::CaseInsensitive))
			path += QStringLiteral(".obsmix");
		Toast::show(this, tr("Saving preset..."), Toast::Kind::Busy);
		projectStore->savePreset(path);
	};
	connect(presetButtons[SaveAs], &QPushButton::clicked, this, saveAs);
	connect(presetButtons[Save], &QPushButton::clicked, this, [this, saveAs] {
		const QString path = projectStore->presetFile();
		if (path.isEmpty()) {
			saveAs();
			return;
		}
		Toast::show(this, tr("Saving preset..."), Toast::Kind::Busy);
		projectStore->savePreset(path);
	});
	// Saved / not saved: shown over the window for a moment (the status bar stays quiet).
	connect(projectStore, &ProjectStore::presetSaved, this, [this](const QString &path) {
		Toast::show(this, tr("Saved  ·  %1").arg(QFileInfo(path).fileName()));
	});

	connect(presetButtons[Last], &QPushButton::clicked, this, [this] {
		const QString path = projectStore->lastPreset();
		if (path.isEmpty()) {
			showNotice(tr("Nenhum preset aberto ou salvo ainda"));
			return;
		}
		openPreset(path);
	});

	auto describe = [this] {
		const QString file = projectStore->presetFile();
		const QString last = projectStore->lastPreset();
	};
	describe();
	updateTitle();
	connect(projectStore, &ProjectStore::presetChanged, this, describe);
	connect(projectStore, &ProjectStore::presetChanged, this, &MainWindow::updateTitle);
	connect(projectStore, &ProjectStore::saveFailed, this, [this](const QString &message) {
		Toast::show(this, tr("Not saved"), Toast::Kind::Error);
		showMessage(this, tr("Salvar preset"), message);
	});
}

bool MainWindow::confirmReplaceInputs(const QString &action)
{
	if (engine->inputs().empty())
		return true;
	QString warning;
	if (engine->program() || engine->recording() || engine->streaming())
		warning = tr("Atenção: o Output vai mudar%1.")
				  .arg(engine->recording() || engine->streaming() ? tr(" durante a gravação/transmissão")
										  : QString());
	return confirmDestructive(this, action, tr("Isto fecha as %1 entradas atuais.").arg(engine->inputs().size()),
				  tr("Continuar"), warning);
}

void MainWindow::openPreset(const QString &path)
{
	QString notice;
	QJsonObject project;
	if (!projectStore->readPreset(path, &project, &notice)) {
		showMessage(this, tr("Open Preset"), notice);
		return;
	}
	// Files that moved can be found again first (Locate Folder), then the inputs are listed,
	// the ones still missing in red (docs/11).
	project = MissingFilesDialog::check(QFileInfo(path).completeBaseName(), project, this);
	OpenPresetDialog dialog(path, project, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	if (!dialog.append() && !confirmReplaceInputs(tr("Open Preset")))
		return;
	projectStore->openProject(path, dialog.project(), dialog.append(), &notice);
	showNotice(notice.isEmpty() ? (dialog.append() ? tr("Preset appended: %1") : tr("Preset opened: %1"))
					      .arg(QDir::toNativeSeparators(path))
				    : notice);
}
