#pragma once

#include <QMainWindow>
#include <QString>

class Canvas;
class DeckServer;
class Connection;
class QLabel;
class QPushButton;
class QTimer;

// obsMix Controller's window: obsMix's top bar (page New / Open / Save / Save As, the connection,
// Add Widget, Edit), the page of widgets, a status line.
class ControllerWindow : public QMainWindow {
	Q_OBJECT

public:
	explicit ControllerWindow(QWidget *parent = nullptr);

	// The page saved at each change (autosave) and opened at start.
	static QString defaultPath();
	bool openPage(const QString &path);

	// Where the window was last time, if that is still on a monitor; else centred on the main one.
	void placeWindow();

protected:
	void keyPressEvent(QKeyEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

private:
	void setEditing(bool on);
	void newPage();
	void openDialog();
	bool savePage(const QString &path);
	void saveAs();
	void showConnection();
	void showShortcuts();
	void updateConnection();
	void updateTitle();
	void scheduleSave();

	Connection *connection;
	Canvas *canvas;
	class Shortcuts *shortcuts = nullptr;
	DeckServer *deck;
	QPushButton *editButton;
	QPushButton *addButton;
	QPushButton *linkButton;
	QLabel *status;
	QTimer *saveTimer;
	QString pagePath;
};
