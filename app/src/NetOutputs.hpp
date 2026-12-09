#pragma once

#include "Engine.hpp"
#include "NetSender.hpp"
#include "RtspOutput.hpp"
#include "RtspServer.hpp"
#include "SrtOutput.hpp"

#include <array>
#include <map>
#include <memory>

// What runs for each of the 4 outputs (EngineNetwork.cpp, docs/21): a libobs view when it shows
// something else than the Program (only while it is sent: an unused view costs nothing), and its
// NDI and SRT senders.
struct OutputRuntime {
	OutputSettings applied;           // what is running
	bool running = false;
	obs_view_t *view = nullptr;
	video_t *video = nullptr;         // obs_get_video() or the view's
	obs_source_t *viewSource = nullptr; // shown by the view (compared only, not owned)
	std::unique_ptr<NetSender> ndi, omt;
	std::unique_ptr<SrtOutput> srt;
	std::unique_ptr<RtspOutput> rtsp; // its stream on NetOutputs::rtspServer
	int callUsers = 0; // Video Call guests watching it (EngineCall.cpp): rendered for them too
	// obsMix Link (EngineLink.cpp): other obsMix receive this output; one SRT per receiver and sound.
	struct LinkFeed {
		int kbps = 0;
		QString host;
		std::unique_ptr<SrtOutput> srt;
	};
	std::map<QString, LinkFeed> links; // Engine::linkWants' key -> feed

	void stop();
};

class NetOutputs {
public:
	std::array<OutputRuntime, NetOutputSettings::Count> outputs;
	std::shared_ptr<RtspServer> rtspServer; // while an output is served over RTSP
	~NetOutputs()
	{
		stopAll();
		RtspServer::setCurrent(nullptr);
	}
	void stopAll()
	{
		for (OutputRuntime &o : outputs)
			o.stop();
	}
};
