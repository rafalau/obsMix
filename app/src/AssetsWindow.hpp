#pragma once

#include <obs.hpp>

#include <QDialog>
#include <QSet>

class Engine;
class ObsDisplay;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QPushButton;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
struct Asset;
struct AssetFolder;

// Assets (docs/17): the project's videos and images used only on layers, without being inputs,
// in folders like an editor's bins. Add files or a whole folder (it comes in as a folder with its
// subfolders), New Folder, Rename (F2 / double-click), drag items into folders, Remove, and a
// preview with Play / Pause that has its own player (watching a video here never touches what is
// on air). Non-modal, one for the whole app (the "Assets" button of the bottom bar).
class AssetsWindow : public QDialog {
	Q_OBJECT

public:
	AssetsWindow(Engine *engine, QWidget *parent = nullptr);
	~AssetsWindow() override;
	static void showWindow(Engine *engine, QWidget *parent);

	// Files and folders (a folder is read on a worker thread, then added as folders and assets).
	void addPaths(const QStringList &paths, int folderId);

protected:
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	void refill();
	void showSelected();
	void removeSelected();
	int targetFolder() const; // the selected folder, or the folder of the selected asset
	Asset *selectedAsset() const;
	void setPreview(Asset *asset);
	void togglePlay();
	void updateTime();

	Engine *engine;
	QTreeWidget *tree = nullptr;
	ObsDisplay *preview = nullptr;
	QLabel *info = nullptr;
	QLabel *timeLabel = nullptr;
	QPushButton *playButton = nullptr;
	QPushButton *renameButton = nullptr;
	QPushButton *reloadButton = nullptr;
	QPushButton *changeButton = nullptr;
	QPushButton *removeButton = nullptr;
	QTimer *timeTimer = nullptr;
	QSet<int> expanded; // folder ids kept open across refills
	bool filling = false;

	// The preview's own player for a video asset (paused on its first frame until Play).
	OBSSourceAutoRelease previewPlayer;
	int previewAssetId = 0;
};
