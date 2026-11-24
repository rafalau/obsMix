#include "NetSender.hpp"

#include "NdiRuntime.hpp"
#include "Omt.hpp"

#include <obs.h>

#include <obs.hpp>

#include <algorithm>
#include <cstring>

namespace {

constexpr const char *OutputId = "obsmix_ndi_output";

// A raw libobs output bound to the video of the output it sends (the Program, or a view showing
// Preview / MultiView / an input): libobs renders a view only while an output uses it.
void *outCreate(obs_data_t *settings, obs_output_t *)
{
	return reinterpret_cast<void *>(obs_data_get_int(settings, "self"));
}

void outDestroy(void *) {}

bool outStart(void *data)
{
	auto *self = static_cast<NetSender *>(data);
	if (!obs_output_can_begin_data_capture(self->output, 0))
		return false;
	return obs_output_begin_data_capture(self->output, 0);
}

void outStop(void *data, uint64_t)
{
	obs_output_end_data_capture(static_cast<NetSender *>(data)->output);
}

void outVideo(void *data, video_data *frame)
{
	NetSender::onVideo(data, frame);
}

void outAudio(void *data, audio_data *frames)
{
	NetSender::onAudio(data, 0, frames);
}

const char *outName(void *)
{
	return "obsMix NDI Output";
}

} // namespace

void NetSender::registerType()
{
	obs_output_info info = {};
	info.id = OutputId;
	info.flags = OBS_OUTPUT_AV;
	info.get_name = outName;
	info.create = outCreate;
	info.destroy = outDestroy;
	info.start = outStart;
	info.stop = outStop;
	info.raw_video = outVideo;
	info.raw_audio = outAudio;
	obs_register_output(&info);
}

NetSender::NetSender(Protocol protocol_, const QString &name, video_t *video) : protocol(protocol_)
{
	const NDIlib_v6 *ndi = protocol == Protocol::Ndi ? Ndi::runtime() : nullptr;
	obs_video_info ovi = {};
	obs_audio_info oai = {};
	if ((protocol == Protocol::Ndi && !ndi) || (protocol == Protocol::Omt && !Omt::available()) ||
	    !obs_get_video_info(&ovi) || !obs_get_audio_info(&oai))
		return;
	const video_output_info *voi = video ? video_output_get_info(video) : nullptr;
	if (!voi)
		return;
	width = voi->width;
	height = voi->height;
	fpsNum = voi->fps_num;
	fpsDen = voi->fps_den;
	sampleRate = oai.samples_per_sec;
	channels = std::max<uint32_t>(1, uint32_t(get_audio_channels(oai.speakers)));

	const QByteArray utf8 = name.toUtf8();
	if (protocol == Protocol::Omt) {
		send = Omt::sendCreate(name);
	} else {
		NDIlib_send_create_t create;
		create.p_ndi_name = utf8.constData();
		create.p_groups = nullptr;
		create.clock_video = false; // paced by libobs, which hands over each frame as it is made
		create.clock_audio = false;
		send = ndi->send_create(&create);
	}
	if (!send)
		return;

	const size_t frameBytes = size_t(width) * height * 3 / 2; // NV12
	pending.resize(frameBytes);
	sending.resize(frameBytes);
	for (AudioBlock &b : audio)
		b.samples.resize(size_t(SlotFrames) * channels);

	thread = std::thread(&NetSender::run, this);
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "self", reinterpret_cast<long long>(this));
	output = obs_output_create(OutputId, utf8.constData(), settings, nullptr);
	if (output) {
		obs_output_set_media(output, video, obs_get_audio());
		obs_output_set_mixer(output, 0); // the Master
		if (!obs_output_start(output))
			blog(LOG_WARNING, "[obsMix %s] output \"%s\" did not start", tag(), utf8.constData());
	}
	blog(LOG_INFO, "[obsMix %s] sending \"%s\" %ux%u", tag(), utf8.constData(), width, height);
}

NetSender::~NetSender()
{
	if (!send)
		return;
	if (output) {
		obs_output_stop(output);
		obs_output_release(output);
		output = nullptr;
	}
	{
		std::lock_guard<std::mutex> lock(mutex);
		quit = true;
	}
	wake.notify_all();
	if (thread.joinable())
		thread.join();
	if (protocol == Protocol::Omt)
		Omt::sendDestroy(send);
	else if (const NDIlib_v6 *ndi = Ndi::runtime())
		ndi->send_destroy(static_cast<NDIlib_send_instance_t>(send));
	blog(LOG_INFO, "[obsMix %s] stopped: %llu frames in, %llu sent; %llu audio blocks sent, %llu dropped",
	     tag(), (unsigned long long)framesIn, (unsigned long long)framesSent, (unsigned long long)blocksSent,
	     (unsigned long long)blocksDropped);
}

int NetSender::connections() const
{
	if (protocol == Protocol::Omt)
		return Omt::sendConnections(send);
	const NDIlib_v6 *ndi = Ndi::runtime();
	return send && ndi ? ndi->send_get_no_connections(static_cast<NDIlib_send_instance_t>(send), 0) : 0;
}

void NetSender::onVideo(void *param, video_data *frame)
{
	// libobs' video output thread: copy only (about 3 MB at 1080p), never wait for NDI.
	auto *self = static_cast<NetSender *>(param);
	const uint32_t w = self->width, h = self->height;
	{
		std::lock_guard<std::mutex> lock(self->mutex);
		uint8_t *dst = self->pending.data();
		for (uint32_t y = 0; y < h; y++)
			std::memcpy(dst + size_t(y) * w, frame->data[0] + size_t(y) * frame->linesize[0], w);
		dst += size_t(w) * h;
		for (uint32_t y = 0; y < h / 2; y++)
			std::memcpy(dst + size_t(y) * w, frame->data[1] + size_t(y) * frame->linesize[1], w);
		self->pendingTime = int64_t(frame->timestamp);
		self->framesIn++;
		self->hasPending = true; // an older one not sent yet is replaced (dropped)
	}
	self->wake.notify_one();
}

void NetSender::onAudio(void *param, size_t, audio_data *data)
{
	// libobs' audio thread: copy into a block made in advance, or drop it if NDI is far behind.
	auto *self = static_cast<NetSender *>(param);
	const uint32_t frames = std::min<uint32_t>(data->frames, SlotFrames);
	{
		std::lock_guard<std::mutex> lock(self->mutex);
		if (self->audioCount == AudioSlots) {
			self->blocksDropped++;
			return;
		}
		AudioBlock &b = self->audio[size_t((self->audioHead + self->audioCount) % AudioSlots)];
		for (uint32_t c = 0; c < self->channels; c++) {
			float *dst = b.samples.data() + size_t(c) * frames;
			if (data->data[c])
				std::memcpy(dst, data->data[c], frames * sizeof(float));
			else
				std::fill(dst, dst + frames, 0.0f);
		}
		b.frames = frames;
		b.time = int64_t(data->timestamp);
		self->audioCount++;
	}
	self->wake.notify_one();
}

void NetSender::run()
{
	const NDIlib_v6 *ndi = protocol == Protocol::Ndi ? Ndi::runtime() : nullptr;
	auto *instance = static_cast<NDIlib_send_instance_t>(send);
	for (;;) {
		bool video = false;
		int64_t videoTime = 0;
		int block = -1;
		{
			std::unique_lock<std::mutex> lock(mutex);
			wake.wait(lock, [this] { return quit || hasPending || audioCount > 0; });
			if (quit)
				return;
			if (audioCount > 0) {
				block = audioHead; // stays reserved until sent (the ring does not reuse it)
			} else if (hasPending) {
				std::swap(pending, sending);
				hasPending = false;
				videoTime = pendingTime;
				video = true;
			}
		}
		if (block >= 0) {
			const AudioBlock &b = audio[size_t(block)];
			if (protocol == Protocol::Omt) {
				Omt::sendAudioPlanar(send, b.samples.data(), int(b.frames), int(channels), int(sampleRate), b.time);
				std::lock_guard<std::mutex> lock(mutex);
				audioHead = (audioHead + 1) % AudioSlots;
				audioCount--;
				blocksSent++;
				continue;
			}
			NDIlib_audio_frame_v3_t a;
			a.sample_rate = int(sampleRate);
			a.no_channels = int(channels);
			a.no_samples = int(b.frames);
			a.timecode = NDIlib_send_timecode_synthesize;
			a.FourCC = NDIlib_FourCC_audio_type_FLTP;
			a.p_data = reinterpret_cast<uint8_t *>(const_cast<float *>(b.samples.data()));
			a.channel_stride_in_bytes = int(b.frames * sizeof(float));
			ndi->send_send_audio_v3(instance, &a);
			std::lock_guard<std::mutex> lock(mutex);
			audioHead = (audioHead + 1) % AudioSlots;
			audioCount--;
			blocksSent++;
			continue;
		}
		if (video && protocol == Protocol::Omt) {
			// OMT takes libobs' own timestamps (100 ns units): audio and video stay in step.
			Omt::sendVideoNv12(send, sending.data(), int(width), int(height), int(fpsNum), int(fpsDen), videoTime);
			std::lock_guard<std::mutex> lock(mutex);
			framesSent++;
		} else if (video) {
			NDIlib_video_frame_v2_t v;
			v.xres = int(width);
			v.yres = int(height);
			v.FourCC = NDIlib_FourCC_video_type_NV12;
			v.frame_rate_N = int(fpsNum);
			v.frame_rate_D = int(fpsDen);
			v.picture_aspect_ratio = float(width) / float(height);
			v.frame_format_type = NDIlib_frame_format_type_progressive;
			v.timecode = NDIlib_send_timecode_synthesize;
			v.p_data = sending.data();
			v.line_stride_in_bytes = int(width);
			ndi->send_send_video_v2(instance, &v); // compresses here, on this thread
			std::lock_guard<std::mutex> lock(mutex);
			framesSent++;
		}
	}
}
