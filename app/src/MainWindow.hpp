#pragma once

#include <QMainWindow>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QPointer>
#include <QStringList>

#include <array>
#include <map>
#include <memory>
#include <vector>

class AudioMixer;
class Engine;
class SystemStats;
class FlowLayout;
class InputTile;
class ListPanel;
class BigPreview;
class ObsDisplay;
class QLabel;
class QLineEdit;
class QPushButton;
class QScreen;
class QSplitter;
class QStackedWidget;
class PtzPositionsPanel;
class QSlider;
class QTimer;
class SeekBar;
struct obs_source;
typedef struct obs_source obs_source_t;
class ProjectStore;
struct Input;

// Main window layout (docs/02-layout-janela-principal.md).
class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	explicit MainWindow(Engine *engine, QWidget *parent = nullptr);
	~MainWindow() override; // out of line: SystemStats is only declared here

	// Creates an input from a media file (video, audio, image or HTML), as when dropped from Explorer.
	bool addFile(const QString &path);
	// Saved with the project (ProjectStore): category names.
	QJsonObject uiState() const;
	void applyUiState(const QJsonObject &state);
	// Message for the operator in the status bar (highlighted for 30 s).
	void showNotice(const QString &text);
	// Preset buttons (New, Open, Save, Save As, Last) work through this (MainWindowPreset.cpp).
	void setProjectStore(ProjectStore *store);
	void showInputSettings(Input *input); // Input Settings (the cog)
	void showSettings(int page);         // Settings (SettingsDialog::Page)
	// A plugin's panel (docs/47): a tab beside List and Audio Mixer, floats and docks like them.
	void addPluginPanel(const QString &title, QWidget *panel);
	void setPluginPanelAlwaysOnTop(QWidget *panel, bool on);

protected:
	void closeEvent(QCloseEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragMoveEvent(QDragMoveEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	struct Monitor {
		QWidget *header = nullptr;
		QLabel *title = nullptr;
		ObsDisplay *display = nullptr;
		QLabel *timecode = nullptr;
		SeekBar *position = nullptr;
		QPushButton *play = nullptr;
		QPushButton *previous = nullptr;
		QPushButton *next = nullptr;
		bool showsPause = false;
		Input *shownInput = nullptr;
		std::shared_ptr<uint32_t> safeAreas; // SafeAreas::Flag bits shown over this monitor
		std::shared_ptr<int> scope;          // Scopes::Mode shown in this monitor
		QStackedWidget *bottom = nullptr; // media transport / PTZ actions / nothing (MainWindowMonitorBar.cpp)
		QLabel *ptzState = nullptr;
		QPushButton *ptzSave = nullptr;
		QPushButton *ptzManage = nullptr; // the camera's Positions window
		QPushButton *ptzWeb = nullptr;    // the camera's own web page
		QWidget *ptzZoom = nullptr; // analogue zoom: hold and pull, springs back
	};

	QWidget *buildTopBar();
	QWidget *buildMonitor(bool program, Monitor &monitor);
	QWidget *buildPtzBar(bool program, Monitor &monitor);  // MainWindowMonitorBar.cpp
	void updateMonitorBar(Monitor &monitor, Input *input); // shows the part under the monitor that fits
	QWidget *buildTransitionColumn();
	class LevelMeter *masterMeter = nullptr;
	QWidget *buildCategoryBar();
	QWidget *buildInputArea();
	QWidget *buildBottomBar();

	void showAddInput(int page); // AddInputDialog::Page, -1 = the type used last
	void editListItems(Input *input);
	void showInputAudio(Input *input);    // its Audio Settings
	bool settingsOnPtz = false;           // the next Input Settings opens on its PTZ page
	void addPtzMenu(class QMenu *menu, Input *input); // MainWindowInputs.cpp (docs/26)
	void showTitleEditor(Input *input);   // Title Editor (right-click a Title)

	// The panel right of the inputs has two pages, picked by the List / Audio Mixer buttons; PTZ Positions
	// while open, and one per plugin panel (SidePluginFirst + its index).
	enum SidePage { SideMixer = 0, SideList = 1, SidePtz = 2, SidePluginFirst = 3 };
	std::vector<SidePage> sidePages() const; // every page, plugin ones included
	// The PTZ Positions panel (PtzPositions.cpp): opened by Manage, closed by its X (the tab goes).
	void showPtzPositions(Input *camera);
	void closePtzPanel();
	void showSidePage(SidePage page);
	void toggleSidePage(SidePage page);
	void updateSideTabs();

	void onInputsChanged();
	void onInputRemoved(Input *input);
	void refreshState();
	void updateTitle(); // "obsMix 1.0 beta - 1080p29,97 (1920x1080) - preset.obsmix"
	void refreshTick();
	QString monitorTitle(bool program, Input *input, const QString &programView) const;
	void refreshMonitor(Monitor &monitor, Input *input, const QColor &colour);
	// What the Program monitor shows (its gear, MainWindowProgramView.cpp): the Output unless chosen.
	void loadProgramView();
	void showProgramGearMenu(QPushButton *anchor);
	obs_source_t *programViewSource() const; // nullptr = the Output
	QString programViewLabel() const;       // empty = the Output (the header names the input on air)
	int programView = 0;                    // OutputSettings::Source
	int programViewInput = 1;
	void updateStatus();
	void applyFilter();
	void showInputMenu(Input *input, const QPoint &globalPos);
	void changeInput(Input *input); // Input Settings > Change
	void addCallMenu(class QMenu *menu, Input *input); // MainWindowCall.cpp
	void checkGuestMessages(); // a new chat line from a Video Call guest: said on the screen (MainWindowCall.cpp)
	std::map<int, int> guestMessagesSeen; // input id -> messages already told
	void confirmCloseInput(Input *input);
	void showSlotMenu(int slot, QPushButton *anchor);
	void editListTransition(Input *list); // MainWindowOutputs.cpp
	void editStinger(int slot, const struct StingerSettings &settings, int bank = -1); // MainWindowOutputs.cpp
	void renameCategory(int index);
	void toggleRecord();
	void toggleStream();
	void showRecordingSettings();
	void showStreamSettings(bool startAfter);
	void startStream();
	void showStreamLog(); // MainWindowStreamSettings.cpp
	QTimer *streamBlink = nullptr; // the Stream button blinks orange while a stream reconnects
	void showPerformance();
	void openController();
	void toggleFullscreen();
	void hideFullscreen(int display);
	// List and Audio Mixer float each in a window of their own; docked ones share the panel
	// right of the inputs and its tabs (MainWindowOutputs.cpp).
	void detachPanel(SidePage page);
	void attachPanel(SidePage page, bool keepFloatingSetting);
	QWidget *sideWidget(SidePage page) const;
	bool floating(SidePage page) const { return size_t(page) < floatWindows.size() && !floatWindows[size_t(page)].isNull(); }
	QString panelKey(SidePage page) const;
	void syncSidePanel(); // docked panel / tabs follow what floats
	void updateMixerPin();
	void restoreMixerLayout();
	void showFullscreenMenu(QPushButton *anchor);
	QScreen *fullscreenTarget(int display) const; // nullptr = that Fullscreen is off (no monitor)
	void placeFullscreen(int display);
	void showBigPreview(Input *input);
	void onTBarMoved(int value);

	Engine *engine;
	Monitor previewMonitor;
	Monitor programMonitor;

	std::array<QPushButton *, 4> slotButtons{};
	std::array<QPushButton *, 8> overlayButtons{};
	QPushButton *ftbButton = nullptr;
	QSlider *tbar = nullptr;
	int tbarRest = 0;

	std::vector<QPushButton *> categoryButtons;
	QStringList categoryNames;
	int activeCategory = -1;
	static constexpr int HiddenCategory = -2; // activeCategory while the Hidden Inputs tab is open
	QPushButton *hiddenTab = nullptr;
	void setInputHidden(Input *input, bool hidden); // MainWindowInputs.cpp
	void putInShownCategory(Input *input); // a new input joins the coloured tab that is open
	QLineEdit *search = nullptr;
	QLabel *searchCount = nullptr; // novo visual: "3 of 19" beside the search while it filters

	QWidget *inputContainer = nullptr;
	BigPreview *bigPreview = nullptr; // the input's big preview (monitor button)
	FlowLayout *flow = nullptr;
	std::map<Input *, InputTile *> tiles;
	AudioMixer *mixer = nullptr;
	QSplitter *inputSplitter = nullptr;
	QWidget *mixerPanel = nullptr;   // pin + mixer; lives in inputSplitter or in mixerWindow
	QPushButton *mixerPin = nullptr;
	QPushButton *mixerToggle = nullptr;
	QPushButton *listToggle = nullptr;
	QStackedWidget *sideStack = nullptr;
	ListPanel *listPanel = nullptr;
	SidePage sidePage = SideMixer;
	bool sideVisible = true;
	std::vector<QPointer<QWidget>> floatWindows = std::vector<QPointer<QWidget>>(3); // by SidePage, set while it floats
	struct PluginPanel {
		QString title;
		QWidget *widget = nullptr;
		QPushButton *tab = nullptr;
	};
	std::vector<PluginPanel> pluginPanels;
	class QHBoxLayout *sideTabs = nullptr; // the List / Audio Mixer / PTZ tabs, plugin tabs after them
	PtzPositionsPanel *ptzPanel = nullptr;
	QPushButton *ptzToggle = nullptr;
	bool ptzOpen = false; // the PTZ Positions panel is open (its tab shows, or it floats)

	QPushButton *recordButton = nullptr;
	QPushButton *externalButton = nullptr; // MainWindowExternal.cpp
	QList<QPushButton *> externalParts;
	void toggleExternal();
	void showExternalSettings();
	// The lock (bottom right): inputs can't be added, closed, cloned, changed or moved.
	bool inputsLocked = false;
	QPushButton *lockButton = nullptr;
	QPushButton *snapshotButton = nullptr;
	std::vector<QPushButton *> addInputButtons; // Add Input and its arrow: off while locked
	void setInputsLocked(bool on);
	void takeSnapshot();
	QPushButton *streamButton = nullptr;
	QList<QPushButton *> recordParts, streamParts; // gear / arrow: red with the button while on
	void syncOutputButtons();
	QPushButton *fullscreenButton = nullptr;
	QPushButton *fullscreenArrow = nullptr;
	QPushButton *srtIndicator = nullptr; // "SRT" while the Output goes out over SRT
	QPushButton *linkIndicator = nullptr; // "LINK" while another obsMix is received / sent to (docs/42)
	QPushButton *updateIndicator = nullptr; // "UPDATE" when a newer obsMix is out (docs/43)
	bool closingForUpdate = false;           // the installer runs: close without asking
	void showUpdates(bool checkNow);
	QLabel *status = nullptr;
	std::array<QPointer<QWidget>, 2> fullscreenWindows; // Fullscreen 1 and 2
	bool fullscreenOn() const;
	int tickCount = 0;
	qint64 lastLostFrames = 0;
	QElapsedTimer lostFramesAt;
	std::unique_ptr<SystemStats> systemStats; // CPU / GPU / memory like Task Manager, read on its own thread
	QString notice;
	ProjectStore *projectStore = nullptr;
	class Scripts *scripts = nullptr;     // JavaScript (docs/40), saved with the project
	class Shortcuts *shortcuts = nullptr; // keys -> control functions (docs/27), saved with the project
	std::vector<QPushButton *> presetButtons;
	bool confirmReplaceInputs(const QString &action);
	void openPreset(const QString &path);
	QElapsedTimer noticeAt;
};
