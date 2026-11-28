// Engine: the Video Call return feeds (docs/25). Each connected guest gets one of the 4 Outputs
// (encoded once per Output and quality, shared - CallReturnVideo) and a mix without their own voice
// (an AudioTap in the mixer). Only while a guest is connected: an idle call input costs nothing.
// Checked twice a second (cheap: a few settings read) and right after the operator changes them.

#include "Engine.hpp"

#include "AudioEngine.hpp"
#include "CallReturn.hpp"
#include "NetOutputs.hpp"
#include "VideoCall.hpp"

#include <QJsonObject>
#include <QTimer>

#include <algorithm>
#include <map>

struct CallReturns {
	std::map<std::pair<int, int>, std::unique_ptr<CallReturnVideo>> encoders; // (output 1..4, quality)
	struct Guest {
		obs_source_t *source = nullptr; // compared / used only while the input exists
		int output = 0, quality = 0, subscription = 0;
		std::shared_ptr<AudioTap> tap;
	};
	std::map<int, Guest> guests; // input id
};

int Engine::callSetting(const Input *input, const char *name)
{
	OBSDataAutoRelease s = obs_source_get_settings(input->source);
	return int(obs_data_get_int(s, name));
}

void Engine::setCallSetting(Input *input, const char *name, int value)
{
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_int(s, name, value);
	obs_source_update(input->source, s);
	syncCallReturns();
	emit stateChanged(); // the project autosaves
}

void Engine::setCallFlag(Input *input, const char *name, bool value)
{
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_bool(s, name, value);
	obs_source_update(input->source, s);
	emit stateChanged();
}

void Engine::setCallText(Input *input, const char *name, const QString &value)
{
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, name, value.toUtf8().constData());
	obs_source_update(input->source, s);
	emit stateChanged();
}

// What a guest changed on their page (muted, camera off, another device, their own picture) goes
// into the input's settings: it stays - also when the operator changes something else, opens the
// Call Manager or the guest joins again - until the operator or the guest changes it.
void Engine::keepGuestChanges()
{
	bool changed = false;
	for (const auto &owned : inputList) {
		if (owned->type != InputType::Call)
			continue;
		const QJsonObject c = VideoCall::takeGuestChanges(owned->source);
		if (c.isEmpty())
			continue;
		OBSDataAutoRelease s = obs_data_create();
		for (auto [key, name] : {std::pair{"mic", "call_mic"}, std::pair{"cam", "call_cam"}, std::pair{"selfView", "call_self_view"}})
			if (c.contains(QLatin1String(key)))
				obs_data_set_bool(s, name, c[QLatin1String(key)].toBool());
		for (auto [key, name] : {std::pair{"micId", "call_mic_id"}, std::pair{"camId", "call_cam_id"}})
			if (c.contains(QLatin1String(key)))
				obs_data_set_string(s, name, c[QLatin1String(key)].toString().toUtf8().constData());
		if (c.contains(QLatin1String("selfCorner")))
			obs_data_set_int(s, "call_self_corner", c[QLatin1String("selfCorner")].toInt() & 3);
		obs_source_update(owned->source, s);
		changed = true;
	}
	if (changed)
		emit stateChanged(); // the project autosaves
}

// The return encoders using output `index` (0..3; -1 = all) go before its video does.
void Engine::dropCallEncoders(int index)
{
	if (!callReturns)
		return;
	for (auto &[id, g] : callReturns->guests) {
		if (index >= 0 && g.output != index + 1)
			continue;
		auto it = callReturns->encoders.find({g.output, g.quality});
		if (it != callReturns->encoders.end() && g.subscription)
			it->second->unsubscribe(g.subscription);
		g.subscription = 0;
		g.output = 0;
	}
	for (auto it = callReturns->encoders.begin(); it != callReturns->encoders.end();)
		it = (index < 0 || it->first.first == index + 1) ? callReturns->encoders.erase(it) : std::next(it);
}

void Engine::stopCallReturns()
{
	if (!callReturns)
		return;
	dropCallEncoders(-1);
	for (auto &[id, g] : callReturns->guests)
		if (g.tap)
			audioEngine->removeTap(g.tap);
	callReturns->guests.clear();
	for (NetOutputs *n = net.get(); n; n = nullptr)
		for (OutputRuntime &rt : n->outputs)
			rt.callUsers = 0;
}

void Engine::syncCallReturns()
{
	if (!started)
		return;
	if (!callReturns) {
		callReturns = std::make_shared<CallReturns>();
		CallReturnVideo::registerType();
		auto *timer = new QTimer(this);
		connect(timer, &QTimer::timeout, this, &Engine::syncCallReturns);
		timer->start(500);
	}
	keepGuestChanges();
	struct Want {
		obs_source_t *source;
		int output, quality, mix;
	};
	std::map<int, Want> wants;
	std::array<int, NetOutputSettings::Count> users{};
	for (const auto &owned : inputList) {
		const Input *in = owned.get();
		if (in->type != InputType::Call || !VideoCall::guestConnected(in->source))
			continue;
		OBSDataAutoRelease s = obs_source_get_settings(in->source);
		const int output = std::clamp(int(obs_data_get_int(s, "call_video_source")), 0, NetOutputSettings::Count);
		const int quality = std::clamp(int(obs_data_get_int(s, "call_return_quality")), 0, CallReturnVideo::QualityCount - 1);
		wants[in->id] = {in->source, output, quality, int(obs_data_get_int(s, "call_audio_source"))};
		if (output > 0)
			users[size_t(output - 1)]++;
	}

	// Guests gone or changed: off their encoder, and their tap away when the call ended.
	for (auto it = callReturns->guests.begin(); it != callReturns->guests.end();) {
		CallReturns::Guest &g = it->second;
		const auto want = wants.find(it->first);
		const bool keepVideo = want != wants.end() && want->second.output == g.output && want->second.quality == g.quality;
		if (!keepVideo && g.subscription) {
			auto enc = callReturns->encoders.find({g.output, g.quality});
			if (enc != callReturns->encoders.end())
				enc->second->unsubscribe(g.subscription);
			g.subscription = 0;
			g.output = 0;
		}
		if (want == wants.end()) {
			if (g.tap)
				audioEngine->removeTap(g.tap);
			if (findInput(it->first))
				VideoCall::setReturnAudio(g.source, nullptr);
			it = callReturns->guests.erase(it);
		} else {
			++it;
		}
	}

	// The Outputs the guests watch are rendered (even when not sent anywhere else).
	if (net || std::any_of(users.begin(), users.end(), [](int u) { return u > 0; })) {
		if (!net)
			net = std::make_unique<NetOutputs>();
		bool changed = false;
		for (size_t i = 0; i < users.size(); i++) {
			changed |= net->outputs[i].callUsers != users[i];
			net->outputs[i].callUsers = users[i];
		}
		if (changed)
			applyNetOutputs();
	}

	for (const auto &[id, want] : wants) {
		CallReturns::Guest &g = callReturns->guests[id];
		g.source = want.source;
		if (!g.tap) {
			g.tap = audioEngine->addTap(want.source, want.mix);
			VideoCall::setReturnAudio(want.source, g.tap);
		} else if (g.tap->mix != want.mix) {
			audioEngine->setTapMix(g.tap, want.mix);
		}
		if (want.output <= 0 || g.subscription)
			continue;
		const OutputRuntime &rt = net->outputs[size_t(want.output - 1)];
		if (!rt.video)
			continue;
		auto &encoder = callReturns->encoders[{want.output, want.quality}];
		if (!encoder) {
			encoder = std::make_unique<CallReturnVideo>(
				rt.video, want.quality, QStringLiteral("obsMix Call Output %1 q%2").arg(want.output).arg(want.quality));
			if (!encoder->ok()) {
				encoder.reset();
				callReturns->encoders.erase({want.output, want.quality});
				continue;
			}
		}
		g.subscription = encoder->subscribe(VideoCall::videoSink(want.source));
		g.output = want.output;
		g.quality = want.quality;
	}

	// Encoders nobody watches stop.
	for (auto it = callReturns->encoders.begin(); it != callReturns->encoders.end();)
		it = it->second->empty() ? callReturns->encoders.erase(it) : std::next(it);
}
