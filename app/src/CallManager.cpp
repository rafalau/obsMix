#include "CallManager.hpp"

#include "AudioEngine.hpp"
#include "CallCameraPanel.hpp"
#include "CallReturn.hpp"
#include "Engine.hpp"
#include "VideoCall.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace {

const char *Style = R"(
CallManager { background: #23262E; }
QLabel, QCheckBox, QGroupBox { color: #FFFFFF; }
QGroupBox { border: 1px solid #4A5163; border-radius: 4px; margin-top: 10px; padding-top: 8px; font-weight: 600; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }
QLabel#state { font-size: 15px; font-weight: 600; }
QLabel#stats { color: #9AA4AE; }
QPushButton#toggle { min-width: 130px; }
QPushButton#toggle:checked { background: #1F7A3A; }
QPushButton#toggle:!checked { background: #8B1A1A; }
QListWidget { background: #161B21; color: #E7EAF0; border: 1px solid #4A5163; }
)";

void fillCombo(QComboBox *combo, const QList<QPair<QString, QVariant>> &items)
{
	combo->clear();
	for (const auto &[text, value] : items)
		combo->addItem(text, value);
}

void selectData(QComboBox *combo, const QVariant &value)
{
	const int i = combo->findData(value);
	if (i >= 0 && i != combo->currentIndex())
		combo->setCurrentIndex(i);
}

QString settingText(const Input *input, const char *name)
{
	OBSDataAutoRelease s = obs_source_get_settings(input->source);
	return QString::fromUtf8(obs_data_get_string(s, name));
}

bool settingFlag(const Input *input, const char *name)
{
	OBSDataAutoRelease s = obs_source_get_settings(input->source);
	return obs_data_get_bool(s, name);
}

} // namespace

void CallManager::showFor(Engine *engine, Input *input, QWidget *parent)
{
	CallManager *w = parent->findChild<CallManager *>();
	if (!w)
		w = new CallManager(engine, parent);
	if (input)
		w->select(input);
	w->show();
	w->raise();
	w->activateWindow();
}

CallManager::CallManager(Engine *engine_, QWidget *parent) : QWidget(parent, Qt::Window), engine(engine_)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("Call Manager"));
	setStyleSheet(QString::fromLatin1(Style));
	resize(980, 640);

	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(12, 10, 12, 10);

	// Which call, its state and statistics, its link.
	auto *top = new QHBoxLayout;
	calls = new QComboBox(this);
	calls->setMinimumWidth(260);
	top->addWidget(calls);
	state = new QLabel(this);
	state->setObjectName("state");
	top->addWidget(state, 1);
	auto *copy = new QPushButton(tr("Copy Guest Link"), this);
	auto *hangup = new QPushButton(tr("Disconnect"), this);
	top->addWidget(copy);
	top->addWidget(hangup);
	l->addLayout(top);
	auto *statsRow = new QHBoxLayout;
	videoStats = new QLabel(this);
	audioStats = new QLabel(this);
	link = new QLabel(this);
	for (QLabel *s : {videoStats, audioStats, link})
		s->setObjectName("stats");
	link->setTextInteractionFlags(Qt::TextSelectableByMouse);
	statsRow->addWidget(videoStats);
	statsRow->addSpacing(20);
	statsRow->addWidget(audioStats);
	statsRow->addStretch(1);
	statsRow->addWidget(link);
	l->addLayout(statsRow);

	auto *columns = new QHBoxLayout;
	l->addLayout(columns, 1);

	// The guest: everything on their side, under the operator's control.
	auto *guestBox = new QGroupBox(tr("Guest"), this);
	auto *gl = new QFormLayout(guestBox);
	mic = new QPushButton(guestBox);
	cam = new QPushButton(guestBox);
	selfView = new QPushButton(guestBox);
	for (QPushButton *b : {mic, cam, selfView}) {
		b->setObjectName("toggle");
		b->setCheckable(true);
	}
	auto *toggles = new QHBoxLayout;
	toggles->addWidget(mic);
	toggles->addWidget(cam);
	toggles->addWidget(selfView);
	toggles->addStretch(1);
	gl->addRow(toggles);
	camDevice = new QComboBox(guestBox);
	micDevice = new QComboBox(guestBox);
	size = new QComboBox(guestBox);
	fillCombo(size, {{"360p", 360}, {"540p", 540}, {"720p", 720}, {"1080p", 1080}});
	fps = new QComboBox(guestBox);
	fillCombo(fps, {{"15", 15}, {"24", 24}, {"25", 25}, {"30", 30}});
	guestKbps = new QComboBox(guestBox);
	fillCombo(guestKbps, {{tr("Auto"), 0}, {"300 Kbps", 300}, {"500 Kbps", 500}, {"1000 Kbps", 1000},
			      {"2000 Kbps", 2000}, {"4000 Kbps", 4000}});
	agc = new QCheckBox(tr("Auto gain (AGC)"), guestBox);
	ns = new QCheckBox(tr("Noise suppression"), guestBox);
	ec = new QCheckBox(tr("Echo cancellation"), guestBox);
	locked = new QCheckBox(tr("Lock the guest's own controls"), guestBox);
	selfCorner = new QComboBox(guestBox);
	fillCombo(selfCorner, {{tr("Top left"), 0}, {tr("Top right"), 1}, {tr("Bottom left"), 2}, {tr("Bottom right"), 3}});
	gl->addRow(tr("Own picture corner"), selfCorner);
	gl->addRow(tr("Camera"), camDevice);
	gl->addRow(tr("Microphone"), micDevice);
	gl->addRow(tr("Picture size"), size);
	gl->addRow(tr("Frame rate"), fps);
	gl->addRow(tr("Guest video bandwidth"), guestKbps);
	gl->addRow(agc);
	gl->addRow(ns);
	gl->addRow(ec);
	gl->addRow(locked);
	auto *left = new QVBoxLayout;
	left->addWidget(guestBox);
	cameraPanel = new CallCameraPanel(this);
	left->addWidget(cameraPanel);
	left->addStretch(1);
	columns->addLayout(left, 1);

	// The return feed (what the guest sees and hears) and the chat.
	auto *right = new QVBoxLayout;
	auto *returnBox = new QGroupBox(tr("Return Feed (To Guest)"), this);
	auto *rl = new QFormLayout(returnBox);
	videoSource = new QComboBox(returnBox);
	fillCombo(videoSource, {{tr("None"), 0}, {tr("Output 1"), 1}, {tr("Output 2"), 2}, {tr("Output 3"), 3}, {tr("Output 4"), 4}});
	audioSource = new QComboBox(returnBox);
	QList<QPair<QString, QVariant>> mixes = {{tr("Master"), int(AudioTap::Master)}, {tr("Headphones"), int(AudioTap::Headphones)}};
	for (int b = 0; b < AudioEngine::BusCount; b++)
		mixes.append({tr("Bus %1").arg(engine->audio()->busLabel(b)), b + 1});
	fillCombo(audioSource, mixes);
	quality = new QComboBox(returnBox);
	for (int q = 0; q < CallReturnVideo::QualityCount; q++)
		quality->addItem(QString::fromLatin1(CallReturnVideo::qualities[q].name), q);
	p2p = new QCheckBox(tr("Allow only direct peer to peer connections"), returnBox);
	rl->addRow(tr("Video Source"), videoSource);
	rl->addRow(tr("Audio Source"), audioSource);
	rl->addRow(tr("Video Bandwidth"), quality);
	rl->addRow(p2p);
	autoReconnect = new QCheckBox(tr("Reconnect by itself when the picture stops (sound still coming)"), returnBox);
	rl->addRow(autoReconnect);
	right->addWidget(returnBox);
	auto *chatBox = new QGroupBox(tr("Chat"), this);
	auto *cl = new QVBoxLayout(chatBox);
	chat = new QListWidget(chatBox);
	chat->setWordWrap(true);
	cl->addWidget(chat, 1);
	auto *chatRow = new QHBoxLayout;
	chatText = new QLineEdit(chatBox);
	auto *send = new QPushButton(tr("Send"), chatBox);
	chatRow->addWidget(chatText, 1);
	chatRow->addWidget(send);
	cl->addLayout(chatRow);
	right->addWidget(chatBox, 1);
	columns->addLayout(right, 1);

	// Changes -> the input's settings (the call tells the guest page at once).
	auto withInput = [this](auto f) {
		return [this, f](auto...) {
			if (updating)
				return;
			if (Input *in = current())
				f(in);
		};
	};
	connect(calls, &QComboBox::currentIndexChanged, this, [this] {
		if (!updating)
			select(engine->findInput(calls->currentData().toInt()));
	});
	connect(mic, &QPushButton::clicked, this, withInput([this](Input *in) { engine->setCallFlag(in, "call_mic", mic->isChecked()); }));
	connect(cam, &QPushButton::clicked, this, withInput([this](Input *in) { engine->setCallFlag(in, "call_cam", cam->isChecked()); }));
	connect(camDevice, &QComboBox::activated, this,
		withInput([this](Input *in) { engine->setCallText(in, "call_cam_id", camDevice->currentData().toString()); }));
	connect(micDevice, &QComboBox::activated, this,
		withInput([this](Input *in) { engine->setCallText(in, "call_mic_id", micDevice->currentData().toString()); }));
	connect(size, &QComboBox::activated, this, withInput([this](Input *in) { engine->setCallSetting(in, "call_height", size->currentData().toInt()); }));
	connect(fps, &QComboBox::activated, this, withInput([this](Input *in) { engine->setCallSetting(in, "call_fps", fps->currentData().toInt()); }));
	connect(guestKbps, &QComboBox::activated, this,
		withInput([this](Input *in) { engine->setCallSetting(in, "call_guest_kbps", guestKbps->currentData().toInt()); }));
	for (auto [box, name] : {std::pair{agc, "call_agc"}, std::pair{ns, "call_ns"}, std::pair{ec, "call_ec"},
				 std::pair{locked, "call_locked"}, std::pair{p2p, "call_p2p_only"},
				 std::pair{autoReconnect, "call_auto_reconnect"}})
		connect(box, &QCheckBox::clicked, this, withInput([this, box = box, name = name](Input *in) { engine->setCallFlag(in, name, box->isChecked()); }));
	connect(selfView, &QPushButton::clicked, this,
		withInput([this](Input *in) { engine->setCallFlag(in, "call_self_view", selfView->isChecked()); }));
	connect(cameraPanel, &CallCameraPanel::changed, this, [this](const QJsonObject &wanted) {
		if (Input *in = current())
			engine->setCallText(in, "call_camera", QString::fromUtf8(QJsonDocument(wanted).toJson(QJsonDocument::Compact)));
	});
	connect(selfCorner, &QComboBox::activated, this,
		withInput([this](Input *in) { engine->setCallSetting(in, "call_self_corner", selfCorner->currentData().toInt()); }));
	connect(videoSource, &QComboBox::activated, this,
		withInput([this](Input *in) { engine->setCallSetting(in, "call_video_source", videoSource->currentData().toInt()); }));
	connect(audioSource, &QComboBox::activated, this,
		withInput([this](Input *in) { engine->setCallSetting(in, "call_audio_source", audioSource->currentData().toInt()); }));
	connect(quality, &QComboBox::activated, this,
		withInput([this](Input *in) { engine->setCallSetting(in, "call_return_quality", quality->currentData().toInt()); }));
	connect(copy, &QPushButton::clicked, this, withInput([](Input *in) { QGuiApplication::clipboard()->setText(VideoCall::guestLink(in->source)); }));
	connect(hangup, &QPushButton::clicked, this, withInput([](Input *in) { VideoCall::disconnect(in->source); }));
	auto sendChat = withInput([this](Input *in) {
		VideoCall::sendChat(in->source, chatText->text());
		chatText->clear();
	});
	connect(send, &QPushButton::clicked, this, sendChat);
	connect(chatText, &QLineEdit::returnPressed, this, sendChat);

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &CallManager::refresh);
	timer->start(500);
}

Input *CallManager::current() const
{
	Input *in = engine->findInput(inputId);
	return in && in->type == InputType::Call ? in : nullptr;
}

void CallManager::fillCalls()
{
	updating = true;
	calls->clear();
	for (const auto &in : engine->inputs())
		if (in->type == InputType::Call)
			calls->addItem(QStringLiteral("%1  %2").arg(engine->numberText(in.get())).arg(in->name), in->id);
	selectData(calls, inputId);
	updating = false;
}

void CallManager::select(Input *input)
{
	if (!input || input->type != InputType::Call)
		return;
	inputId = input->id;
	chat->clear();
	chatShown = 0;
	fillCalls();
	refresh();
}

void CallManager::refresh()
{
	if (calls->count() != int(std::count_if(engine->inputs().begin(), engine->inputs().end(),
					       [](const auto &in) { return in->type == InputType::Call; })))
		fillCalls();
	Input *in = current();
	setEnabled(in != nullptr);
	if (!in) {
		state->setText(tr("No Video Call input"));
		return;
	}
	updating = true;
	const VideoCall::Guest g = VideoCall::guest(in->source);
	state->setText(VideoCall::pictureStopped(in->source) ? VideoCall::state(in->source)
			: g.connected                                ? tr("%1 - connected").arg(g.name)
								     : VideoCall::state(in->source));
	state->setStyleSheet(g.connected ? "color: #4CD964;" : "color: #FFB020;");
	videoStats->setText(g.videoStats);
	audioStats->setText(g.audioStats);
	link->setText(VideoCall::guestLink(in->source));

	// The guest's real state (what their page reports), else what was asked.
	const bool micOn = g.state.contains("mic") ? g.state["mic"].toBool() : settingFlag(in, "call_mic");
	const bool camOn = g.state.contains("cam") ? g.state["cam"].toBool() : settingFlag(in, "call_cam");
	mic->setChecked(micOn);
	mic->setText(micOn ? tr("Microphone On") : tr("Microphone Off"));
	cam->setChecked(camOn);
	cam->setText(camOn ? tr("Camera On") : tr("Camera Off"));
	auto devices = [](QComboBox *combo, const QJsonArray &list, const QString &selected) {
		QList<QPair<QString, QVariant>> items{{tr("Default"), QString()}};
		for (const QJsonValue &v : list)
			items.append({v.toObject()["label"].toString(), v.toObject()["id"].toString()});
		if (combo->count() != items.size() || (combo->count() > 1 && combo->itemData(1) != items[1].second))
			fillCombo(combo, items);
		selectData(combo, selected);
	};
	devices(camDevice, g.state["cams"].toArray(), g.state.contains("camId") ? g.state["camId"].toString() : settingText(in, "call_cam_id"));
	devices(micDevice, g.state["mics"].toArray(), g.state.contains("micId") ? g.state["micId"].toString() : settingText(in, "call_mic_id"));
	selectData(size, Engine::callSetting(in, "call_height"));
	selectData(fps, Engine::callSetting(in, "call_fps"));
	selectData(guestKbps, Engine::callSetting(in, "call_guest_kbps"));
	agc->setChecked(settingFlag(in, "call_agc"));
	ns->setChecked(settingFlag(in, "call_ns"));
	ec->setChecked(settingFlag(in, "call_ec"));
	locked->setChecked(settingFlag(in, "call_locked"));
	// What the guest's page shows (they may have moved it), else what was asked.
	const bool selfOn = g.state.contains("selfView") ? g.state["selfView"].toBool() : settingFlag(in, "call_self_view");
	selfView->setChecked(selfOn);
	selfView->setText(selfOn ? tr("Own Picture On") : tr("Own Picture Off"));
	selectData(selfCorner, g.state.contains("selfCorner") ? g.state["selfCorner"].toInt() : Engine::callSetting(in, "call_self_corner"));
	selfCorner->setEnabled(selfOn);
	cameraPanel->show(g.state["camCaps"].toObject(), g.state["camNow"].toObject(),
			  QJsonDocument::fromJson(settingText(in, "call_camera").toUtf8()).object());
	p2p->setChecked(settingFlag(in, "call_p2p_only"));
	autoReconnect->setChecked(settingFlag(in, "call_auto_reconnect"));
	selectData(videoSource, Engine::callSetting(in, "call_video_source"));
	selectData(audioSource, Engine::callSetting(in, "call_audio_source"));
	selectData(quality, Engine::callSetting(in, "call_return_quality"));
	for (; chatShown < g.chat.size(); chatShown++)
		chat->addItem(g.chat[chatShown]);
	if (chat->count())
		chat->scrollToBottom();
	updating = false;
}
