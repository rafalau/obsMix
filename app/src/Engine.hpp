#pragma once

#include <obs.hpp>

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QSize>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QVector>
#include <QPair>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariant>
#include <QStringList>

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "TransitionEffects.hpp"
#include "AudioEngine.hpp"
#include "Raffle.hpp"
#include "SrtLink.hpp"

class QImage;
class QPointF;

// Ptz: a PTZ virtual input, one saved position of a camera input (docs/26).
// Rtsp: an IP camera over RTSP (obsMix's own source, docs/28). Screen / Window: desktop capture (docs/29).
// Raffle: a number / name draw with its own screen (docs/32).
enum class InputType { Camera, Video, Image, Colour, Browser, List, NDI, Title, Photos, Stream, OMT, AudioInput, Call, Ptz, Rtsp, Screen, Window, Raffle, Slides, Output };
// Inputs that can't be cloned: a Video Call is one guest, and a capture device opened twice freezes.
inline bool canClone(InputType type)
{
	return type != InputType::Call && type != InputType::Camera;
}
// What an Audio Input captures (docs/23).
enum class AudioInputKind { Device, System, Application };

class QTimer;
class Engine;
class NetOutputs;
struct OutputRuntime;
struct CallReturns;
class DataSource;
class DataSources;
class PtzManager;

// A title field fed by a data source (Title Editor > Data Source). docs/14.
struct TitleBinding {
	// What fills the field: a data source column, the date / time now, or a countdown (docs/14).
	enum class Kind { Data, Clock, Countdown };
	Kind kind = Kind::Data;
	QString source;                          // Data: DataSource id; empty = not bound
	QString table;                           // "Table" (empty = the source's current table)
	QString column = QStringLiteral("Auto"); // "Auto": the column named like the field, else by position
	QString format = QStringLiteral("{0}");
	int row = -1;                            // -1 = the selected row
	// Clock: a date / time format ("HH:mm:ss", "dd/MM/yyyy"...). Countdown: "HH:mm:ss", "mm:ss" or
	// "ss" (hours / minutes not limited to a day / an hour when the bigger unit is missing).
	QString timeFormat = QStringLiteral("HH:mm:ss");
	QString language; // Clock: locale of month / weekday names ("pt_BR", "en_US"...); empty = the system's
	qint64 durationMs = 5 * 60 * 1000; // Countdown: from this to zero (or up to it with countUp)
	QString stopTime;                  // Countdown: to this time of day ("20:30:00") instead of a duration
	bool countUp = false;

	bool linked() const { return kind != Kind::Data || !source.isEmpty(); }
};

// The change from one List item to the next (docs/07).
enum class ListTransition { Cut, Fade, Stinger };

// One entry of a List input ("List"): a file, a display name (Edit only renames this, never
// the file), a checkbox (unchecked items are skipped) and its duration once known.
struct ListItem {
	QString path;
	QString title;
	bool enabled = true;
	qint64 durationMs = -1; // -1 = not probed yet / unknown
	qint64 markIn = -1;     // Mark In / Mark Out of this item (ms; -1 = not set)
	qint64 markOut = -1;
};

// Where and how a picture sits in its input (Input Settings > Position; docs/16): the main
// picture and each layer have one. Zoom 1 / Pan 0 = fitted to the whole output.
struct Placement {
	double zoom = 1.0;           // size; Zoom X / Zoom Y stretch it on one axis
	double zoomX = 1.0;
	double zoomY = 1.0;
	double panX = 0.0;           // centre offset in half-widths: -1 = centre on the left edge
	double panY = 0.0;           // half-heights, up is positive
	double rotate = 0.0;         // degrees, clockwise
	bool flipH = false;          // mirrored left-right
	bool flipV = false;          // upside down
	// Trapezoid, a 3D look (-1..1): X > 0 the right side taller, < 0 the left; Y > 0 the bottom
	// wider, < 0 the top.
	double perspectiveX = 0.0, perspectiveY = 0.0;
	bool crop = false;           // Cropping on: only the part X1..X2, Y1..Y2 shows
	double cropX1 = 0.0, cropY1 = 0.0, cropX2 = 1.0, cropY2 = 1.0; // fractions of the picture
	bool border = false;
	QColor borderColour = Qt::white; // its alpha is the border's opacity
	double thickness = 0.0;      // output pixels
	double radius = 0.0;         // rounded corners, output pixels
	bool borderOutside = false;  // around the picture (it keeps its size) instead of inside its edge
	bool borderTop = true, borderBottom = true, borderLeft = true, borderRight = true;

	bool isDefault() const { return toJson().isEmpty(); }
	QJsonObject toJson() const; // only what differs from the defaults
	static Placement fromJson(const QJsonObject &json);
};

// Input Settings > Colour Adjust (docs/18): applied by OBS's colour filter on the input's source.
// 0 is "no change" for every value.
struct ColourAdjust {
	double brightness = 0.0; // -1..1
	double contrast = 0.0;   // -2..2
	double gamma = 0.0;      // -1..1
	double saturation = 0.0; // -1 (grey)..5
	double hue = 0.0;        // degrees, -180..180
	// White balance per channel, -1..1: below 0 the channel is reduced, above 0 it is lifted.
	double red = 0.0, green = 0.0, blue = 0.0;

	bool isDefault() const { return toJson().isEmpty(); }
	QJsonObject toJson() const;
	static ColourAdjust fromJson(const QJsonObject &json);
};

// Input Settings > Colour Key (docs/18): Chroma Key or Luma Key with OBS's filters.
struct ColourKey {
	enum class Mode { Off, Chroma, Luma };
	Mode mode = Mode::Off;
	// Chroma: the colour taken out ("green", "blue", "magenta" or "custom" with `colour`).
	QString keyType = QStringLiteral("green");
	QColor colour = QColor(0, 255, 0);
	// obsMix's own chroma key (ChromaKey.hpp). Defaults = preset 1.
	bool keyFilter = true; // the colour-difference key (the main one)
	int threshold = 70;    // 0..100: more = more of the screen goes (and more of fine hair)
	int keyGap = 64;       // hard key: green must pass red and blue by this (0..64)
	int toleranceRed = 0, toleranceGreen = 0, toleranceBlue = 0; // hard key box round the key colour (0..255)
	int antiAlias = 0;     // 0 off, 1 low, 2 medium, 3 high
	// Auto Chroma Key Presets 1, 2, 3 (the key colour stays).
	void applyPreset(int preset);
	bool viewMatte = false; // while adjusting: the matte in black and white (not saved)
	// Luma: what is darker than lumaMin or brighter than lumaMax becomes transparent (0..1).
	double lumaMin = 0.0, lumaMinSmooth = 0.0, lumaMax = 1.0, lumaMaxSmooth = 0.0;

	bool isDefault() const { return toJson().isEmpty(); }
	QJsonObject toJson() const;
	static ColourKey fromJson(const QJsonObject &json);
	static QColor presetColour(const QString &keyType); // green / blue / magenta
};

// A video or image kept in the project only for the layers (docs/17): not an input, no sound.
struct Asset {
	int id = 0;
	QString path;
	QString name;     // the file name until the operator renames it
	int folderId = 0; // AssetFolder (0 = top level)
	bool video = false;
	bool deck = false; // made by the Wipe Deck: goes with the last input that shows it (docs/45)
	OBSSourceAutoRelease source; // media player (looping) or still image
};

// Wipe Deck: what goes with the windows.
struct WipeOptions {
	// On layer 0, under the windows: an input or an asset already in the project (nothing new opened); 0 = none.
	int backgroundInput = 0;
	int backgroundAsset = 0;
	bool captions = false; // Show Caption on every window
	bool border = false;   // black, 65 % transparent, 5 px, outside
};

// A folder of the Assets window (like a bin in an editor); folders can hold folders.
struct AssetFolder {
	int id = 0;
	QString name;
	int parentId = 0; // 0 = top level
};

// One of the 10 layers of an input (Input Settings > Layers): another input or an asset drawn on top of it.
struct Layer {
	int inputId = 0; // 0 = none
	int assetId = 0; // or an asset (inputId is then 0)
	bool enabled = true;
	Placement placement;
	OBSSourceAutoRelease proxy;      // shows the other input's picture (follows its List items)
	obs_sceneitem_t *item = nullptr; // in the owner's scene (owned by the scene)
	// Show Caption on this layer only (Input Settings > Layers): the shown input's name at the bottom
	// of the layer's picture, in the owner's scene above everything (docs/33).
	bool caption = false;
	OBSSourceAutoRelease captionSource;
	obs_sceneitem_t *captionItem = nullptr; // owned by the scene
	QString captionShown;
};

// Photos input ("Photos", docs/19): every picture of a folder, one after another, with an
// effect between them. The SlideShow window sets these; they are saved with the input.
struct PhotoSettings {
	enum class Fit { BlackBorders, Transparent, Fill }; // around a picture of another shape
	enum class Order { Name, Date, Random, Custom }; // Custom: dragged in the SlideShow window
	int seconds = 2;                    // "Transition": seconds on each photo while playing (0 = by hand only)
	QString effect = QStringLiteral("Fade"); // Engine::photoEffects()
	int effectMs = 500;                 // the effect's duration
	Fit fit = Fit::BlackBorders;        // "Add Black Borders"; obsMix adds Transparent and Fill
	Order order = Order::Name;          // Random: shuffled again each time the folder is read
	bool thumbnails = true;             // the SlideShow window shows the pictures (off: their names)
	QStringList custom;                 // Custom order: file names (photos not in it go last, by name)

	QJsonObject toJson() const;
	static PhotoSettings fromJson(const QJsonObject &json);
};

struct PhotosState {
	QString folder;
	PhotoSettings settings;
	QStringList files;  // in show order
	int index = 0;      // the photo on screen (or coming)
	QString startFile;  // file name to show first once the folder is read (a project reopening)
	bool playing = false;
	bool scanning = false;              // reading the folder (worker thread)
	OBSSourceAutoRelease shown;         // still images: the one on screen,
	OBSSourceAutoRelease next;          // the next one decoded ahead,
	OBSSourceAutoRelease coming;        // one asked for that is still decoding
	bool comingAnimated = false;
	QTimer *timer = nullptr;            // the next photo while playing
	QTimer *waitTimer = nullptr;        // checks whether `coming` is ready
	int waitedMs = 0;
	// The PowerPoint input (InputType::Slides, docs/37) is a slideshow of its deck's pages: `folder` is
	// where they were drawn (the cache), `deck` the presentation itself.
	QString deck;
	bool converting = false;
};

// One input: the real source, shown through a video-only proxy inside a private scene
// that fits it to the canvas, so every input can go to Preview, Output or an Overlay channel.
// Its audio goes only through the AudioEngine mixer.
// A trigger (Input Settings > Triggers, docs/35): when `event` happens to its input, an API
// function runs (as from a shortcut), optionally a moment later.
struct InputTrigger {
	// "OnTransitionIn" (goes to the Output), "OnTransitionOut" (leaves it), "OnCompletion" (a Video
	// reached its end; a List its last item), "OnOverlay1In" .. "OnOverlay4Out".
	QString event;
	QString function;
	QString input; // the input's key; empty = the trigger's own input; "0" = Preview, "-1" = Output
	QString value;
	int delayMs = 0;
};

struct Input {
	int id = 0;
	bool deviceMissing = false; // its camera / sound device is not connected (EngineDevices.cpp): OFFLINE
	bool released = false;      // a capture let go while Input Settings > Change picks its new mode: OFFLINE
	QString key; // stable id (a UUID, saved in the project): the control API's "key"
	QString name;
	bool customName = false;
	InputType type = InputType::Colour;
	OBSSourceAutoRelease source;
	OBSSceneAutoRelease scene;
	int category = -1;
	bool hidden = false; // Hidden Inputs tab (H1, H2...): out of the main inputs, still usable as a layer (docs/38)
	bool minimized = false; // the tile shows as a narrow strip (right-click on its title)
	bool audioMinimized = false; // its audio mixer channel shows as a narrow strip (right-click on its name)
	bool looping = false; // List: loop the whole list
	bool audioFile = false; // "Audio": a Video input playing a sound file (setting obsmix_audio_file)
	bool noAudio = false;   // picture only (a capture with Audio "None", setting obsmix_no_audio): no mixer channel
	// Input Settings > General (inputs with a transport: Video, List, Photos):
	bool autoPlay = true;     // Automatically Play with Transition (going on air plays it)
	bool autoRestart = false; // Automatically Restart with Transition (from its start / Mark In)
	bool autoPause = true;    // Automatically Pause after Transition (leaving air pauses it)

	// Video: Mark In / Mark Out (ms; -1 = not set). Playback runs from In to Out; with Loop
	// it goes back to In. A List keeps them per item (ListItem); see Engine::markIn().
	qint64 markIn = -1;
	qint64 markOut = -1;
	bool atMarkOut = false; // Out was reached and handled (until the position moves away)
	// Playback speed (right click > Show/Hide PlayBack Speed; Video and List, %). The media
	// player reopens the file for a new speed (EngineSpeed.cpp); the strip next to the tile shows it.
	int speed = 100;
	bool showSpeed = false;
	bool speedChanging = false; // a speed change is reopening the file (see Engine::setSpeed)
	std::unique_ptr<std::pair<Engine *, int>> speedContext;
	OBSSignal speedReopened; // after its context: disconnects first

	obs_source_t *proxy = nullptr; // the video-only proxy in `scene` (owned by the scene)
	obs_sceneitem_t *item = nullptr; // the proxy's item in `scene`
	Placement placement;             // Position > Main
	ColourAdjust colourAdjust;       // Colour Adjust (docs/18)
	ColourKey colourKey;             // Colour Key
	// Show Caption (Input Settings > General): the input's name in a rounded box at the bottom of
	// its picture, above everything in its scene (CaptionSource, docs/33).
	bool caption = false;
	OBSSourceAutoRelease captionSource;
	obs_sceneitem_t *captionItem = nullptr; // owned by `scene`
	QString captionShown;                   // its text now
	// Background (Input Settings > General): a colour filling the output under everything in `scene`, seen where
	// the picture does not reach (a phone held upright) or is transparent. Not valid = none.
	QColor backColour;
	OBSSourceAutoRelease backSource;
	obs_sceneitem_t *backItem = nullptr; // owned by `scene`
	QVector<InputTrigger> triggers;         // Input Settings > Triggers (InputTriggers.cpp)
	// The filters doing them, one per source that draws the input (media player, List images).
	std::array<OBSSourceAutoRelease, 3> keyFilters, adjustFilters;
	static constexpr int LayerCount = 10;
	// The engine calls the layers 1..LayerCount (0 = the main picture); the operator sees them
	// numbered 0..9 (0 at the bottom, e.g. a background; layouts use 1, 2, ...).
	static constexpr int layerNumber(int slot) { return slot - 1; }
	static constexpr int layerSlot(int number) { return number + 1; }
	// One more slot after the 10 layers: the Colour Key background, under the main picture (an
	// input or asset seen through what the key takes out). The engine treats it as layer 11.
	static constexpr int KeyBackground = LayerCount + 1;
	static constexpr int SlotCount = LayerCount + 1;
	std::array<Layer, SlotCount> layers;

	// List input ("List"): files played one after another. Video/audio items go through
	// `source` (media player); image items through `listImage`; the proxy shows whichever is current.
	std::vector<ListItem> list;
	int listIndex = 0;
	// The item whose file the player really has, and when it was given to it (os_gettime_ns ms):
	// right after a change the player still reports the previous file's time, duration and end
	// (docs/07), which must not count for the new item. -1 = a change is on its way.
	int listLoadedIndex = -1;
	QString listPreparedNext; // the video the player has open ahead (next_file): switched to with no gap
	uint64_t listPlayAt = 0;  // while switching to it: the instant it starts (system clock, ns)
	// An item that was not open ahead (Previous, a jump): opened first as the next file while the
	// current one plays on, switched to once its first picture is ready (next_file_ready) or after
	// ListOpenWaitMs - so the picture never goes empty and the new video runs from its first frame.
	int listPendingIndex = -1;
	uint64_t listPendingSince = 0; // when it was asked (os_gettime_ns), for the log
	qint64 listLoadedAtMs = 0;
	bool listAutoNext = true;    // play the next item when one ends (default: on)
	bool listAutoFirst = false;  // jump to the first item before going to Output
	// How it goes from an item to the next (EngineListTransition.cpp).
	ListTransition listTransition = ListTransition::Cut;
	int listFadeMs = 500;
	StingerSettings listStinger;
	OBSSourceAutoRelease listFader;        // shown by the proxy while a fade runs (ListFader)
	OBSSourceAutoRelease listStingerMedia; // the stinger's video, open while the List uses one
	int listWaitIndex = -1; // the item it is going to: at the stinger's cut, or once the fade kept the old picture
	bool listWaitStinger = false; // which of the two
	uint64_t listWaitSince = 0;   // when the transition started (os_gettime_ns)
	bool listFading = false, listStingerPlaying = false;
	uint64_t listFadeStart = 0;  // 0 = the new picture is still on its way
	int listFadePolls = 0;       // waiting for the old picture to be kept
	bool listShowsImage = false; // listImage is on screen, not the player
	bool listInterlaced = false; // per-list interlaced flag (stored; not used by the renderer)
	// Folder sync (EngineListSync.cpp, docs/07): a List made from a folder takes the files that arrive in it.
	QString listFolder;                // the folder it was made from (empty: files picked one by one)
	bool listSync = false;
	QSet<QString> listSyncSeen;        // the folder's file names already taken (or taken out by hand: not again)
	QHash<QString, QPair<qint64, qint64>> listSyncPending; // new files: size and time when last seen
	bool listSyncScanning = false;
	int imageSeconds = 10;       // how long an image in the list stays before the next item
	bool listPlaying = false;
	OBSSourceAutoRelease listImage;     // obsMix still-image source on screen for image items
	OBSSourceAutoRelease listImageNext; // the next image item, decoded ahead (instant switch)
	QTimer *listTimer = nullptr;
	std::unique_ptr<std::pair<Engine *, int>> listContext;
	OBSSignal mediaEnded; // declared after source: disconnects before the source goes away
	OBSSignal nextReady;  // next_file_ready (same)
	// Photos input: `source` is an OBS transition between still images of the folder.
	std::unique_ptr<PhotosState> photos;

	obs_source_t *sceneSource() const { return obs_scene_get_source(scene); }
	bool isMedia() const { return type == InputType::Video || type == InputType::List; }
	// Has a transport (play / pause, previous / next, loop) like a media input.
	bool hasTransport() const { return isMedia() || type == InputType::Photos || type == InputType::Slides; }
};

// An SRT connection (docs/20), the same fields: an input receiving one (Add Input > Stream /
// SRT) or the Output sending one (Settings > Outputs / NDI / SRT).
struct SrtSettings {
	enum class Mode { Caller, Listener, Rendezvous };
	Mode mode = Mode::Caller;
	QString host;            // Caller / Rendezvous: the other side (Listener: ignored)
	int port = 9001;
	int localPort = 0;       // Rendezvous: the port on this side when not the same (obsMix Link)
	int latencyMs = 200;     // the same on both sides; at least 4x the ping
	QString passphrase;      // empty = not encrypted
	int keyLength = 32;      // 16 / 24 / 32 bytes (128 / 192 / 256 bit)
	QString streamId;
	// Input only
	bool hardwareDecoder = true;
	// Output only
	int videoKbps = 4000;
	int audioKbps = 128;
	int audioMix = 0; // what is heard: 0 = Master, 1..7 = bus A..G (silent while that bus is off)
	bool hardwareEncoder = true;

	// srt://... as FFmpeg's and OBS's SRT take it (latency in microseconds).
	QString url() const;
	QString describe() const; // "Listener 9001", "Caller 192.168.0.5:9001"
	SrtLink::Options linkOptions() const; // for obsMix's own SRT connection (SrtLink.hpp)
	QJsonObject toJson() const;
	static SrtSettings fromJson(const QJsonObject &json);
};

// One of the 4 outputs (Settings > Outputs / NDI / SRT; docs/20, docs/21): what it shows and
// whether it goes out over NDI ("obsMix - Output N") and / or SRT. With the Master audio;
// SRT can carry a bus instead (SrtSettings::audioMix).
struct OutputSettings {
	enum class Source { Program, Preview, MultiView, Input };
	Source source = Source::Program; // Output 1 is always the Program
	int inputNumber = 1;             // Source::Input
	uint8_t overlays = 0xFF;         // Source::Program: the overlays it shows (bit 0 = overlay 1; CleanFeed)
	// The main video itself (else the output has a view of its own).
	bool mainVideo() const { return source == Source::Program && overlays == 0xFF; }
	bool ndi = false;
	bool omt = false; // Open Media Transport (docs/22): "obsMix - Output N" too
	bool srt = false;
	bool rtsp = false;     // served at rtsp://<computer>:<port>/outputN (docs/34)
	int rtspVideoKbps = 8000;
	int rtspAudioKbps = 384;
	SrtSettings srtSettings = [] {
		SrtSettings s;
		s.mode = SrtSettings::Mode::Listener;
		return s;
	}();

	QJsonObject toJson() const;
	static OutputSettings fromJson(const QJsonObject &json);
};

// The MultiView (docs/21): layout and which input goes in each tile (input numbers; 0 = empty).
struct MultiviewSettings {
	enum class Layout { Inputs8, Inputs18, PreviewProgram, ProgramOnly }; // = Multiview::Layout
	Layout layout = Layout::Inputs8;
	QList<int> tiles; // tile i shows input tiles[i]; tiles not listed show input i + 1

	int inputFor(int tile) const { return tile < tiles.size() ? tiles[tile] : tile + 1; }
	QJsonObject toJson() const;
	static MultiviewSettings fromJson(const QJsonObject &json);
};

// Settings > Outputs / NDI / SRT: the 4 outputs, what the Fullscreen window shows, the MultiView.
struct NetOutputSettings {
	static constexpr int Count = 4;
	std::array<OutputSettings, Count> outputs = [] {
		std::array<OutputSettings, Count> o;
		for (int i = 0; i < Count; i++)
			o[size_t(i)].srtSettings.port = 9001 + i;
		o[1].source = OutputSettings::Source::Preview;
		o[2].source = OutputSettings::Source::MultiView;
		o[3].source = OutputSettings::Source::Input;
		return o;
	}();
	// What each Fullscreen shows (the arrow next to Fullscreen > Display 1 / Display 2).
	static constexpr int FullscreenCount = 2;
	std::array<OutputSettings::Source, FullscreenCount> fullscreen = {OutputSettings::Source::Program,
									  OutputSettings::Source::MultiView};
	std::array<int, FullscreenCount> fullscreenInput = {1, 1}; // Source::Input
	std::array<uint8_t, FullscreenCount> fullscreenOverlays = {0xFF, 0xFF}; // Source::Program, as OutputSettings::overlays
	MultiviewSettings multiview;
	int rtspPort = 8554; // the RTSP server of the outputs (docs/34)
};

struct TransitionSlot {
	QString typeId;
	QString label;
	int durationMs = 500;
	OBSSourceAutoRelease transition;
	StingerSettings stinger;    // Stinger: its video and switch point
	qint64 stingerLengthMs = -1; // the video's length (read in a worker), -1 while unknown
};

// Settings behind the ⚙ next to Record and Stream (saved between sessions).
struct RecordingSettings {
	QString folder;               // empty = the system Videos folder
	QString format = "mp4";       // mp4, mkv or mov (container chosen by extension)
	int videoKbps = 12000;
	int audioKbps = 192;
	int output = 1;               // which of the 4 outputs is recorded (1 = the Program)
};

// A clip recording (EngineClip.cpp, docs/47): beside the main recording, its own file and quality.
struct ClipSettings {
	int output = 1;    // which of the 4 outputs (1 = the Program)
	int width = 0;     // 0: the output's size; else scaled (on the GPU with a hardware encoder)
	int height = 0;
	int videoKbps = 8000;
	int audioKbps = 160;
};

// External (bottom bar, docs/29): where the Output goes out of the computer.
struct ExternalSettings {
	bool virtualCam = true;  // the virtual camera (Zoom, Teams, browsers...)
	QString deckLinkDevice;  // a Blackmagic DeckLink card (its device hash); empty = none
	qint64 deckLinkMode = -1; // the card's video mode (same frame rate as obsMix)
	int deckLinkKeyer = 0;   // 0 = off, 1 = internal, 2 = external (fill + key)
};

// One streaming channel (3 of them: Stream > ⚙). Each sends one of the 4 outputs, at its own size.
struct StreamSettings {
	static constexpr int Count = 3;
	bool enabled = true; // the Stream button starts it (the arrow menu starts / stops each one)
	QString name;        // "YouTube", "Instagram"... (empty: "Stream N")
	QString server;
	QString key;
	int videoKbps = 6000;
	int audioKbps = 160;
	int output = 1;            // which of the 4 outputs it sends (1 = Program)
	int width = 0, height = 0; // 0: the output's own size

	// Filled in properly: a full rtmp:// or rtmps:// URL and a stream key.
	bool configured() const
	{
		const QString url = server.trimmed();
		const bool rtmp = url.startsWith(QLatin1String("rtmp://"), Qt::CaseInsensitive) ||
				  url.startsWith(QLatin1String("rtmps://"), Qt::CaseInsensitive);
		return rtmp && url.size() > url.indexOf(QLatin1String("://")) + 4 && !key.trimmed().isEmpty();
	}
};


class Engine : public QObject {
	Q_OBJECT

public:
	static constexpr int OverlayCount = 8;
	static constexpr int TransitionSlotCount = 4;

	explicit Engine(QObject *parent = nullptr);
	~Engine() override;

	// Startup progress for the splash: percent 0-100 and what is happening.
	using Progress = std::function<void(int percent, const QString &status)>;
	bool start(QString *error, const Progress &progress = {});
	// Fed every libobs log line; follows plugin loading for the startup progress.
	static void observeLog(const char *message);
	void shutdown();

	uint32_t baseWidth() const { return width; }
	uint32_t baseHeight() const { return height; }
	uint32_t frameRateNum() const { return fpsNum; }
	uint32_t frameRateDen() const { return fpsDen; }
	// Settings > Output Size / Master Frame Rate: what Program, recording and streaming use.
	// Applied live (the video pipeline restarts for a moment) and remembered for the next start;
	// refused while recording or streaming. EngineOutputs.cpp.
	// `remember` = save for the next start (the selftest changes it only for the run).
	bool setVideoFormat(uint32_t width, uint32_t height, uint32_t fpsNum, uint32_t fpsDen, QString *error,
			    bool remember = true);
	QString formatLabel() const;
	QString gpuName() const { return gpu; }
	AudioEngine *audio() const { return audioEngine.get(); }
	DataSources *dataSources() const { return sources; }
	// Title fields bound to data sources (saved in the title's settings). EngineData.cpp.
	QHash<QString, TitleBinding> titleBindings(const Input *input) const;
	void setTitleBinding(Input *input, const QString &field, const TitleBinding &binding); // no source = unbind
	QString bindingValue(const Input *input, const QString &field, const TitleBinding &binding) const;
	// Countdown fields (EngineTitleTime.cpp): run, pause, back to the start. Not saved (a project
	// reopens with its countdowns stopped at the start).
	void countdownStart(Input *input, const QString &field);
	void countdownPause(Input *input, const QString &field);
	void countdownReset(Input *input, const QString &field);
	bool countdownRunning(const Input *input, const QString &field) const;

	// Inputs
	Input *addInput(InputType type, const QString &name, obs_data_t *settings);
	void removeInput(Input *input);
	void removeAllInputs(); // Preset → New / Open
	const std::vector<std::unique_ptr<Input>> &inputs() const { return inputList; }
	int numberOf(const Input *input) const; // its place in the whole list (1..): saved references use it
	// What the operator sees (docs/38): the main inputs are numbered 1.. without the hidden ones, which are
	// H1, H2... in their own tab. numberText: "5" / "H2"; shownNumberOf: 0 for a hidden input.
	QString numberText(const Input *input) const;
	int shownNumberOf(const Input *input) const;
	Input *inputByNumberText(const QString &text) const; // "5" (a main input) or "H2"; nullptr if none
	void setHidden(Input *input, bool hidden);
	int hiddenCount() const;
	Input *findInput(int id) const; // nullptr once that input was removed
	bool isOnAir(const Input *input) const; // Output, an overlay, or a layer of one of them
	PtzManager *ptz() const { return ptzManager; } // PTZ cameras (docs/26)
	QStringList cameraDevices(QStringList *ids) const;
	// The sound devices a capture input can take its audio from (Add Input > Camera > Audio).
	QStringList cameraAudioDevices(QStringList *ids) const;
	// Asks the device drivers (lists, a device's modes) on a thread of its own: a capture card can take
	// seconds to answer and must never freeze the window. `done` runs on the UI thread, while `context` lives.
	void askDevices(QObject *context, std::function<QVariant()> work, std::function<void(const QVariant &)> done);
	// The input that already has this camera / capture card open (opened twice, a device freezes),
	// or this audio device / System Audio (twice, its sound would be mixed twice). Null: free.
	Input *inputUsingCamera(const QString &deviceId) const;
	QString cameraDeviceOf(const Input *input) const; // a Camera input's device id
	// The camera's own controls (CameraControls.hpp; EngineDevices.cpp): kept in the input's settings
	// (so in the project) and written to the device on a worker thread; written again when the input
	// opens and when the camera comes back. Windows: the driver's own settings window instead.
	void setCameraControl(Input *input, uint32_t id, int value, std::function<void()> written = {});
	void forgetCameraControls(Input *input); // "Defaults": nothing of the operator's kept
	void applyCameraControlsSoon(Input *input);
	bool openCameraDriverWindow(Input *input); // Windows (DirectShow "video_config"); false elsewhere
	// Lets a capture's device go (OFFLINE) or opens it again, on the capture's own thread: Change can then
	// read the device's resolutions and open it in the new mode.
	void releaseDevice(Input *input, bool release);
	Input *inputUsingAudioDevice(AudioInputKind kind, const QString &id) const;
	// What a camera offers (Add Input → Camera). Empty when the platform does not list them.
	QStringList cameraResolutions(const QString &deviceId) const;
	QList<QPair<QString, qint64>> cameraFrameRates(const QString &deviceId, const QString &resolution) const;

	// Add Input (docs/12). Each returns nullptr if the input could not be created.
	static bool isMediaFile(const QString &path); // a file addFileInput takes (by extension)
	static bool isAudioFile(const QString &path); // a sound file (an Audio input)
	static bool isListFile(const QString &path);  // what a List takes: video, sound, picture
	Input *addFileInput(const QString &path, bool withAudio = true); // video/audio, image or local web page; false: no mixer channel
	// Empty resolution = the device's own default; frameInterval in 100 ns units, 0 = best.
	// Audio: CameraOwnAudio (the device's own), CameraNoAudio (picture only: no mixer channel), or
	// a sound device id from cameraAudioDevices().
	static constexpr const char *CameraOwnAudio = "";
	static constexpr const char *CameraNoAudio = "-";
	Input *addCameraInput(const QString &name, const QString &deviceId, const QString &resolution = {},
			      qint64 frameInterval = 0, const QString &audio = QString());
	Input *addNdiInput(const QString &source, bool lowBandwidth);
	Input *addOmtInput(const QString &source); // "MACHINE (Source)", from Omt::sources() (docs/22)
	// Video Call (VideoCall.cpp, docs/25): a new room on the call server `server` (http(s)://...).
	// `access`: the call server's access key (its ACCESS_KEY; empty for a server without one).
	Input *addCallInput(const QString &server, const QString &name, const QString &access = QString());
	// Video Call settings (EngineCall.cpp): read / write one (the call reacts; the return feed is
	// updated at once). Names: see VideoCall.hpp.
	static int callSetting(const Input *input, const char *name);
	void setCallSetting(Input *input, const char *name, int value);
	void setCallFlag(Input *input, const char *name, bool value);
	void setCallText(Input *input, const char *name, const QString &value);
	void syncCallReturns(); // the return feeds follow the calls (also on a timer)
	void keepGuestChanges(); // what the guest changed on their page -> the input's settings
	// Audio Input (EngineAudioInput.cpp, docs/23): a device by its id ("default" = the system's),
	// the computer's sound (System), or a program's sound (Application: id from audioApplications()).
	static QStringList audioInputDevices(QStringList *ids);
	static QStringList audioApplications(QStringList *ids);
	static bool applicationAudioAvailable(); // per-program capture exists on this system
	static const char *audioInputSourceId(AudioInputKind kind);
	// IP camera over RTSP with low delay (RtspSource, docs/28): host, port, path ("/stream1"),
	// user / password, protocol ("tcp" | "udp" | "auto"), decoder ("auto" | "d3d11va" | "dxva2" | "vaapi" | "cpu"),
	// sound (the camera's audio in the mixer).
	struct RtspCamera {
		QString host, path = QStringLiteral("/1"), user, password, protocol = QStringLiteral("tcp"),
			      decoder = QStringLiteral("auto");
		int port = 554;
		bool lowLatency = true, freezeOnDrop = true, sound = true;
	};
	static constexpr const char *RtspSourceId = "obsmix_rtsp"; // Rtsp::SourceId
	static constexpr const char *PortalSourceId = "pipewire-screen-capture-source"; // OBS's linux-pipewire
	Input *addRtspInput(const RtspCamera &camera, const QString &name);
	// Desktop capture (docs/29): a whole screen (`id` = OBS's monitor id) or one window (`id` =
	// OBS's "title:class:exe"); `sound`: the window's own sound (Windows 10 2004 and later).
	static const char *desktopSourceId(bool window);
	// Linux on a Wayland session: X11 capture only sees XWayland windows, so screens and windows are
	// captured over PipeWire, chosen in the system's own window (the portal) when the input is added.
	static bool desktopPortal();
	// A source type's properties (caller destroys them). Linux's v4l2 / X11 capture sources only
	// fill their lists from a live instance, so a temporary one is made for them.
	static obs_properties_t *sourceTypeProperties(const char *sourceId);
	// The screens or windows OBS can capture: (id, name), as its own capture source lists them.
	static QList<QPair<QString, QString>> desktopTargets(bool window);
	Input *addDesktopInput(bool window, const QString &id, const QString &name, bool cursor, bool sound);
	Input *addAudioInput(AudioInputKind kind, const QString &id, const QString &name,
			     AudioEngine::ChannelMode channels, bool muteInHeadphones);
	// "Reset" (right click on the input): a camera, audio device, NDI / OMT or stream input
	// opens its device / connection again, e.g. after a USB cable came out. The input stays as it
	// is (filters, mixer, layers). Each reopening runs in the plugin's own thread.
	static bool canReset(const Input *input);
	void resetInput(Input *input);
	Input *addColourInput(const QColor &colour, const QString &name = {}); // alpha 0 = transparent
	// Stream / SRT (EngineNetwork.cpp, docs/20): an SRT stream received by FFmpeg (hardware decoding
	// when asked). Connecting, waiting for a caller and reconnecting happen on the player's thread.
	static bool streamReceiving(const Input *input); // an SRT input connected, picture / sound arriving
	Input *addSrtInput(const SrtSettings &settings, const QString &name = {});
	// obsMix Link (EngineLink.cpp, docs/42): one obsMix receives an Output of another (with the Master or a
	// bus) over SRT, latency 800 ms. The sender opens a listener per Output + sound asked for (/api/link);
	// the receiver's input is an SRT caller that keeps asking (Link.cpp), so the feed lives while it is used.
	struct LinkTarget {
		QString id, name, host; // the other obsMix: its id, name, address (ZeroTier / local network)
		int api = 8088;         // its HTTP API port
		int output = 1;         // 1-4
		int audio = 0;          // 0 Master, 1-7 bus A-G
		int kbps = 4000;
	};
	// SRT Rendezvous ports of an Output + sound: the sender's side and the receiver's (two blocks, so both
	// directions between two obsMix, and the selftest on one machine, never share a port).
	static int linkSenderPort(int output, int audio);
	static int linkReceiverPort(int output, int audio) { return linkSenderPort(output, audio) + 40; }
	static constexpr int LinkLatencyMs = 800;
	// Another obsMix (`receiver` id, at `host`) asks for an Output + sound: starts or keeps the feed (Link.cpp).
	void linkFeed(const QString &receiver, const QString &host, int output, int audio, int kbps);
	QByteArray linkInfo() const;                         // /api/link/info and the announcement: who this obsMix is
	bool linkFeedsWaiting() const { return !linkWants.empty(); } // another obsMix asked for a feed
	Input *addLinkInput(const LinkTarget &target);
	static QString linkInputName(const QString &from, int output, int audio); // "<obsMix> - Output N[ - Bus X]"
	static SrtSettings linkInputSrt(const QString &host, int output, int audio); // the receiving input's SRT
	// Blank: a transparent input named "Blank", a canvas to build on with its Layers (docs/16).
	Input *addBlankInput();
	Input *addOutputInput(); // the Program as an input (docs/39)
	static constexpr const char *BrowserWhiteCss = "body { background-color: #FFFFFF; margin: 0px auto; }";
	static constexpr const char *BrowserTransparentCss = "body { background-color: rgba(0, 0, 0, 0); margin: 0px auto; }";
	Input *addBrowserInput(const QString &url, int width, int height, bool transparent = false);
	// Title (GT .gtzip): the fields' values live in the source's "values" setting (docs/14).
	Input *addTitleInput(const QString &path);
	QHash<QString, QString> titleValues(const Input *input) const;
	void setTitleValue(Input *input, const QString &field, const QString &value);
	void setTitleValues(Input *input, const QHash<QString, QString> &values); // several at once (a preset)
	// Title Editor presets: each one is the values of all fields (saved with the input).
	QList<QHash<QString, QString>> titlePresets(const Input *input) const;
	void setTitlePresets(Input *input, const QList<QHash<QString, QString>> &presets);
	// Input Settings > Position and Layers (EngineLayers.cpp, docs/16). layer 0 = the main
	// picture, 1..10 = the layers.
	Placement placement(const Input *input, int layer) const;
	void setPlacement(Input *input, int layer, const Placement &placement);
	// Another input on layer 1..10 (nullptr = none). False if it would show the input inside itself.
	bool setLayerInput(Input *input, int layer, Input *source);
	void setLayerEnabled(Input *input, int layer, bool enabled);
	Input *layerInput(const Input *input, int layer) const;
	// An asset on layer 1..10 (nullptr = none); it replaces an input on that layer.
	bool setLayerAsset(Input *input, int layer, Asset *asset);
	Asset *layerAsset(const Input *input, int layer) const;
	QString layerSourceName(const Input *input, int layer) const; // the input's or asset's name

	// Assets (EngineAssets.cpp, docs/17): videos and images only for layers.
	static bool isAssetFile(const QString &path);
	Asset *addAsset(const QString &path, int folderId = 0); // nullptr if not a video/image
	void removeAsset(Asset *asset);       // also takes it off the layers
	// Reads the asset's file again (an image / video updated on disk), or takes another file
	// (`path`): the asset stays the same, so every layer showing it keeps its settings.
	bool reloadAsset(Asset *asset, const QString &path = QString());
	void removeAllAssets();
	void renameAsset(Asset *asset, const QString &name);
	void moveAsset(Asset *asset, int folderId);
	const std::vector<std::unique_ptr<Asset>> &assets() const { return assetList; }
	Asset *findAsset(int id) const;
	// Folders. Removing one removes everything inside it.
	AssetFolder *addAssetFolder(const QString &name, int parentId = 0);
	void renameAssetFolder(AssetFolder *folder, const QString &name);
	bool moveAssetFolder(AssetFolder *folder, int parentId); // false if into itself / its own subfolder
	void removeAssetFolder(AssetFolder *folder);
	const std::vector<std::unique_ptr<AssetFolder>> &assetFolders() const { return folderList; }
	AssetFolder *findAssetFolder(int id) const;
	// What a folder holds, sorted by name (numbers in names sort as numbers).
	std::vector<AssetFolder *> assetSubfolders(int folderId) const;
	std::vector<Asset *> assetsIn(int folderId) const;
	std::vector<Asset *> assetsInOrder() const; // the whole tree, folder by folder
	QString assetLabel(const Asset *asset) const; // "Folder / Sub / name"
	// Many changes at once (importing a folder): one assetsChanged at the end.
	void beginAssetBatch() { assetBatch++; }
	void endAssetBatch();
	int assetNumber(const Asset *asset) const; // 1-based position (saved in the layers)
	QStringList assetUsers(const Asset *asset) const; // names of the inputs that show it
	bool isAssetOnAir(const Asset *asset) const;

	// Wipe Deck (EngineWipe.cpp, docs/45): videos of the project's Lists picked to make wipes with. addWipe makes a
	// new input showing 2 to 8 of them at once, each on a layer in its window of the layout, in a loop.
	static constexpr int WipeMin = 2, WipeMax = 8;
	static bool isVideoFile(const QString &path);
	Input *addWipe(const QStringList &paths, const std::vector<Placement> &windows, const WipeOptions &options = {});
	bool isWipe(const Input *input) const;       // made by the Wipe Deck (a Colour input showing deck videos)
	QStringList wipeVideos(const Input *wipe) const; // its windows' videos, in order
	WipeOptions wipeOptions(const Input *wipe) const;
	// Edit Wipe: other videos (2 to 8) in the same input. `windows` null keeps each window where it is (same number).
	bool updateWipe(Input *wipe, const QStringList &paths, const std::vector<Placement> *windows, const WipeOptions &options);
	// Moves an input to another number (1 = first).
	void moveInput(Input *input, int number);
	// "Clone": a new input with the same source and settings, right after this one.
	Input *cloneInput(Input *input);
	// "Change" (Input Settings > General): `created` (just made with Add Input) takes the old
	// input's place - its number, position, layers, colour adjust / key, category, audio settings -
	// and whatever showed the old one (Output, Preview, overlays, other inputs' layers) shows the new
	// one. The old input is removed. Returns the new input.
	Input *replaceInput(Input *old, Input *created);
	// Input Settings: a Video/Image input opens another file ("Change"); marks are cleared.
	bool changeInputFile(Input *input, const QString &path);
	void setInputColour(Input *input, const QColor &colour); // Colour input
	void renameInput(Input *input, const QString &name);
	void setBackColour(Input *input, const QColor &colour); // the colour under its picture; QColor() = none
	void setCaption(Input *input, bool on); // Show Caption (the input's name at the bottom)
	void setTriggers(Input *input, const QVector<InputTrigger> &triggers); // saved with the project
	void updateCaption(Input *input);       // the caption follows the input's name (a List: its video)
	QString captionText(const Input *input) const;
	void setLayerCaption(Input *input, int layer, bool on); // Show Caption on that layer only
	void applyLayerCaption(Input *input, int layer);        // its text, place and visibility
	void setLooping(Input *input, bool loop);
	void setMinimized(Input *input, bool minimized); // only the tile; saved in the project
	void setAudioMinimized(Input *input, bool minimized); // only its audio mixer channel; saved in the project
	// Input Settings > Colour Adjust / Colour Key (EngineColour.cpp, docs/18).
	void setColourAdjust(Input *input, const ColourAdjust &adjust);
	void setColourKey(Input *input, const ColourKey &key);
	// Auto White Balance: the adjustment that makes the input's current picture neutral on average
	// (grey world), keeping the other values. False if no picture could be read.
	bool autoWhiteBalance(Input *input, ColourAdjust *adjust);
	// The colour at a point of the input's picture (fractions of the output), before the key: the
	// sample for Chroma Key. Averaged over a few pixels. False if no picture could be read.
	bool sampleColour(Input *input, const QPointF &at, QColor *colour);
	// The input's picture now, without its key, at the output size (the eyedropper's frame).
	QImage pictureWithoutKey(Input *input);
	// Colour Key page: an input or asset under the keyed picture (layer slot KeyBackground).
	void setKeyBackground(Input *input, Input *source, Asset *asset); // both null = none
	// The input's picture now, small (for Auto White Balance and the checks). Graphics thread work,
	// a few milliseconds: only on a button press, never every frame.
	QImage snapshot(obs_source_t *source, uint32_t width, uint32_t height) const;
	void togglePlay(Input *input);
	void restart(Input *input);
	bool isPlaying(Input *input) const;
	// A List's timed switch is used now: libobs's audio buffering is small (EngineMedia.cpp).
	bool timedStartsOk() const;
	// Seek bar: pressing it fades the audio out (a click then just seeks while playing); dragging
	// pauses the media until release; release plays on and fades back in once the audio is steady.
	bool beginScrub(Input *input); // true if it was playing
	void scrubDragging(Input *input);
	void endScrub(Input *input, bool resume);
	// A seek from the seek bar: waits until beginScrub's fade is in the mix (the player can drop the
	// old audio within a few ms of a seek, which cut it with no fade: a click).
	void scrubSeek(Input *input, qint64 ms);

	// Mark In / Mark Out of a Video input or of the current List item: set at a position, or -1
	// to clear.
	static bool supportsMarks(const Input *input);
	static qint64 markIn(const Input *input);
	static qint64 markOut(const Input *input);
	// Where playback stops or loops by itself (ms), or -1: Mark Out; the clip's end for a looping
	// Video with marks; and, when nothing plays after it (Video without Loop, the last item of a
	// List), EndGuardMs before the real end: the player clears the picture when a file ends, and
	// the input must stay paused on its last frame instead.
	qint64 stopPoint(const Input *input) const;
	static constexpr qint64 EndGuardMs = 150;
	void setMarkIn(Input *input, qint64 ms);
	void setMarkOut(Input *input, qint64 ms);
	// Playback speed of a Video / List (EngineSpeed.cpp): MinSpeed..MaxSpeed %, live, at the same
	// position and play / pause state; audio faded around the change.
	static bool supportsSpeed(const Input *input) { return input && input->isMedia(); }
	static constexpr int MinSpeed = 1, MaxSpeed = 400;
	void setSpeed(Input *input, int percent);
	void setShowSpeed(Input *input, bool show); // the speed strip next to the tile
	void toggleMute(Input *input);
	bool isMuted(Input *input) const;

	// List inputs
	Input *addListInput(const QString &name, const QStringList &files, bool withAudio = true); // false: no mixer channel
	// Replaces the items (Add, Remove, Edit, Shuffle, checkboxes, ▲▼); keeps the current item if
	// it is still there and enabled.
	void setListItems(Input *input, std::vector<ListItem> items);
	void addListFiles(Input *input, const QStringList &files);
	void setListAutoNext(Input *input, bool on);
	void setListAutoFirst(Input *input, bool on);
	void setListImageSeconds(Input *input, int seconds); // how long an image item stays (default 10)
	void setListInterlaced(Input *input, bool on);
	// Folder sync: on, a new file in the folder goes to the end of the List once it is whole (copied), and a file
	// deleted from it leaves the List (not the one on screen). Read every few seconds on a worker thread.
	void setListFolder(Input *input, const QString &folder, bool sync = true);
	void setListSync(Input *input, bool on);
	void scanListFolderNow(Input *input); // without waiting for the next round (tests)
	void listGoTo(Input *input, int index, bool play); // with the List's transition when it plays
	void setListTransition(Input *input, ListTransition transition, int fadeMs, const StingerSettings &stinger);
	void listNext(Input *input);
	void listPrevious(Input *input);
	// The whole list (enabled items): time played up to now and total, both in ms. False while a
	// duration is still unknown (being probed) or the current item is not enabled.
	bool listTimes(const Input *input, qint64 *elapsed, qint64 *total) const;
	static QStringList readM3u(const QString &path);
	static bool writeM3u(const QString &path, const std::vector<ListItem> &items);
	// Name shown in headers and tiles; a List also shows its current item.
	QString inputLabel(const Input *input) const;
	static bool isImageFile(const QString &path);
	static bool listOnImage(const Input *input);

	// Raffle inputs (EngineRaffle.cpp, docs/32): the set-up lives in the source's settings.
	Input *addRaffleInput(RaffleSettings::Mode mode);
	RaffleSettings raffle(const Input *input) const;
	void setRaffle(Input *input, const RaffleSettings &settings); // screen, autosave, raffleChanged
	// Draws now (the shuffle on screen, 5 s). False with `problem` when it cannot (nothing left, a
	// draw still running).
	bool raffleDraw(Input *input, QString *problem = nullptr);
	void raffleReset(Input *input); // history cleared, the screen back to "--", a running draw stops
	bool raffleDrawing(const Input *input) const;

	// Photos inputs (EnginePhotos.cpp, docs/19). The folder is read on a worker thread; until then
	// (or if it is missing / empty) the input shows nothing.
	Input *addPhotosInput(const QString &folder, const PhotoSettings &settings = {});
	// PowerPoint (docs/37): a presentation (.pptx, .odp, PDF...) shown slide by slide, by hand (no
	// timer), starting on the first; its pages are drawn on a worker thread (EngineSlides.cpp).
	Input *addSlidesInput(const QString &deck, const PhotoSettings &settings = slideDefaults());
	static PhotoSettings slideDefaults();
	void setPhotoSettings(Input *input, const PhotoSettings &settings);
	void photosGoTo(Input *input, int index); // with the effect
	void photosNext(Input *input);            // wraps to the first only with Loop
	void photosPrevious(Input *input);
	void refreshPhotos(Input *input);         // reads the folder again ("Refresh Photos")
	// A new order dragged by the operator (the same files): the order becomes Custom, the photo on
	// screen stays.
	void setPhotoOrder(Input *input, const QStringList &files);
	static QStringList photoEffects();        // names for PhotoSettings::effect
	static QString photoEffectLabel(const QString &effect);

	// Switching
	Input *preview() const { return previewInput; }
	Input *program() const { return programInput; }
	void setPreview(Input *input);
	void cut();
	void transition(int slot);
	void quickPlay(Input *input);
	void cutDirect(Input *input);
	void setTBar(float t);
	bool tbarActive() const { return tbarRunning; }

	const TransitionSlot &slot(int i) const { return transitionSlots[i]; }
	void setSlotType(int i, const QString &effectName); // TransitionEffects name (old projects: libobs id)
	void setSlotDuration(int i, int durationMs);
	void setStingerBank(int number, const StingerSettings &settings);
	StingerSettings resolvedStingerSettings(const StingerSettings &settings) const;
	void refreshStingerData();
	const StingerSettings &stingerBank(int number) const { return stingerBanks[size_t(number)]; }
	void setSlotStinger(int i, const StingerSettings &stinger); // and makes the slot a Stinger
	void removeSlotStinger(int i); // forgets its video; a Stinger button goes back to Fade
	// How long the slot's transition runs: its duration, or a stinger's whole video.
	int slotRunMs(int i) const;
	// API Fade / Zoom / CubeZoom...: that effect now, with Duration (ms; <= 0: the slot's or 1 s).
	void transitionEffect(const QString &effectName, int durationMs);
	void pauseAll();

	// Overlays (channels 1..8) and fade to black (channel 9)
	void toggleOverlay(int index, Input *input);
	// Takes overlay N's input out: with the overlay's transition (a title's TransitionOut first), or
	// at once (instant: OverlayInputXOff). Nothing on it: nothing happens.
	void overlayOut(int index, bool instant = false);
	void toggleOverlayLast(int index);
	Input *overlay(int index) const { return overlayInputs[index]; }
	void toggleFTB();
	bool ftbActive() const { return ftbOn; }
	// Fullscreen output windows (the main window owns them): their state for the API, and the API's
	// Fullscreen / FullscreenOn / FullscreenOff asking the main window (on = -1 toggles).
	bool fullscreenShown() const { return fullscreenIsOn; }
	void setFullscreenShown(bool on) { fullscreenIsOn = on; }

	// Outputs
	bool startRecording(QString *error);
	void stopRecording();
	bool recording() const;
	// Clips (EngineClip.cpp): one at a time, independent of the recording above. path: .mp4 / .mkv / .mov.
	bool startClip(const QString &path, const ClipSettings &settings, QString *error);
	// Stops it; done(path) once the file is closed (on this thread). path empty: nothing was recording.
	void stopClip(std::function<void(const QString &path)> done);
	bool clipRecording() const;
	bool startCleanClip(const QString &path, const ClipSettings &settings, QString *error);
	void stopCleanClip(std::function<void(const QString &path)> done);
	bool cleanClipRecording() const;
	// External (EngineExternal.cpp): virtual camera and / or Blackmagic DeckLink.
	static bool virtualCamAvailable();
	static bool deckLinkAvailable();
	static bool installVirtualCam(QString *error); // asks Windows for administrator rights; restart after
	static std::vector<std::pair<QString, QString>> deckLinkDevices();           // hash, name
	static std::vector<std::pair<qint64, QString>> deckLinkModes(const QString &device); // id, name
	ExternalSettings externalSettings() const;
	void setExternalSettings(const ExternalSettings &settings);
	bool startExternal(QString *error);
	void stopExternal();
	bool externalActive() const;
	QString outputLabel(int output) const; // "Output 4 (Input 3 Name)": what it shows now
	const RecordingSettings &recordingSettings() const { return recordConfig; }
	void setRecordingSettings(const RecordingSettings &settings);
	const StreamSettings &streamSettings(int channel) const { return streamConfigs[size_t(channel)]; }
	void setStreamSettings(int channel, const StreamSettings &settings);
	// The Stream button: starts every enabled, configured channel / stops all.
	bool startStreaming(QString *error);
	void stopStreaming();
	bool streaming() const; // any channel
	bool startStream(int channel, QString *error);
	void stopStream(int channel);
	bool streaming(int channel) const;
	// How each stream's connection is doing (EngineStreamHealth.cpp, docs/21): live, reconnecting
	// after a drop, or stopped by an error (stays Failed until it is started again), and why.
	enum class StreamHealth { Off, Live, Reconnecting, Failed };
	StreamHealth streamHealth(int channel) const;
	QString streamProblem(int channel) const;
	bool streamTrouble() const;      // any channel reconnecting or failed
	bool streamReconnecting() const; // any channel reconnecting
	void clearStreamFailures();      // the operator saw them (the button stops being orange)
	const QStringList &streamLog() const { return streamLogLines; } // what happened, with the time
	static void streamSignal(void *data, calldata_t *cd, int kind); // libobs output signals (any thread)
	QString recordingPath() const { return lastRecordingPath; }
	// NDI / SRT outputs of the Output (EngineNetwork.cpp, docs/20). Applied at once and remembered;
	// each runs on its own thread (an SRT listener waiting for a caller never blocks anything).
	const NetOutputSettings &netOutputSettings() const { return netConfig; }
	void setNetOutputSettings(const NetOutputSettings &settings);
	enum class SrtState { Off, Waiting, Connected };
	SrtState srtState() const;     // of all SRT outputs: Connected if one is, Waiting if one tries
	QString srtStatusText() const; // what each SRT input / output is doing (Settings > Outputs)
	QString rtspStatusText() const; // the address of each output served over RTSP and its receivers
	int ndiConnections() const;    // receivers watching the NDI and OMT outputs
	// The MultiView picture (a source of the output size), and what the Fullscreen window shows
	// (nullptr = the Program).
	obs_source_t *multiviewSource() const { return multiview; }
	obs_source_t *fullscreenSource(int display) const; // display 0 = Fullscreen 1, 1 = Fullscreen 2
	void setFullscreenSource(int display, OutputSettings::Source source, int inputNumber = 1); // remembered

	double cpuUsage();

	// Frames lost since libobs started (the selftest measures with it): render = the video
	// thread missed a frame (lagged), encode = the encoder skipped one, output = recording /
	// stream dropped one (network).
	struct FrameStats {
		uint32_t rendered = 0, renderLagged = 0;
		uint32_t encoded = 0, encodeSkipped = 0;
		int outputDropped = 0;
	};
	FrameStats frameStats() const;
	// The same as shown to the operator (status bar, Performance): render and encoding losses
	// count from 30 s after opening, when the start (first frames, encoders, devices) is over.
	// What was lost before that goes to the log.
	FrameStats shownFrameStats();
	// The operator's Reset (click on Drops, Performance > Reset, API ResetDrops): what is shown
	// counts again from now.
	void resetFrameStats();

	// The performance report (PerformanceWindow): each recording / stream / network output.
	struct OutputReport {
		QString name;          // "Record", "Stream 1 (YouTube)", "Output 2: NDI + SRT"
		bool active = false;
		quint64 bytes = 0;     // sent / written so far (bitrate = its change per second)
		int dropped = 0, total = 0; // frames
		float congestion = 0;  // 0..1 (streams)
		QString detail;        // file, server...
	};
	std::vector<OutputReport> outputReport() const;

	// Snapshot (the camera button, API "Snapshot"): the Output picture as it is now (with
	// overlays and FTB) saved as JPG on a worker thread. `done` comes back on the UI thread with
	// the file, or an empty string if it failed. An empty path = Pictures/obsMix/Snapshot <time>.jpg.
	void saveSnapshot(const QString &path, QObject *context, std::function<void(const QString &)> done);
	static QString snapshotFolder();
	static void waitForSnapshots(); // shutdown: the ones being saved finish first (< 1 s)

	// The project ("Preset", EngineProject.cpp): everything needed to reopen as it was.
	QJsonObject projectJson() const;
	// Recreates the inputs of a project (on top of the current ones). Files that no longer exist
	// still become inputs (offline) and are listed in *missingFiles.
	void loadProject(const QJsonObject &project, QStringList *missingFiles = nullptr);
	// While a project's inputs are created: after each one (the splash shows it at start). Empty = nothing.
	std::function<void(int done, int total, const QString &name)> loadProgress;
	// One input, as saved in the project (also used to clone it).
	QJsonObject inputJson(const Input *input) const;
	Input *inputFromJson(const QJsonObject &input, QStringList *missingFiles);

signals:
	// Emitted before the input is destroyed so views can drop anything that renders it.
	void inputAboutToBeRemoved(Input *input);
	void inputsChanged();
	void assetsChanged();
	void listChanged(Input *input); // items, options or durations of a List changed
	void frameStatsReset(); // resetFrameStats(): the counters shown start again
	// Something a trigger can follow happened to the input (InputTrigger::event names); InputTriggers runs them.
	void inputEvent(Input *input, const QString &event);
	void fullscreenRequested(int on); // the API: 1 on, 0 off, -1 toggle (MainWindow)
	void raffleChanged(Input *input); // its set-up or result changed (a draw from the API, Reset...)
	void stateChanged();
	void deviceNotice(const QString &text); // something about a device the operator should know (said on the screen)
	void progressNotice(const QString &text, bool done); // work going on ("Loading...") or finished, not a problem
	void streamEvent(int channel, const QString &text, bool problem); // connected, lost, back, stopped...
	void videoFormatChanged(); // Output Size or Master Frame Rate changed

private:
	void runTransition(obs_source_t *tr, int durationMs, Input *dest);
	void finishSwap(Input *newProgram, int durationMs);
	void autoPlay(Input *input);
	// Layers (EngineLayers.cpp)
	void applyBackSize(Input *input);
	void applyPlacement(Input *input, int layer);
	void applyAllPlacements(); // after the output size changed
	void clearLayersShowing(const Input *removed);
	bool isLayerOnAir(const Input *input) const; // an enabled layer of Output or an overlay
	// Whether `outer` shows `target` through its enabled layers, at any depth (an input used as a
	// layer shows its own layers too). With all = true, disabled layers count as well (to refuse
	// a loop that switching a layer on would make).
	bool showsInput(const Input *outer, const Input *target, bool all = false, int depth = 0) const;
	bool showsAsset(const Input *outer, const Asset *asset, int depth = 0) const;
	QJsonArray layersJson(const Input *input) const;
	void applyLayersJson(Input *input, const QJsonArray &layers, const std::function<Input *(int number)> &byNumber);
	void layersGoingOnAir(Input *input);
	void layersGoingOnAir(Input *input, int depth);
	void layersMaybeIdle(Input *input);
	void layersMaybeIdle(Input *input, int depth);
	void setLayerTarget(Input *input, int layer, obs_source_t *target);
	void applyColour(Input *input); // (re)attaches the key and colour filters in that order
	void playAsset(Asset *asset);
	void assetMaybeIdle(Asset *asset); // pause and rewind unless still on air
	void assetsToJson(QJsonObject &project) const;
	Asset *wipeAsset(const QString &path); // a wipe video's Asset, opened once for every wipe
	void loadAssets(const QJsonObject &project, QStringList *missingFiles);
	void assetsTouched(); // assetsChanged + autosave, or later at the end of a batch
	int assetBatch = 0;
	int layerAssetBase = 0; // while a project loads: assets that were already there (Append)
	bool assetBatchDirty = false;
	void autoPauseIfIdle(Input *input);
	void updateAudioOnAir(int rampMs);
	// The caller says whether the media is (about to be) playing: libobs applies play/pause
	// asynchronously, so its state right after the call is not reliable.
	void syncListTimer(Input *input, bool playing);
	// Opens the item, playing or paused on its first frame; true if the player already had that file.
	bool loadListItem(Input *input, int index, bool play);
	// EngineListTransition.cpp
	void switchListItem(Input *input, int index, bool play); // the change itself (EngineList.cpp)
	bool startListTransition(Input *input, int index);       // false: just switch
	void beginListFade(Input *input, int index);
	void endListFade(Input *input);
	void cancelListTransition(Input *input);
	void pollListTransition(Input *input);
	void pollListFade(Input *input);
	void pollListStinger(Input *input);
	void startListStingerAhead(Input *input);
	void releaseListStinger(Input *input);
	static obs_source_t *listPicture(const Input *input); // the player or the image on screen
	void showListPicture(Input *input, bool image);
	void listItemTaken(Input *input, uint64_t takeOverNs); // the new item is in (0 = at no exact instant)
	void clearList(Input *input); // no items left: shows nothing
	void showNoListItem(Input *input); // no item to show (none, or all off): black, waiting for items
	void prefetchListImage(Input *input, int afterIndex);
	// Next enabled item from `from` in `step` direction (wrapping only with Loop); -1 if none.
	int nextEnabledItem(const Input *input, int from, int step) const;
	int firstEnabledItem(const Input *input) const;
	void probeListDurations(Input *input);
	// Settling time after a seek/restart/play: libobs' audio stutters for a moment right after the
	// media jumps, so the input stays muted until its audio runs steadily (EngineMedia.cpp).
	static constexpr int SeekSettleMs = 150;
	// A List's next file, opened ahead, starts this long after the switch is asked for: the player
	// applies it at its next video tick (up to a frame later), then plays from that instant.
	static constexpr uint64_t PreparedLeadNs = 45000000ULL;
	// libobs joins the old file's buffered sound to the new one with a short stretch of silence
	// (measured: up to ~40 ms after the start): the mixer opens after it.
	static constexpr uint64_t PreparedJoinNs = 45000000ULL;
	// Playing from a pause: the settling wait before its sound comes in (no seek, no reopen).
	static constexpr int UnpauseSettleMs = 30;
	// A List's prepared switch is timed only while libobs's audio buffering is small:
	// with a large one (a source with bad timestamps makes libobs add up to ~1 s) the timed sound
	// lands off the mix; the settling hold is used instead.
	static constexpr uint64_t MaxTimedBufferingNs = 110000000ULL; // over a file player's late limit (64 ms) + a mix block
	void setNextListFile(Input *input, obs_data_t *media, int afterIndex);
	void goingOnAir(Input *input);
	void restartForAir(Input *input); // "Automatically Restart with Transition"

public:
	// Input Settings > General: Automatically Play / Restart / Pause (one of Input's flags).
	void setTransitionOption(Input *input, bool Input::*flag, bool on);

private:
	bool fullscreenIsOn = false;
	static constexpr qint64 OpeningMs = 30000;
	QElapsedTimer openedAt;
	bool dropsCounting = false;
	FrameStats dropsBase;
	int outputDroppedBase = 0;

	// Runs `action` with the input's audio faded out around it (no clicks): when the media is
	// playing, the fade-out runs first and the action a moment later. The audio comes back once
	// it has run settleMs without jumps, unless `release` is false (pause: it returns on play).
	// byStamp: see AudioEngine::holdInput (a List switching to another file, never a seek).
	void withAudioFaded(Input *input, std::function<void(Input *)> action, int settleMs, bool release = true,
			    bool byStamp = false);
	void pauseMedia(Input *input);
	void playMedia(Input *input);
	void checkMarks();
	void updateTally();
	void applyMediaMarks(Input *input);
	void listItemEnded(Input *input, const char *reason); // reason: logged (Mark Out, media ended...)
	// The player has the current item's file (not the previous one's): its marks and its end count.
	static bool listItemReady(const Input *input);
	// Photos (EnginePhotos.cpp)
	void photosShow(Input *input, int index, bool animated);
	void photosArrived(Input *input); // `coming` is decoded: show it
	void photosPrefetch(Input *input);
	void photosSyncTimer(Input *input);
	void photosScan(Input *input, bool keepCurrent);
	void photosRemoved(Input *input); // before the input goes away
	Input *createPhotosInput(InputType type, const QString &name, const QString &folder, const PhotoSettings &settings);
	void slidesConvert(Input *input); // EngineSlides.cpp
	void photosFormatChanged();       // after the output size changed
	OBSSourceAutoRelease photosStill(Input *input, const QString &file);
	QTimer *markTimer = nullptr;
	// Clock and countdown fields of titles: their text is worked out 4 times a second.
	QTimer *titleTimeTimer = nullptr;
	// Each video decoded at the size it is shown (EngineDecodeSize.cpp): checked on every switch and twice a second.
	void updateDecodeSizes();

public:
	QSize decodeSize(obs_source_t *source) const { return decodeSizes.value(source); } // 0x0: its own size (selftest)

private:
	QTimer *decodeSizeTimer = nullptr;
	QHash<obs_source_t *, QSize> decodeSizes; // what each player was told (0x0 = its own size)
	QHash<obs_source_t *, qint64> decodeShrinkSince; // a smaller size waiting to have held for 2 s
	void tickTitleTimes();
	QString timeValue(const Input *input, const QString &field, const TitleBinding &binding) const;
	struct CountdownState {
		bool running = false;
		qint64 startedAt = 0; // QDateTime::currentMSecsSinceEpoch() when it last started
		qint64 before = 0;    // ms counted before that
	};
	std::map<QString, CountdownState> countdowns; // "inputId/field"
	int scrubPausedId = 0; // input paused by dragging the seek bar (resumed on release)
	int scrubHoldId = 0;	       // input whose audio beginScrub faded out...
	uint64_t scrubHoldNs = 0;      // ...and when
	qint64 scrubTargetMs = -1;     // a seek waiting for that fade (the latest position wins)
	bool scrubEndQueued = false;   // the release came while the seek waited: run it after
	bool scrubEndResume = false;
	qint64 scrubFadeLeftMs(const Input *input) const;
	static void onMediaEnded(void *param, calldata_t *data);
	static void onNextFileReady(void *param, calldata_t *data);
	bool openListItemFirst(Input *input, int index); // true: the switch waits for the file (listPendingIndex)
	void finishPendingListItem(Input *input);
	static constexpr int ListOpenWaitMs = 600; // as the reference program waits for a new item's picture
	static void onVideoEnded(void *param, calldata_t *data); // OnCompletion of a Video
	static void onSpeedReopened(void *param, calldata_t *data);
	void finishSpeedChange(Input *input);
	obs_source_t *outputTransition() const;
	OBSEncoderAutoRelease createVideoEncoder(const char *name, int bitrate);

	uint32_t width = 1920;
	uint32_t height = 1080;
	uint32_t fpsNum = 30000;
	uint32_t fpsDen = 1001;
	bool started = false;
	int nextId = 1;
	QString gpu;
	std::unique_ptr<AudioEngine> audioEngine;
	DataSources *sources = nullptr;
	PtzManager *ptzManager = nullptr;
	void applyDataSource(DataSource *source); // its bound title fields take the new values
	// Cleared when the engine is destroyed, so background work (duration probes) stops reporting.
	std::shared_ptr<std::atomic<bool>> engineAlive = std::make_shared<std::atomic<bool>>(true);
	QTimer *listSyncTimer = nullptr; // the synced Lists' folders are read on each tick
	void syncListFolders();
	void applyListScan(int inputId, bool reached, const QStringList &present, const QStringList &ready,
			   const QList<qint64> &durations, const QHash<QString, QPair<qint64, qint64>> &pending);

	std::vector<std::unique_ptr<Input>> inputList;
	std::vector<std::unique_ptr<Asset>> assetList;
	std::vector<std::unique_ptr<AssetFolder>> folderList;
	Input *previewInput = nullptr;
	Input *programInput = nullptr;

	std::array<TransitionSlot, TransitionSlotCount> transitionSlots;
	bool stingerDataRetryPending = false;
	std::array<StingerSettings, 4> stingerBanks;
	std::array<qint64, 4> stingerBankLengths{{-1, -1, -1, -1}};
	OBSSourceAutoRelease cutTransition;
	OBSSourceAutoRelease quickPlayTransition;
	std::map<QString, OBSSourceAutoRelease> effectTransitions; // API effects no button has (by name)
	obs_source_t *activeTransition = nullptr;
	bool tbarRunning = false;
	Input *tbarTarget = nullptr;

	std::array<OBSSourceAutoRelease, OverlayCount> overlayTransitions;
	std::array<Input *, OverlayCount> overlayInputs{};
	std::array<Input *, OverlayCount> overlayLast{};
	std::array<int, OverlayCount> overlayToggles{}; // a delayed Out (title animation) checks it is still current

	OBSSourceAutoRelease ftbTransition;
	OBSSourceAutoRelease blackSource;
	bool ftbOn = false;

	NetOutputSettings netConfig;
	std::unique_ptr<NetOutputs> net;
	std::shared_ptr<CallReturns> callReturns; // Video Call return feeds (EngineCall.cpp)
	void dropCallEncoders(int index); // before output `index`'s video goes (-1: all)
	void stopCallReturns();
	OBSSourceAutoRelease multiview;
	// The Program without some overlays (docs/21): one per output, then one per Fullscreen.
	std::array<OBSSourceAutoRelease, NetOutputSettings::Count + NetOutputSettings::FullscreenCount> cleanFeeds;
	void loadNetOutputs();
	// obsMix Link: the feeds asked for, "receiver|output|audio" -> where to and when last asked (EngineLink.cpp).
	struct LinkWant {
		QString host;
		int output = 1, audio = 0, kbps = 4000;
		qint64 lastMs = 0;
	};
	std::map<QString, LinkWant> linkWants;
	QTimer *linkTimer = nullptr;
	int linkUsers(int index) const;
	void syncLinkFeeds(int index, OutputRuntime &rt, bool rebuilt);
	void expireLinkWants();
	void applyNetOutputs();
	void stopNetOutputs(); // before the video format changes or libobs shuts down
	void syncOutputSources(); // Preview / inputs / MultiView tiles follow the switcher

	OBSOutputAutoRelease recordOutput;
	OBSOutputAutoRelease virtualCamOutput, deckLinkOutput;
	ExternalSettings externalConfig;
	void loadExternalSettings();
	// Devices not connected (EngineDevices.cpp): checked every 3 s off the UI thread.
	void startDeviceWatch();
	void checkDevices();
	void devicesListed(const QSet<QString> &cameras, const QSet<QString> &cameraNames, const QSet<QString> &sounds);
	bool deviceCheckBusy = false;
	static void waitForDeviceCheck(); // shutdown: a check in progress finishes first (< 3 s)
	OBSEncoderAutoRelease recordVideo;
	OBSEncoderAutoRelease recordAudio;
	int recordUsedOutput = 0; // the output (2-4) its encoder is bound to while it exists; 0: the Program
	int recordCount = 0;      // recordings started (a late cleanup must not touch the next one)
	void dropRecordRuntime();
	void releaseRecording();  // drops its encoders; the view of its output may stop rendering then
	void releaseRecordingWhenStopped(int count);
	OBSOutputAutoRelease clipOutput;
	OBSEncoderAutoRelease clipVideo, clipAudio;
	int clipUsedOutput = 0; // like recordUsedOutput
	int clipCount = 0;
	QString clipPath;
	void dropClipRuntime();
	OBSOutputAutoRelease cleanClipOutput;
	OBSEncoderAutoRelease cleanClipVideo, cleanClipAudio;
	obs_view_t *cleanClipView = nullptr;
	OBSSourceAutoRelease cleanClipFeed;
	int cleanClipCount = 0;
	QString cleanClipPath;
	void dropCleanClipRuntime();
	struct StreamRuntime {
		OBSOutputAutoRelease output;
		OBSServiceAutoRelease service;
		OBSEncoderAutoRelease video, audio;
		int usedOutput = 0; // the output (1-4) its encoder is bound to while it exists
		// Standing up (height > width): its own view of that size showing a PortraitSource.
		obs_view_t *view = nullptr;
		OBSSourceAutoRelease portrait;
		int portraitOutput = 0;
		bool watched = false; // its output signals are connected (watchStream)
	};
	struct StreamStatus {
		StreamHealth health = StreamHealth::Off;
		QString problem;
	};
	std::array<StreamStatus, StreamSettings::Count> streamStatus;
	QStringList streamLogLines;
	void watchStream(int channel);
	void unwatchStream(StreamRuntime &rt);
	void onStreamEvent(int channel, int kind, int code, const QString &reason);
	void addStreamLog(const QString &text, bool problem);
	void streamStartFailed(int channel, const QString &why);
	void dropStreamRuntime(StreamRuntime &rt);
	obs_source_t *outputContent(int output); // what Output N shows (nullptr: the Program)
	std::array<StreamRuntime, StreamSettings::Count> streams;
	void loadStreamSettings();
	void releaseStream(int channel);        // force-stops it and drops its encoders
	void releaseStreamsOn(int output);      // before that output's view goes away
	bool streamUsesOutput(int output) const; // keeps that output's view rendering
	QString lastRecordingPath;
	RecordingSettings recordConfig;
	std::array<StreamSettings, StreamSettings::Count> streamConfigs;

	struct os_cpu_usage_info *cpuInfo = nullptr;
};
