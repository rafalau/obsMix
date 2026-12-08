#pragma once

#include <functional>

class QDialog;
class QString;
class QWidget;

// The extra windows of obsMix (Settings, Input Settings, Call Manager...) share one place: opening another puts
// it where the last one was, and that one closes (a settings window as with Cancel). The one open is a window of its
// own: a button in the taskbar, minimise / maximise, free to go behind the main window, which is never blocked by
// it. A live production cannot wait for a settings window to be closed. Questions (Close obsMix?, a file to pick)
// stay modal.
namespace AppWindow {

// Shows it, or brings it back (minimised or behind), in the place of the one open now. The QObject parent stays (it
// dies with the main window).
void show(QWidget *window);

// The same, beside the others: the Title Designer (it may have unsaved work) and the panels the operator floated.
void showBeside(QWidget *window);

// A settings dialog made with new: shown as above; finished(accepted) when it closes, then it is deleted.
void showDialog(QDialog *dialog, std::function<void(bool accepted)> finished = {});

// The dialog with this objectName, if it is open.
QDialog *find(const QWidget *parent, const QString &name);

// A dialog of showDialog has the keyboard: keys it uses itself (text, space, arrows...) are not shortcuts.
bool isDialog(const QWidget *window);

// The main window is closing: its other windows go with it (an open one would keep obsMix running).
void closeAll(const QWidget *mainWindow);

} // namespace AppWindow
