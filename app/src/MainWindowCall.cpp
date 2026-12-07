// Main window: the right-click menu of a Video Call input (docs/25): Open Call Manager,
// Copy Guest Link, Disconnect, Video Source, Audio Source, Return Video Bandwidth (To Guest),
// Advanced Settings (Remote Guest Video Bandwidth, Allow only direct peer to peer connections).

#include "MainWindow.hpp"

#include "AudioEngine.hpp"
#include "CallManager.hpp"
#include "CallReturn.hpp"
#include "Engine.hpp"
#include "Toast.hpp"
#include "VideoCall.hpp"

#include <QActionGroup>
#include <QClipboard>
#include <QGuiApplication>
#include <QMenu>

void MainWindow::addCallMenu(QMenu *menu, Input *input)
{
	const int id = input->id;
	auto withInput = [this, id](auto f) {
		return [this, id, f] {
			if (Input *in = engine->findInput(id))
				f(in);
		};
	};
	// A submenu of checkable choices for one setting.
	auto choices = [&](QMenu *target, const char *setting, const QList<QPair<QString, int>> &items) {
		auto *group = new QActionGroup(target);
		const int now = Engine::callSetting(input, setting);
		for (const auto &[text, value] : items) {
			QAction *a = target->addAction(text);
			a->setCheckable(true);
			a->setChecked(value == now);
			group->addAction(a);
			connect(a, &QAction::triggered, this,
				withInput([this, setting, value = value](Input *in) { engine->setCallSetting(in, setting, value); }));
		}
	};

	connect(menu->addAction(tr("Open Call Manager")), &QAction::triggered, this,
		withInput([this](Input *in) { CallManager::showFor(engine, in, this); }));
	connect(menu->addAction(tr("Copy Guest Link")), &QAction::triggered, this, withInput([this](Input *in) {
		const QString link = VideoCall::guestLink(in->source);
		QGuiApplication::clipboard()->setText(link);
		showNotice(tr("Guest link copied: %1").arg(link));
	}));
	QAction *disconnect = menu->addAction(tr("Disconnect"));
	disconnect->setEnabled(VideoCall::guestConnected(input->source));
	connect(disconnect, &QAction::triggered, this, withInput([](Input *in) { VideoCall::disconnect(in->source); }));
	menu->addSeparator();

	choices(menu->addMenu(tr("Video Source")), "call_video_source",
		{{tr("None"), 0}, {tr("Output 1"), 1}, {tr("Output 2"), 2}, {tr("Output 3"), 3}, {tr("Output 4"), 4}});
	QList<QPair<QString, int>> mixes = {{tr("Master"), AudioTap::Master}, {tr("Headphones"), AudioTap::Headphones}};
	for (int b = 0; b < AudioEngine::BusCount; b++)
		mixes.append({tr("Bus %1").arg(engine->audio()->busLabel(b)), b + 1});
	choices(menu->addMenu(tr("Audio Source")), "call_audio_source", mixes);
	menu->addSeparator();

	QAction *title = menu->addAction(tr("Return Video Bandwidth (To Guest)"));
	title->setEnabled(false);
	QList<QPair<QString, int>> qualities;
	for (int q = 0; q < CallReturnVideo::QualityCount; q++)
		qualities.append({QString::fromLatin1(CallReturnVideo::qualities[q].name), q});
	choices(menu, "call_return_quality", qualities);
	menu->addSeparator();

	QMenu *advanced = menu->addMenu(tr("Advanced Settings"));
	choices(advanced->addMenu(tr("Remote Guest Video Bandwidth")), "call_guest_kbps",
		{{tr("Auto"), 0}, {"300 Kbps", 300}, {"500 Kbps", 500}, {"1000 Kbps", 1000}, {"2000 Kbps", 2000}, {"4000 Kbps", 4000}});
	OBSDataAutoRelease s = obs_source_get_settings(input->source);
	QAction *p2p = advanced->addAction(tr("Allow only direct peer to peer connections"));
	p2p->setCheckable(true);
	p2p->setChecked(obs_data_get_bool(s, "call_p2p_only"));
	connect(p2p, &QAction::triggered, this, withInput([this](Input *in) {
		OBSDataAutoRelease now = obs_source_get_settings(in->source);
		engine->setCallFlag(in, "call_p2p_only", !obs_data_get_bool(now, "call_p2p_only"));
	}));
	QAction *autoReconnect = advanced->addAction(tr("Reconnect by itself when the picture stops"));
	autoReconnect->setCheckable(true);
	autoReconnect->setChecked(obs_data_get_bool(s, "call_auto_reconnect"));
	connect(autoReconnect, &QAction::triggered, this, withInput([this](Input *in) {
		OBSDataAutoRelease now = obs_source_get_settings(in->source);
		engine->setCallFlag(in, "call_auto_reconnect", !obs_data_get_bool(now, "call_auto_reconnect"));
	}));
}

void MainWindow::checkGuestMessages()
{
	for (const auto &in : engine->inputs()) {
		if (in->type != InputType::Call)
			continue;
		QString last;
		const int count = VideoCall::guestMessages(in->source, &last);
		int &seen = guestMessagesSeen[in->id];
		if (count > seen && !last.isEmpty()) {
			// "Ana: text" -> "Ana (Call 3): text", cut short: the whole conversation is in the Call Manager.
			const qsizetype colon = last.indexOf(QStringLiteral(": "));
			QString text = colon > 0 ? tr("%1 (%2): %3").arg(last.left(colon), in->name, last.mid(colon + 2)) : last;
			if (text.size() > 140)
				text = text.left(137) + QStringLiteral("...");
			Toast::show(this, text, Toast::Kind::Message, 10000);
		}
		seen = count;
	}
}
