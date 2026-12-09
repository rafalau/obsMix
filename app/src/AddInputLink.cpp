// Add Input > obsMix (obsMix Link, docs/42): another obsMix on the same network (ZeroTier or local), one of its
// Outputs with the Master or a bus, over SRT at 800 ms latency. Nothing to type: it is found on the network.
#include "AddInputDialog.hpp"

#include "Engine.hpp"
#include "Link.hpp"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

QWidget *AddInputDialog::linkPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(8);
	auto *info = new QLabel(tr("Receive an Output of another obsMix on the same network (the same ZeroTier network, or this "
				   "local network), with its Master or one of its buses. It goes over SRT with 800 ms latency, and "
				   "connects again by itself. The other obsMix needs this version too."),
				w);
	info->setObjectName("info");
	info->setWordWrap(true);
	l->addWidget(info);

	auto *found = new QListWidget(w);
	l->addWidget(found, 1);
	auto *none = new QLabel(tr("Looking for obsMix on the network... If the other one does not show up, type its address "
				   "(its ZeroTier IP, for example) and press Find."),
				w);
	none->setObjectName("info");
	none->setWordWrap(true);
	l->addWidget(none);

	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(10);
	auto *address = new QLineEdit(w);
	address->setPlaceholderText(tr("IP of the other obsMix"));
	auto *find = new QPushButton(tr("Find"), w);
	auto *output = new QComboBox(w);
	auto *audio = new QComboBox(w);
	auto *quality = new QComboBox(w);
	for (int kbps : {2500, 4000, 6000, 8000})
		quality->addItem(tr("%1 Mbps").arg(kbps / 1000.0), kbps);
	quality->setCurrentIndex(1);
	int row = 0;
	grid->addWidget(new QLabel(tr("Address"), w), row, 0, Qt::AlignRight);
	grid->addWidget(address, row, 1);
	grid->addWidget(find, row++, 2);
	grid->addWidget(new QLabel(tr("Output"), w), row, 0, Qt::AlignRight);
	grid->addWidget(output, row++, 1, 1, 2);
	grid->addWidget(new QLabel(tr("Sound"), w), row, 0, Qt::AlignRight);
	grid->addWidget(audio, row++, 1, 1, 2);
	grid->addWidget(new QLabel(tr("Quality"), w), row, 0, Qt::AlignRight);
	grid->addWidget(quality, row++, 1, 1, 2);
	grid->setColumnStretch(1, 1);
	l->addLayout(grid);

	LinkManager *manager = LinkManager::instance();
	auto current = [found, manager]() -> LinkManager::Peer {
		const QString id = found->currentItem() ? found->currentItem()->data(Qt::UserRole).toString() : QString();
		if (manager)
			for (const LinkManager::Peer &p : manager->peers())
				if (p.id == id)
					return p;
		return {};
	};
	// The Outputs and sounds of the obsMix picked.
	auto showChoices = [current, output, audio] {
		const LinkManager::Peer p = current();
		const int wasOutput = output->currentData().toInt(), wasAudio = audio->currentData().toInt();
		output->clear();
		audio->clear();
		if (p.id.isEmpty())
			return;
		for (int i = 0; i < 4; i++)
			output->addItem(tr("Output %1 - %2").arg(i + 1).arg(p.outputs.value(i)), i + 1);
		audio->addItem(tr("Master"), 0);
		for (int b : p.buses)
			audio->addItem(tr("Bus %1").arg(QChar('A' + b - 1)), b);
		output->setCurrentIndex(std::max(0, output->findData(wasOutput)));
		audio->setCurrentIndex(std::max(0, audio->findData(wasAudio)));
	};
	auto fill = [found, none, manager, showChoices] {
		const QString chosen = found->currentItem() ? found->currentItem()->data(Qt::UserRole).toString() : QString();
		found->clear();
		if (manager)
			for (const LinkManager::Peer &p : manager->peers()) {
				auto *item = new QListWidgetItem(QStringLiteral("%1   (%2)").arg(p.name, p.host), found);
				item->setData(Qt::UserRole, p.id);
				if (p.id == chosen || (chosen.isEmpty() && found->count() == 1))
					found->setCurrentItem(item);
			}
		none->setVisible(found->count() == 0);
		showChoices();
	};
	fill();
	if (manager)
		connect(manager, &LinkManager::peersChanged, w, fill);
	connect(found, &QListWidget::currentItemChanged, w, showChoices);
	connect(found, &QListWidget::itemDoubleClicked, this, [this] { accept(); });
	connect(find, &QPushButton::clicked, w, [manager, address] {
		if (manager && !address->text().trimmed().isEmpty())
			manager->ask(address->text().trimmed());
	});

	makers[Link] = [this, current, output, audio, quality](QString *problem) -> Input * {
		const LinkManager::Peer p = current();
		if (p.id.isEmpty()) {
			*problem = tr("Pick the obsMix to receive (or type its address and press Find).");
			return nullptr;
		}
		Engine::LinkTarget t;
		t.id = p.id;
		t.name = p.name;
		t.host = p.host;
		t.api = p.api;
		t.output = output->currentData().toInt();
		t.audio = audio->currentData().toInt();
		t.kbps = quality->currentData().toInt();
		Input *in = engine->addLinkInput(t);
		if (!in)
			*problem = tr("Could not create the input.");
		return in;
	};
	return w;
}
