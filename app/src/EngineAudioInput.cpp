// Engine: the Audio Input input ("Audio Input", docs/23), and Reset of device inputs: a microphone / sound card, the
// computer's sound (System Audio) or one program's sound (Application Audio), through OBS's own
// capture sources; channels 1 + 2 or one of them as mono, and Mute in Headphones, in the mixer.

#include "Engine.hpp"
#include "VideoCall.hpp"
#include "SrtInput.hpp"
#include "SrtLink.hpp"

#include "Ndi.hpp"
#include "Omt.hpp"
#include "RtspSource.hpp"

#include <QCoreApplication>

#include <string>

namespace {

#ifdef _WIN32
constexpr const char *DeviceSourceId = "wasapi_input_capture";
constexpr const char *SystemSourceId = "wasapi_output_capture";
constexpr const char *AppSourceId = "wasapi_process_output_capture";
#else
constexpr const char *DeviceSourceId = "pulse_input_capture";
constexpr const char *SystemSourceId = "pulse_output_capture";
constexpr const char *AppSourceId = nullptr; // no per-program capture in OBS on Linux (PipeWire later)
#endif

// The list a capture source offers for one of its properties ("device_id", "window").
QStringList listOf(const char *sourceId, const char *property, QStringList *ids)
{
	QStringList names;
	if (!sourceId)
		return names;
	OBSProperties props = Engine::sourceTypeProperties(sourceId);
	obs_property_t *list = props ? obs_properties_get(props, property) : nullptr;
	if (!list)
		return names;
	for (size_t i = 0; i < obs_property_list_item_count(list); i++) {
		const char *value = obs_property_list_item_string(list, i);
		if (!value || !*value || obs_property_list_item_disabled(list, i))
			continue;
		names << QString::fromUtf8(obs_property_list_item_name(list, i));
		ids->append(QString::fromUtf8(value));
	}
	return names;
}

} // namespace

const char *Engine::audioInputSourceId(AudioInputKind kind)
{
	switch (kind) {
	case AudioInputKind::System:
		return SystemSourceId;
	case AudioInputKind::Application:
		return AppSourceId;
	case AudioInputKind::Device:
		break;
	}
	return DeviceSourceId;
}

bool Engine::applicationAudioAvailable()
{
	return AppSourceId != nullptr;
}

QStringList Engine::audioInputDevices(QStringList *ids)
{
	return listOf(DeviceSourceId, "device_id", ids);
}

QStringList Engine::audioApplications(QStringList *ids)
{
	return listOf(AppSourceId, "window", ids);
}

Input *Engine::inputUsingAudioDevice(AudioInputKind kind, const QString &id) const
{
	if (kind == AudioInputKind::Application)
		return nullptr; // a program can be captured by window title, which changes: not compared
	const QByteArray wanted = (id.isEmpty() ? QStringLiteral("default") : id).toUtf8();
	for (const auto &owned : inputList) {
		if (owned->type != InputType::AudioInput)
			continue;
		OBSDataAutoRelease settings = obs_source_get_settings(owned->source);
		if (obs_data_get_int(settings, "obsmix_audio_kind") == int(kind) && wanted == obs_data_get_string(settings, "device_id"))
			return owned.get();
	}
	return nullptr;
}

Input *Engine::addAudioInput(AudioInputKind kind, const QString &id, const QString &name,
			     AudioEngine::ChannelMode channels, bool muteInHeadphones)
{
	if (kind == AudioInputKind::Application && !AppSourceId)
		return nullptr;
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "obsmix_audio_kind", int(kind));
	if (kind == AudioInputKind::Application) {
		obs_data_set_string(settings, "window", id.toUtf8().constData());
		obs_data_set_int(settings, "priority", 2); // the same program even if its title changes (by .exe)
	} else {
		obs_data_set_string(settings, "device_id", id.isEmpty() ? "default" : id.toUtf8().constData());
	}
	// Capture as it arrives: a microphone must not wait for the video's clock.
	obs_data_set_bool(settings, "use_device_timing", false);
	Input *in = addInput(InputType::AudioInput, name, settings);
	if (in) {
		// An audio input is heard at once (no Auto: it has no picture to go on air with).
		audioEngine->setFollow(in->source, false);
		audioEngine->setOn(in->source, true);
		audioEngine->setChannelMode(in->source, channels);
		audioEngine->setMuteInHeadphones(in->source, muteInHeadphones);
	}
	return in;
}

// ---------------------------------------------------------------------------
// Reset (right click > Reset)

bool Engine::canReset(const Input *input)
{
	if (!input)
		return false;
	switch (input->type) {
	case InputType::Camera:
	case InputType::AudioInput:
	case InputType::NDI:
	case InputType::OMT:
	case InputType::Stream:
	case InputType::Rtsp:
	case InputType::Call:
		return true;
	default:
		return false;
	}
}

void Engine::resetInput(Input *input)
{
	if (!canReset(input))
		return;
	blog(LOG_INFO, "[obsMix] reset input '%s'", input->name.toUtf8().constData());
	obs_source_t *source = input->source;
	switch (input->type) {
	case InputType::NDI:
		Ndi::reconnect(source);
		break;
	case InputType::OMT:
		Omt::reconnect(source);
		break;
	case InputType::Stream:
#ifdef OBSMIX_OWN_SRT
		SrtInput::reconnect(source); // its receive thread connects again
#else
		obs_source_media_restart(source); // the player reconnects on its thread
#endif
		break;
	case InputType::Rtsp:
		Rtsp::reconnect(source); // its receive thread connects again
		break;
	case InputType::Call:
		VideoCall::reconnect(source); // a fresh connection to the guest
		break;
	case InputType::AudioInput: {
		// The capture reopens when what it captures changes: change it for a moment and back.
		const bool app = AudioInputKind(obs_data_get_int(OBSDataAutoRelease(obs_source_get_settings(source)),
								 "obsmix_audio_kind")) == AudioInputKind::Application;
		const char *key = app ? "window" : "device_id";
		OBSDataAutoRelease settings = obs_source_get_settings(source);
		const std::string original = obs_data_get_string(settings, key);
		OBSDataAutoRelease other = obs_data_create();
		obs_data_set_string(other, key, "obsmix-reset");
		obs_source_update(source, other);
		OBSDataAutoRelease back = obs_data_create();
		obs_data_set_string(back, key, original.c_str());
		obs_source_update(source, back);
		break;
	}
	case InputType::Camera: {
#ifdef _WIN32
		// DirectShow: its own Deactivate / Activate button, pressed twice (queued on its thread).
		obs_properties_t *props = obs_source_properties(source);
		if (obs_property_t *activate = props ? obs_properties_get(props, "activate") : nullptr) {
			obs_property_button_clicked(activate, source);
			obs_property_button_clicked(activate, source);
		}
		obs_properties_destroy(props);
#else
		// V4L2 / macOS: applying its settings again opens the device again.
		OBSDataAutoRelease settings = obs_source_get_settings(source);
		obs_source_update(source, settings);
#endif
		applyCameraControlsSoon(input); // a camera plugged in again starts on its own defaults
		break;
	}
	default:
		break;
	}
	emit stateChanged();
}
