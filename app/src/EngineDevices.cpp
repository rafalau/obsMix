// Devices that are not there (2026-11-22: "se abrir e tiver dispositivos ausentes, aparecer no
// input que está OFFLINE"): every 3 s a worker thread asks which cameras / capture cards and
// sound inputs the system has; an input whose device is missing is marked (its tile shows the
// OFFLINE picture, Placeholder.cpp), and when the device comes back the input reconnects by
// itself (like Reset), also in the middle of a production.
#include "Engine.hpp"

#include "CameraControls.hpp"
#include "DefaultAudioDevice.hpp"
#include "SystemMute.hpp"

#include <obs.h>
#include <util/platform.h>

#include <QCoreApplication>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <atomic>
#include <cstring>
#include <thread>

#if defined(__linux__)
#include <QDir>

#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace {

constexpr int CheckMs = 3000;
std::atomic<int> checksRunning{0}; // shutdown waits for them (they ask libobs)

const char *cameraSource()
{
#if defined(_WIN32)
	return "dshow_input";
#elif defined(__APPLE__)
	return "macos-avcapture";
#else
	return "v4l2_input";
#endif
}

const char *videoKey()
{
#if defined(_WIN32)
	return "video_device_id";
#elif defined(__APPLE__)
	return "device";
#else
	return "device_id";
#endif
}

// The ids (and, for cameras, the names: a device on another USB port gets another id) a source
// type lists for its device property.
void listed(const char *sourceId, const char *property, QSet<QString> *ids, QSet<QString> *names)
{
#if defined(__linux__)
	// Cameras: the same list v4l2_input shows (/dev/videoN that capture video), read straight from the
	// system. Asking the source type for it made a v4l2 source every 3 s (it fails to open a device).
	if (strcmp(sourceId, "v4l2_input") == 0) {
		const QStringList nodes = QDir(QStringLiteral("/sys/class/video4linux")).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System);
		for (const QString &node : nodes) {
			const QByteArray path = "/dev/" + node.toUtf8();
			const int fd = ::open(path.constData(), O_RDWR | O_NONBLOCK);
			if (fd < 0)
				continue;
			v4l2_capability cap{};
			if (::ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
				const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
				if (caps & V4L2_CAP_VIDEO_CAPTURE) {
					ids->insert(QString::fromUtf8(path));
					if (names)
						names->insert(QString::fromUtf8(path));
				}
			}
			::close(fd);
		}
		(void)property;
		return;
	}
#endif
	obs_properties_t *props = Engine::sourceTypeProperties(sourceId);
	obs_property_t *list = props ? obs_properties_get(props, property) : nullptr;
	for (size_t i = 0; list && i < obs_property_list_item_count(list); i++) {
		const QString id = QString::fromUtf8(obs_property_list_item_string(list, i));
		ids->insert(id);
		if (names)
			names->insert(id.section(QLatin1Char(':'), 0, 0));
	}
	obs_properties_destroy(props);
}

} // namespace

void Engine::startDeviceWatch()
{
	auto *timer = new QTimer(this);
	timer->setInterval(CheckMs);
	connect(timer, &QTimer::timeout, this, &Engine::checkDevices);
	timer->start();
	QTimer::singleShot(1500, this, &Engine::checkDevices); // soon after the project opened
}

void Engine::checkDevices()
{
	if (!started || deviceCheckBusy || inputList.empty())
		return;
	// Only when an input uses a device: nothing to ask otherwise.
	bool any = false;
	QStringList soundDevices; // their system mute is taken off (SystemMute.hpp)
	for (const auto &in : inputList) {
		any = any || in->type == InputType::Camera || in->type == InputType::AudioInput;
		if (in->type != InputType::AudioInput || in->released)
			continue;
		OBSDataAutoRelease settings = obs_source_get_settings(in->source);
		if (AudioInputKind(obs_data_get_int(settings, "obsmix_audio_kind")) == AudioInputKind::Device)
			soundDevices << QString::fromUtf8(obs_data_get_string(settings, "device_id"));
	}
	soundDevices.removeDuplicates();
	{
		QPointer<Engine> guard(this);
		SystemMute::watch(soundDevices, [guard](const QString &name) {
			QMetaObject::invokeMethod(
				qApp,
				[guard, name] {
					if (!guard)
						return;
					blog(LOG_WARNING, "[obsMix] '%s' was muted in the system: mute taken off at once",
					     name.toUtf8().constData());
					emit guard->deviceNotice(tr("%1 was muted in the system: unmuted").arg(name));
				},
				Qt::QueuedConnection);
		});
	}
	if (!any)
		return;
	deviceCheckBusy = true;
	const QByteArray cameraId = cameraSource();
	const QByteArray audioId = audioInputSourceId(AudioInputKind::Device);
	QPointer<Engine> self(this);
	checksRunning++;
	std::thread([self, cameraId, audioId, soundDevices] {
		DefaultAudioDevice::ThreadScope com; // the device lists use COM on Windows
		QSet<QString> cameras, cameraNames, sounds;
		listed(cameraId.constData(), videoKey(), &cameras, &cameraNames);
		listed(audioId.constData(), "device_id", &sounds, nullptr);
		const QStringList unmuted = SystemMute::unmute(soundDevices);
		checksRunning--;
		QMetaObject::invokeMethod(
			qApp,
			[self, cameras, cameraNames, sounds, unmuted] {
				if (!self)
					return;
				for (const QString &name : unmuted) {
					blog(LOG_WARNING, "[obsMix] '%s' was muted in the system: mute taken off", name.toUtf8().constData());
					emit self->deviceNotice(tr("%1 was muted in the system: unmuted").arg(name));
				}
				self->devicesListed(cameras, cameraNames, sounds);
			},
			Qt::QueuedConnection);
	}).detach();
}

void Engine::askDevices(QObject *context, std::function<QVariant()> work, std::function<void(const QVariant &)> done)
{
	QPointer<QObject> target(context);
	checksRunning++;
	std::thread([target, work = std::move(work), done = std::move(done)] {
		QVariant result;
		{
			DefaultAudioDevice::ThreadScope com; // the device lists use COM on Windows
			result = work();
		}
		checksRunning--;
		QMetaObject::invokeMethod(
			qApp,
			[target, done, result] {
				if (target)
					done(result);
			},
			Qt::QueuedConnection);
	}).detach();
}

void Engine::waitForDeviceCheck()
{
	for (int i = 0; i < 300 && checksRunning.load() > 0; i++)
		os_sleep_ms(10);
}

void Engine::devicesListed(const QSet<QString> &cameras, const QSet<QString> &cameraNames, const QSet<QString> &sounds)
{
	deviceCheckBusy = false;
	if (!started)
		return;
	bool changed = false;
	for (const auto &holder : inputList) {
		Input *in = holder.get();
		bool missing = false;
		if (in->released)
			continue; // let go on purpose (Change): not reopened behind the operator's back
		OBSDataAutoRelease settings = obs_source_get_settings(in->source);
		if (in->type == InputType::Camera) {
			const QString id = QString::fromUtf8(obs_data_get_string(settings, videoKey()));
			missing = !id.isEmpty() && !cameras.contains(id) && !cameraNames.contains(id.section(QLatin1Char(':'), 0, 0));
		} else if (in->type == InputType::AudioInput &&
			   AudioInputKind(obs_data_get_int(settings, "obsmix_audio_kind")) == AudioInputKind::Device) {
			const QString id = QString::fromUtf8(obs_data_get_string(settings, "device_id"));
			missing = !id.isEmpty() && id != QLatin1String("default") && !sounds.contains(id);
		} else {
			continue;
		}
		if (missing == in->deviceMissing)
			continue;
		in->deviceMissing = missing;
		changed = true;
		blog(LOG_INFO, "[obsMix] device of '%s' %s", in->name.toUtf8().constData(),
		     missing ? "is not connected: OFFLINE" : "is back: reconnecting");
		if (!missing)
			resetInput(in); // the source opens the device again
	}
	if (changed)
		emit stateChanged();
}

// --- The camera's own controls (CameraControls.hpp) ------------------------------------------------
// Kept as { "<control id>": value } in the input's settings: saved with the project, never seen by the
// capture source itself (an unknown key). Changed in place, so the capture is not restarted.

namespace {
constexpr const char *CameraControlsKey = "obsmix_camera_controls";
}

void Engine::setCameraControl(Input *input, uint32_t id, int value, std::function<void()> written)
{
	if (!input || input->type != InputType::Camera)
		return;
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	OBSDataAutoRelease saved = obs_data_get_obj(settings, CameraControlsKey);
	if (!saved)
		saved = obs_data_create();
	obs_data_set_int(saved, QByteArray::number(id).constData(), value);
	obs_data_set_obj(settings, CameraControlsKey, saved);
	CameraControls::setAsync(cameraDeviceOf(input), id, value, std::move(written));
}

void Engine::forgetCameraControls(Input *input)
{
	if (!input || input->type != InputType::Camera)
		return;
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	obs_data_erase(settings, CameraControlsKey);
}

void Engine::applyCameraControlsSoon(Input *input)
{
	if (!input || input->type != InputType::Camera || !CameraControls::supported())
		return;
	// A moment after the capture opened the device (or opened it again).
	const int id = input->id;
	QTimer::singleShot(1500, this, [this, id] {
		Input *in = findInput(id);
		if (!in)
			return;
		OBSDataAutoRelease settings = obs_source_get_settings(in->source);
		OBSDataAutoRelease saved = obs_data_get_obj(settings, CameraControlsKey);
		QList<QPair<uint32_t, int>> values;
		for (obs_data_item_t *item = saved ? obs_data_first(saved) : nullptr; item; obs_data_item_next(&item)) {
			bool ok = false;
			const uint32_t control = QByteArray(obs_data_item_get_name(item)).toUInt(&ok);
			if (ok)
				values.append({control, int(obs_data_item_get_int(item))});
		}
		if (!values.isEmpty()) {
			blog(LOG_INFO, "[obsMix] '%s': %d camera control(s) set again", in->name.toUtf8().constData(), int(values.size()));
			CameraControls::applyAsync(cameraDeviceOf(in), values);
		}
	});
}

bool Engine::openCameraDriverWindow(Input *input)
{
#ifdef _WIN32
	// DirectShow's "Configure Video": the driver's own window (queued on the capture's thread).
	if (!input || input->type != InputType::Camera)
		return false;
	obs_properties_t *props = obs_source_properties(input->source);
	obs_property_t *config = props ? obs_properties_get(props, "video_config") : nullptr;
	if (config)
		obs_property_button_clicked(config, input->source);
	obs_properties_destroy(props);
	return config != nullptr;
#else
	(void)input;
	return false;
#endif
}
