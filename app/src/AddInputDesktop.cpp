// Add Input > Desktop Capture (docs/29): a whole screen or one window, with OBS's own capture
// (Windows: DXGI duplication / Windows Graphics Capture; Linux: X11 for now).
#include "AddInputDialog.hpp"

#include "Engine.hpp"

#include <obs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

// The screens or windows OBS can capture: (id, name), as its own source lists them.
QList<QPair<QString, QString>> captureTargets(bool window)
{
	QList<QPair<QString, QString>> out;
	const char *sourceId = Engine::desktopSourceId(window);
	obs_properties_t *props = obs_get_source_properties(sourceId);
	obs_property_t *list = props ? obs_properties_get(props, window ? "window" : "monitor_id") : nullptr;
	for (size_t i = 0; list && i < obs_property_list_item_count(list); i++) {
		const QString id = QString::fromUtf8(obs_property_list_item_string(list, i));
		const QString name = QString::fromUtf8(obs_property_list_item_name(list, i));
		if (!id.isEmpty() && !name.isEmpty())
			out.append({id, name});
	}
	obs_properties_destroy(props);
	return out;
}

} // namespace

QWidget *AddInputDialog::desktopPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(8, 8, 8, 10);
	l->setSpacing(8);
	auto *info = new QLabel(tr("Shows a screen of this computer, or one window, as an input (a presentation, a "
				   "browser, a program)."),
				w);
	info->setObjectName("info");
	info->setWordWrap(true);
	l->addWidget(info);

	auto *form = new QFormLayout;
	auto *kind = new QComboBox(w);
	kind->addItem(tr("Screen"), false);
	kind->addItem(tr("Window"), true);
	form->addRow(tr("Capture"), kind);
	auto *targetRow = new QHBoxLayout;
	auto *target = new QComboBox(w);
	target->setMinimumWidth(420);
	auto *refresh = new QPushButton(tr("Refresh"), w);
	targetRow->addWidget(target, 1);
	targetRow->addWidget(refresh);
	form->addRow(tr("Source"), targetRow);
	auto *cursor = new QCheckBox(tr("Show the mouse cursor"), w);
	cursor->setChecked(true);
	form->addRow(QString(), cursor);
	auto *sound = new QCheckBox(tr("Capture the window's sound"), w);
	form->addRow(QString(), sound);
	l->addLayout(form);
	l->addStretch(1);

	auto fill = [kind, target, sound] {
		const bool window = kind->currentData().toBool();
		target->clear();
		for (const auto &[id, name] : captureTargets(window))
			target->addItem(name, id);
		sound->setVisible(window);
	};
	fill();
	connect(kind, &QComboBox::currentIndexChanged, this, fill);
	connect(refresh, &QPushButton::clicked, this, fill);

	makers[Desktop] = [this, kind, target, cursor, sound](QString *problem) -> Input * {
		if (target->currentIndex() < 0) {
			*problem = tr("Choose the screen or window to capture.");
			return nullptr;
		}
		const bool window = kind->currentData().toBool();
		// The input's name: the window's title, or "Screen N".
		QString name = target->currentText();
		if (window) {
			name = name.section(QLatin1Char(']'), 1).trimmed(); // "[program.exe]: title" -> title
			if (name.startsWith(QLatin1Char(':')))
				name = name.mid(1).trimmed();
			if (name.isEmpty())
				name = target->currentText();
		} else {
			name = tr("Screen %1").arg(target->currentIndex() + 1);
		}
		Input *in = engine->addDesktopInput(window, target->currentData().toString(), name, cursor->isChecked(),
						    window && sound->isChecked());
		if (!in)
			*problem = tr("Could not create the capture input.");
		return in;
	};
	return w;
}
