// The gear on the Program monitor's header (docs/30): Input Settings of the input on air, and what this
// monitor shows: the Output (default), the Preview, the MultiView or any input, like the Fullscreen
// arrow menu. Only this window changes; the Output itself stays as it is. Remembered.
#include "MainWindow.hpp"

#include "Engine.hpp"
#include "ObsDisplay.hpp"

#include <QMenu>
#include <QPushButton>
#include <QSettings>

#include <algorithm>

namespace {
constexpr const char *ViewKey = "monitor/program/view";       // "program", "preview", "multiview", "input"
constexpr const char *ViewInputKey = "monitor/program/input"; // the input's number, for "input"
} // namespace

void MainWindow::loadProgramView()
{
	const QString view = QSettings().value(ViewKey).toString();
	programView = int(view == QLatin1String("preview")	? OutputSettings::Source::Preview
		      : view == QLatin1String("multiview") ? OutputSettings::Source::MultiView
		      : view == QLatin1String("input")	   ? OutputSettings::Source::Input
							   : OutputSettings::Source::Program);
	programViewInput = std::max(1, QSettings().value(ViewInputKey, 1).toInt());
}

obs_source_t *MainWindow::programViewSource() const
{
	switch (OutputSettings::Source(programView)) {
	case OutputSettings::Source::Preview:
		return engine->preview() ? engine->preview()->sceneSource() : nullptr;
	case OutputSettings::Source::MultiView:
		return engine->multiviewSource();
	case OutputSettings::Source::Input: {
		const auto &inputs = engine->inputs();
		return programViewInput <= int(inputs.size()) ? inputs[size_t(programViewInput - 1)]->sceneSource() : nullptr;
	}
	case OutputSettings::Source::Program:
		break;
	}
	return nullptr; // the Output
}

QString MainWindow::programViewLabel() const
{
	switch (OutputSettings::Source(programView)) {
	case OutputSettings::Source::Preview:
		return tr("Preview");
	case OutputSettings::Source::MultiView:
		return tr("MultiView");
	case OutputSettings::Source::Input: {
		const auto &inputs = engine->inputs();
		if (programViewInput <= int(inputs.size()))
			return tr("Input %1   %2").arg(programViewInput).arg(inputs[size_t(programViewInput - 1)]->name);
		return {};
	}
	case OutputSettings::Source::Program:
		break;
	}
	return {}; // the Output: the header names the input on air
}

void MainWindow::showProgramGearMenu(QPushButton *anchor)
{
	QMenu menu(this);
	Input *onAir = engine->program();
	QAction *settings = menu.addAction(tr("Input Settings..."));
	settings->setEnabled(onAir != nullptr);
	menu.addSeparator();
	QMenu *show = menu.addMenu(tr("Show in this window"));
	auto add = [&](const QString &text, OutputSettings::Source source, int input) {
		QAction *a = show->addAction(text);
		a->setCheckable(true);
		a->setChecked(OutputSettings::Source(programView) == source && (source != OutputSettings::Source::Input || programViewInput == input));
		a->setData(QVariantList{int(source), input});
	};
	add(tr("Output"), OutputSettings::Source::Program, 0);
	add(tr("Preview"), OutputSettings::Source::Preview, 0);
	add(tr("MultiView"), OutputSettings::Source::MultiView, 0);
	show->addSeparator();
	for (int n = 1; n <= int(engine->inputs().size()); n++)
		add(tr("Input %1  %2").arg(n).arg(engine->inputs()[size_t(n - 1)]->name), OutputSettings::Source::Input, n);

	QAction *chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
	if (!chosen)
		return;
	if (chosen == settings) {
		if (Input *in = engine->program())
			showInputSettings(in);
		return;
	}
	const QVariantList v = chosen->data().toList();
	if (v.size() != 2)
		return;
	programView = v[0].toInt();
	const auto view = OutputSettings::Source(programView);
	programViewInput = std::max(1, v[1].toInt());
	const char *name = view == OutputSettings::Source::Preview	? "preview"
			   : view == OutputSettings::Source::MultiView ? "multiview"
			   : view == OutputSettings::Source::Input     ? "input"
								       : "program";
	QSettings().setValue(ViewKey, QString::fromLatin1(name));
	QSettings().setValue(ViewInputKey, programViewInput);
	refreshState();
}
