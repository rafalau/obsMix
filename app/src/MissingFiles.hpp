#pragma once

#include <QDialog>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <atomic>
#include <memory>

class QLabel;
class QPushButton;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class Spinner;

// Files of a project that are no longer where they were (moved or renamed folders), and putting
// them back: the operator points to a folder, obsMix finds the files in it and its subfolders by
// name and relinks them (docs/11).
namespace MissingFiles {

struct Ref {
	QString path;        // as saved in the project
	bool folder = false; // a Photos input's folder
};

// Every file / folder of the project that does not exist: input files, List items, Photos folders,
// assets, data sources read from a file. Each path once.
QList<Ref> find(const QJsonObject &project);
// The project with each path found in `moved` (old path, cleaned → new path) replaced.
QJsonObject relink(const QJsonObject &project, const QHash<QString, QString> &moved);
QString key(const QString &path); // the form `moved` is keyed by

} // namespace MissingFiles

// "Missing Files": shown before a project opens when files are missing. Locate Folder searches the
// chosen folder and its subfolders (on a worker thread), as many times as needed; each file found
// shows how its folder moved, and that move is tried for all the others (and remembered for the next
// projects). Locate File points one. Found files are green, missing ones red; Open goes on with the
// project as it is now (the files still missing are left out, as before).
class MissingFilesDialog : public QDialog {
	Q_OBJECT

public:
	MissingFilesDialog(const QString &projectName, const QJsonObject &project, QWidget *parent = nullptr);
	~MissingFilesDialog() override;

	QJsonObject project() const; // relinked with everything found so far
	int stillMissing() const;

	// The dialog for a project, if it has missing files; else the project unchanged.
	static QJsonObject check(const QString &projectName, const QJsonObject &project, QWidget *parent);

private:
	struct Search;
	void locateFolder();
	void locateFile(QTreeWidgetItem *item);
	// Worker thread: the known folder moves (and `seed`), then a walk of `root` when given.
	void startSearch(const QString &root, const QHash<QString, QString> &seed, const QString &text);
	void searchDone(const QHash<QString, QString> &found, qint64 scanned, bool cancelled);
	void fill();
	void updateButtons();
	QString summary() const;

	QJsonObject original;
	QList<MissingFiles::Ref> refs;
	QHash<QString, QString> moved; // old (key) → new
	std::shared_ptr<Search> running;
	QString lastFolder;    // Locate dialogs start next to the last folder chosen
	QString searchingText; // shown with the live count

	QTreeWidget *list = nullptr;
	QLabel *status = nullptr;
	Spinner *spinner = nullptr;
	QTimer *progress = nullptr;
	QPushButton *locateButton = nullptr;
	QPushButton *fileButton = nullptr;
	QPushButton *openButton = nullptr;
};
