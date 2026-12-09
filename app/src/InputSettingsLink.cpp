// Input Settings > obsMix Link (docs/42): what this input receives from the other obsMix - its Output, the sound
// (Master or a bus) and the quality - changed at any time; the input asks for the new feed at once (Link.cpp).
#include "InputSettingsDialog.hpp"

#include "Engine.hpp"
#include "Link.hpp"
#include "PageDialog.hpp"

#include <QComboBox>
#include <QLabel>

#include <obs.hpp>

QWidget *InputSettingsDialog::linkPage()
{
	auto *page = new FormPage;
	OBSDataAutoRelease s = obs_source_get_settings(input->source);
	OBSDataAutoRelease link = obs_data_get_obj(s, "obsmix_link");
	const QString id = QString::fromUtf8(obs_data_get_string(link, "id"));
	const QString name = QString::fromUtf8(obs_data_get_string(link, "name"));
	LinkManager::Peer peer;
	if (LinkManager *m = LinkManager::instance())
		for (const LinkManager::Peer &p : m->peers())
			if (p.id == id)
				peer = p;
	auto *from = new QLabel(peer.id.isEmpty() ? tr("%1 (not on the network now)").arg(name)
						  : tr("%1 (%2)").arg(peer.name, peer.host),
				page);
	page->addRow(tr("Receiving from"), from, true);

	auto *output = new QComboBox(page);
	auto *audio = new QComboBox(page);
	auto *quality = new QComboBox(page);
	LinkManager::fillChoices(peer, output, audio, quality);
	output->setCurrentIndex(std::max(0, output->findData(int(obs_data_get_int(link, "output")))));
	audio->setCurrentIndex(std::max(0, audio->findData(int(obs_data_get_int(link, "audio")))));
	quality->setCurrentIndex(std::max(0, quality->findData(int(obs_data_get_int(link, "kbps")))));
	page->addRow(tr("Output"), output, true);
	page->addRow(tr("Sound"), audio, true);
	page->addRow(tr("Quality"), quality);
	page->addNote(tr("Changes go to the other obsMix at once; the picture comes back in a few seconds. A bus that "
			 "is off over there arrives silent until it is turned on."));

	auto apply = [this, output, audio, quality, name] {
		const int out = output->currentData().toInt(), sound = audio->currentData().toInt();
		OBSDataAutoRelease now = obs_source_get_settings(input->source);
		OBSDataAutoRelease l = obs_data_get_obj(now, "obsmix_link");
		obs_data_set_int(l, "output", out);
		obs_data_set_int(l, "audio", sound);
		obs_data_set_int(l, "kbps", quality->currentData().toInt());
		OBSDataAutoRelease update = obs_data_create();
		obs_data_set_obj(update, "obsmix_link", l);
		obs_source_update(input->source, update);
		engine->renameInput(input, Engine::linkInputName(name, out, sound));
		if (LinkManager *m = LinkManager::instance())
			m->refresh(); // its SRT follows, and the new feed is asked for now
	};
	for (QComboBox *c : {output, audio, quality})
		connect(c, &QComboBox::activated, this, apply);
	return page;
}
