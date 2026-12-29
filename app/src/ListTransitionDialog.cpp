#include "ListTransitionDialog.hpp"

#include "AppWindow.hpp"
#include "StingerDialog.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

ListTransitionDialog::ListTransitionDialog(const Input *input, const StingerSettings &suggested_, QWidget *parent,
					   Engine *engine_)
	: QDialog(parent),
	  engine(engine_),
	  chosen(input->listStinger),
	  suggested(suggested_)
{
	setWindowTitle(tr("Transition - %1").arg(input->name));
	auto *l = new QVBoxLayout(this);
	auto *grid = new QGridLayout;
	mode = new QComboBox(this);
	mode->addItems({tr("Cut"), tr("Fade"), tr("Stinger")}); // as ListTransition
	mode->setCurrentIndex(int(input->listTransition));
	duration = new QSpinBox(this);
	duration->setRange(50, 5000);
	duration->setSingleStep(50);
	duration->setSuffix(tr(" ms"));
	duration->setValue(input->listFadeMs);
	video = new QPushButton(tr("Video and cut point..."), this);
	videoName = new QLabel(this);
	durationLabel = new QLabel(tr("Duration"), this);
	videoLabel = new QLabel(tr("Stinger"), this);
	grid->addWidget(new QLabel(tr("Between items"), this), 0, 0);
	grid->addWidget(mode, 0, 1);
	grid->addWidget(durationLabel, 1, 0);
	grid->addWidget(duration, 1, 1);
	grid->addWidget(videoLabel, 2, 0);
	grid->addWidget(video, 2, 1);
	grid->addWidget(videoName, 3, 0, 1, 2);
	grid->setColumnStretch(1, 1);
	grid->setColumnMinimumWidth(1, 220);
	l->addLayout(grid);
	l->addStretch(1);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	l->addWidget(buttons);
	connect(mode, &QComboBox::activated, this, [this] {
		showOptions();
		if (transition() == ListTransition::Stinger && chosen.path.isEmpty())
			editStinger(); // nothing to play yet
	});
	connect(video, &QPushButton::clicked, this, &ListTransitionDialog::editStinger);
	connect(buttons, &QDialogButtonBox::accepted, this, [this] {
		if (transition() == ListTransition::Stinger && chosen.path.isEmpty())
			editStinger();
		else
			accept();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	showOptions();
}

ListTransition ListTransitionDialog::transition() const
{
	return ListTransition(mode->currentIndex());
}

int ListTransitionDialog::fadeMs() const
{
	return duration->value();
}

void ListTransitionDialog::editStinger()
{
	const QString name = QStringLiteral("listStinger");
	if (QDialog *open = AppWindow::find(this, name)) {
		AppWindow::show(open);
		return;
	}
	auto *dialog = new StingerDialog(tr("Stinger"), chosen.path.isEmpty() ? suggested : chosen, this, engine);
	dialog->setObjectName(name);
	AppWindow::showDialog(dialog, [this, dialog](bool accepted) {
		if (!accepted)
			return;
		chosen = dialog->removed() ? StingerSettings() : dialog->settings();
		if (dialog->removed())
			mode->setCurrentIndex(int(ListTransition::Cut));
		showOptions();
	});
}

void ListTransitionDialog::showOptions()
{
	// Only what the choice uses.
	const bool fade = transition() == ListTransition::Fade, stinger = transition() == ListTransition::Stinger;
	durationLabel->setVisible(fade);
	duration->setVisible(fade);
	videoLabel->setVisible(stinger);
	video->setVisible(stinger);
	videoName->setVisible(stinger);
	videoName->setText(chosen.path.isEmpty()
				   ? tr("No video chosen")
				   : tr("%1, cut at %2 ms")
					     .arg(videoName->fontMetrics().elidedText(QFileInfo(chosen.path).fileName(), Qt::ElideMiddle, 220))
					     .arg(chosen.pointMs));
}
