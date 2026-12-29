// Creating inputs from what the operator picked in Add Input ("Input Select"), or from files
// dropped on the window; moving an input to another number. docs/12.
#include "Engine.hpp"

#include "CameraModes.hpp"
#include "SlidesConverter.hpp"
#include "TitleSource.hpp"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace {

const QStringList ImageTypes = {"png", "jpg", "jpeg", "bmp", "gif", "tga", "webp", "tif", "tiff", "psd"};
const QStringList WebTypes = {"html", "htm"};
const QStringList TitleTypes = {"obstitle", "gtzip"}; // gtzip: temporary import bridge
const QStringList VideoTypes = {"mp4", "m4v", "mov", "mkv", "avi", "wmv", "flv", "webm", "ts", "mts", "m2ts", "mxf",
				 "mpg", "mpeg", "vob", "3gp", "ogv", "dv", "hevc", "h264"};
const QStringList AudioTypes = {"mp3", "wav", "aac", "m4a", "flac", "ogg", "opus", "wma", "aif", "aiff", "ac3"};

} // namespace

bool Engine::isMediaFile(const QString &path)
{
	const QString ext = QFileInfo(path).suffix().toLower();
	return ImageTypes.contains(ext) || WebTypes.contains(ext) || VideoTypes.contains(ext) || AudioTypes.contains(ext) ||
	       TitleTypes.contains(ext) || SlidesConverter::isPresentation(path);
}

bool Engine::isAudioFile(const QString &path)
{
	return AudioTypes.contains(QFileInfo(path).suffix().toLower());
}

// What a List takes: videos, sounds and pictures (not titles or web pages).
bool Engine::isListFile(const QString &path)
{
	const QString ext = QFileInfo(path).suffix().toLower();
	return VideoTypes.contains(ext) || AudioTypes.contains(ext) || ImageTypes.contains(ext);
}

Input *Engine::addFileInput(const QString &path, bool withAudio)
{
	const QFileInfo info(path);
	const QString ext = info.suffix().toLower();
	// Only known formats: anything else in a dropped folder is ignored.
	if (!info.isFile() || !isMediaFile(path))
		return nullptr;

	if (TitleTypes.contains(ext))
		return addTitleInput(path);
	if (SlidesConverter::isPresentation(path))
		return addSlidesInput(path); // PowerPoint (EngineSlides.cpp)
	OBSDataAutoRelease settings = obs_data_create();
	if (ImageTypes.contains(ext)) {
		obs_data_set_string(settings, "file", path.toUtf8().constData());
		return addInput(InputType::Image, info.fileName(), settings);
	}
	if (WebTypes.contains(ext)) {
		obs_data_set_bool(settings, "is_local_file", true);
		obs_data_set_string(settings, "local_file", path.toUtf8().constData());
		obs_data_set_int(settings, "width", width);
		obs_data_set_int(settings, "height", height);
		return addInput(InputType::Browser, info.fileName(), settings);
	}
	// Video and audio go to the media player; a sound file is shown as an Audio input.
	if (AudioTypes.contains(ext))
		obs_data_set_bool(settings, "obsmix_audio_file", true);
	obs_data_set_string(settings, "local_file", path.toUtf8().constData());
	obs_data_set_bool(settings, "looping", false);
	obs_data_set_bool(settings, "restart_on_activate", false);
	obs_data_set_bool(settings, "close_when_inactive", false);
	obs_data_set_bool(settings, "hw_decode", true);
	if (!withAudio)
		obs_data_set_bool(settings, "obsmix_no_audio", true); // Add Input: Audio Visible in Mixer off
	return addInput(InputType::Video, info.fileName(), settings);
}

Input *Engine::addCameraInput(const QString &name, const QString &deviceId, const QString &resolution,
			      qint64 frameInterval, const QString &audio)
{
	OBSDataAutoRelease settings = obs_data_create();
	if (audio == QLatin1String(CameraNoAudio))
		obs_data_set_bool(settings, "obsmix_no_audio", true);
#if defined(_WIN32)
	obs_data_set_string(settings, "video_device_id", deviceId.toUtf8().constData());
	// Audio from another device, or none at all (an empty device: the capture opens no sound).
	if (!audio.isEmpty()) {
		obs_data_set_bool(settings, "use_custom_audio_device", true);
		obs_data_set_string(settings, "audio_device_id", audio == QLatin1String(CameraNoAudio) ? "" : audio.toUtf8().constData());
	}
	if (!resolution.isEmpty()) {
		obs_data_set_int(settings, "res_type", 1); // custom
		obs_data_set_string(settings, "resolution", resolution.toUtf8().constData());
		obs_data_set_int(settings, "frame_interval", frameInterval);
	}
#elif defined(__APPLE__)
	Q_UNUSED(resolution);
	Q_UNUSED(frameInterval);
	obs_data_set_string(settings, "device", deviceId.toUtf8().constData());
#else
	obs_data_set_string(settings, "device_id", deviceId.toUtf8().constData());
	// The size and frame rate chosen, in the pixel format that reaches them (CameraModes.hpp).
	if (!resolution.isEmpty()) {
		const CameraModes::Choice mode = CameraModes::choose(deviceId, resolution, frameInterval);
		if (mode.valid) {
			obs_data_set_int(settings, "pixelformat", mode.pixelFormat);
			obs_data_set_int(settings, "resolution", mode.resolution);
			obs_data_set_int(settings, "framerate", mode.frameRate);
		}
	}
#endif
	return addInput(InputType::Camera, name, settings);
}

Input *Engine::addNdiInput(const QString &source, bool lowBandwidth)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "ndi_name", source.toUtf8().constData());
	obs_data_set_bool(settings, "low_bandwidth", lowBandwidth);
	// Names the input after the source: "MACHINE (Camera)" -> "Camera".
	QString name = source;
	const qsizetype open = source.indexOf(QLatin1Char('(')), close = source.lastIndexOf(QLatin1Char(')'));
	if (open >= 0 && close > open)
		name = source.mid(open + 1, close - open - 1).trimmed();
	return addInput(InputType::NDI, name.isEmpty() ? source : name, settings);
}

Input *Engine::addColourInput(const QColor &colour, const QString &title)
{
	OBSDataAutoRelease settings = obs_data_create();
	// color_source expects ABGR.
	const uint32_t abgr = (uint32_t(colour.alpha()) << 24) | (uint32_t(colour.blue()) << 16) |
			      (uint32_t(colour.green()) << 8) | uint32_t(colour.red());
	obs_data_set_int(settings, "color", abgr);
	obs_data_set_int(settings, "width", width);
	obs_data_set_int(settings, "height", height);
	const QString name = !title.isEmpty() ? title : colour.alpha() == 0 ? tr("Transparent") : tr("Colour %1").arg(colour.name().toUpper());
	return addInput(InputType::Colour, name, settings);
}

Input *Engine::addBlankInput()
{
	return addColourInput(QColor(0, 0, 0, 0), tr("Blank"));
}

Input *Engine::addOutputInput()
{
	OBSDataAutoRelease settings = obs_data_create();
	return addInput(InputType::Output, tr("Output"), settings);
}

Input *Engine::addTitleInput(const QString &path)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "file", path.toUtf8().constData());
	return addInput(InputType::Title, QFileInfo(path).completeBaseName(), settings);
}

QHash<QString, QString> Engine::titleValues(const Input *input) const
{
	if (!input || input->type != InputType::Title)
		return {};
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	return TitleSource::valuesFromJson(obs_data_get_string(settings, "values"));
}

void Engine::setTitleValue(Input *input, const QString &field, const QString &value)
{
	setTitleValues(input, {{field, value}});
}

void Engine::setTitleValues(Input *input, const QHash<QString, QString> &changes)
{
	if (!input || input->type != InputType::Title)
		return;
	QHash<QString, QString> values = titleValues(input);
	bool changed = false;
	for (auto it = changes.begin(); it != changes.end(); ++it)
		if (!values.contains(it.key()) || values.value(it.key()) != it.value()) {
			values.insert(it.key(), it.value());
			changed = true;
		}
	if (!changed)
		return;
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "values", TitleSource::valuesToJson(values).constData());
	obs_source_update(input->source, settings); // the source re-draws on its own thread
	emit stateChanged();
}

QList<QHash<QString, QString>> Engine::titlePresets(const Input *input) const
{
	QList<QHash<QString, QString>> presets;
	if (!input || input->type != InputType::Title)
		return presets;
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	const QJsonArray list = QJsonDocument::fromJson(obs_data_get_string(settings, "presets")).array();
	for (const QJsonValue &v : list)
		presets.push_back(
			TitleSource::valuesFromJson(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact).constData()));
	return presets;
}

void Engine::setTitlePresets(Input *input, const QList<QHash<QString, QString>> &presets)
{
	if (!input || input->type != InputType::Title)
		return;
	QJsonArray list;
	for (const auto &p : presets)
		list.push_back(QJsonDocument::fromJson(TitleSource::valuesToJson(p)).object());
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "presets", QJsonDocument(list).toJson(QJsonDocument::Compact).constData());
	obs_source_update(input->source, settings);
	emit stateChanged();
}

Input *Engine::addBrowserInput(const QString &url, int w, int h, bool transparent)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "url", url.toUtf8().constData());
	obs_data_set_int(settings, "width", w > 0 ? w : int(width));
	obs_data_set_int(settings, "height", h > 0 ? h : int(height));
	obs_data_set_string(settings, "css", transparent ? BrowserTransparentCss : BrowserWhiteCss);
	return addInput(InputType::Browser, url, settings);
}

void Engine::setMinimized(Input *input, bool minimized)
{
	if (!input || input->minimized == minimized)
		return;
	input->minimized = minimized;
	emit stateChanged(); // the tiles refresh; the project autosaves
}

void Engine::setAudioMinimized(Input *input, bool minimized)
{
	if (!input || input->audioMinimized == minimized)
		return;
	input->audioMinimized = minimized;
	emit stateChanged(); // the mixer refreshes; the project autosaves
}

void Engine::moveInput(Input *input, int number)
{
	const int count = int(inputList.size());
	const int to = qBound(1, number, count) - 1;
	const int from = numberOf(input) - 1;
	if (from < 0 || from == to)
		return;
	auto owned = std::move(inputList[size_t(from)]);
	inputList.erase(inputList.begin() + from);
	inputList.insert(inputList.begin() + to, std::move(owned));
	emit inputsChanged();
	emit stateChanged();
}

bool Engine::changeInputFile(Input *input, const QString &path)
{
	if (!input || (input->type != InputType::Video && input->type != InputType::Image) || !QFileInfo(path).isFile())
		return false;
	OBSDataAutoRelease old = obs_source_get_settings(input->source);
	const QString oldFile =
		QString::fromUtf8(obs_data_get_string(old, input->type == InputType::Video ? "local_file" : "file"));
	OBSDataAutoRelease settings = obs_data_create();
	if (input->type == InputType::Video) {
		obs_data_set_string(settings, "local_file", path.toUtf8().constData());
		obs_data_set_bool(settings, "start_paused", true); // cued on its first frame, like a new input
		input->markIn = input->markOut = -1;
		input->atMarkOut = false;
	} else {
		obs_data_set_string(settings, "file", path.toUtf8().constData());
	}
	obs_source_update(input->source, settings);
	// An input still named after its file follows the new file.
	if (!input->customName && input->name == QFileInfo(oldFile).fileName()) {
		input->name = QFileInfo(path).fileName();
	}
	updateCaption(input);
	emit stateChanged();
	return true;
}

void Engine::setInputColour(Input *input, const QColor &colour)
{
	if (!input || input->type != InputType::Colour)
		return;
	OBSDataAutoRelease settings = obs_data_create();
	const uint32_t abgr = (uint32_t(colour.alpha()) << 24) | (uint32_t(colour.blue()) << 16) |
			      (uint32_t(colour.green()) << 8) | uint32_t(colour.red());
	obs_data_set_int(settings, "color", abgr);
	obs_source_update(input->source, settings);
	emit stateChanged();
}

void Engine::renameInput(Input *input, const QString &name)
{
	const QString clean = name.trimmed();
	if (!input || clean.isEmpty()) {
		return;
	}
	input->customName = true;
	input->name = clean;
	updateCaption(input);
	emit stateChanged();
}
