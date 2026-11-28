// Add Input > Raffle (docs/32): a draw screen as an input; its Raffle window opens on OK.

#include "AddInputDialog.hpp"

#include "Engine.hpp"

#include <QButtonGroup>
#include <QLabel>
#include <QRadioButton>
#include <QVBoxLayout>

QWidget *AddInputDialog::rafflePage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(10);
	auto *info = new QLabel(tr("A raffle screen: draws a number from a range or a name from a list, shuffling for "
				   "5 seconds before the winner and the confetti. The Raffle window opens to set it up "
				   "and draw (also: right click > Raffle Window, or the RaffleDraw function)."),
				w);
	info->setObjectName("info");
	info->setWordWrap(true);
	l->addWidget(info);

	auto *numbers = new QRadioButton(tr("Numbers (a range, e.g. 1 to 50)"), w);
	auto *names = new QRadioButton(tr("Names (a list, one per line)"), w);
	numbers->setChecked(true);
	auto *group = new QButtonGroup(w);
	group->addButton(numbers);
	group->addButton(names);
	l->addWidget(numbers);
	l->addWidget(names);
	l->addStretch(1);

	makers[Raffle] = [this, names](QString *problem) -> Input * {
		Input *in = engine->addRaffleInput(names->isChecked() ? RaffleSettings::Mode::Names : RaffleSettings::Mode::Numbers);
		if (!in)
			*problem = tr("The raffle screen could not be made.");
		return in;
	};
	return w;
}
