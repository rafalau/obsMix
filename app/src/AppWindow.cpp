#include "AppWindow.hpp"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QPointer>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <QWindow>

#include <algorithm>

namespace {

constexpr const char *DialogProperty = "obsmixDialog";

QPointer<QWidget> current; // the one open in the shared place
QPoint place;              // the middle of the last one, where the next opens
bool placed = false;

// Remembers where the window was when it goes.
class PlaceKeeper : public QObject {
public:
	using QObject::QObject;
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (event->type() == QEvent::Hide && !event->spontaneous()) { // closed, not minimised
			place = static_cast<QWidget *>(watched)->normalGeometry().center();
			placed = true;
		}
		return false;
	}
};

void moveToPlace(QWidget *window)
{
	QScreen *screen = QGuiApplication::screenAt(place);
	if (!screen)
		return; // that monitor is gone
	const QRect room = screen->availableGeometry();
	constexpr int TitleBar = 40;
	const QSize size = window->size();
	const QPoint at = place - QPoint(size.width() / 2, size.height() / 2);
	const int top = room.top() + TitleBar;
	// The geometry without the frame, as `place` is: with move() each window opened a title bar lower.
	window->setGeometry(QRect(QPoint(std::clamp(at.x(), room.left(), std::max(room.left(), room.right() - size.width())),
					 std::clamp(at.y(), top, std::max(top, room.bottom() - size.height()))),
				  size));
}

// Questions open on top of it (pick a colour, edit a trigger...) are cancelled.
void rejectChildren(QWidget *window)
{
	const QList<QDialog *> found = window->findChildren<QDialog *>();
	QList<QPointer<QDialog>> children(found.begin(), found.end());
	for (const QPointer<QDialog> &child : children)
		if (child && child->isVisible())
			child->reject();
}

// Not while a question opened from it is still returning (its code runs inside this dialog, and the question
// lives on the stack): only from the application's own event loop.
void deleteWhenIdle(QDialog *dialog, int wait = 0)
{
	QTimer::singleShot(wait, dialog, [dialog] {
		if (QThread::currentThread()->loopLevel() > 1)
			deleteWhenIdle(dialog, 100);
		else
			dialog->deleteLater();
	});
}

void makeOwnWindow(QWidget *window)
{
	if (window->windowType() != Qt::Window)
		window->setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint |
				       Qt::WindowCloseButtonHint);
	// Without an owner window: an owned one has no button in the taskbar (minimised, it was lost) and always
	// stays in front of its owner.
	window->winId();
	if (QWindow *handle = window->windowHandle())
		handle->setTransientParent(nullptr);
}

void closeWindow(QWidget *window)
{
	rejectChildren(window);
	if (auto *dialog = qobject_cast<QDialog *>(window); dialog && AppWindow::isDialog(dialog))
		dialog->reject();
	else
		window->close();
}

} // namespace

void AppWindow::show(QWidget *window)
{
	const QPointer<QWidget> before = current;
	if (before && before != window && before->isVisible()) {
		place = before->normalGeometry().center();
		placed = true;
	}
	if (!window->isVisible()) {
		window->installEventFilter(new PlaceKeeper(window));
		makeOwnWindow(window); // first: placed before it exists, the frame is counted differently
		// The size it will have: its content may need more than it asked for.
		window->ensurePolished();
		if (!window->testAttribute(Qt::WA_Resized))
			window->adjustSize();
		window->resize(window->size().expandedTo(window->minimumSizeHint()));
		if (placed)
			moveToPlace(window);
	}
	showBeside(window);
	current = window;
	// Opened from a question inside the other one, or a part of it: that one has to stay.
	const QWidget *modal = QApplication::activeModalWidget();
	for (const QWidget *up = window->parentWidget(); up; up = up->parentWidget())
		if (up == before)
			return;
	if (before && before != window && before->isVisible() && !(modal && modal->windowModality() == Qt::ApplicationModal))
		closeWindow(before);
}

void AppWindow::showBeside(QWidget *window)
{
	if (!window->isVisible())
		makeOwnWindow(window);
	if (window->isMinimized())
		window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
	window->show();
	window->raise();
	window->activateWindow();
}

void AppWindow::showDialog(QDialog *dialog, std::function<void(bool)> finished)
{
	dialog->setProperty(DialogProperty, true);
	QObject::connect(dialog, &QDialog::finished, dialog, [dialog, finished](int result) {
		rejectChildren(dialog);
		for (QTimer *timer : dialog->findChildren<QTimer *>())
			timer->stop(); // what it shows may be going away (its input closed)
		if (finished)
			finished(result == QDialog::Accepted);
		deleteWhenIdle(dialog);
	});
	show(dialog);
}

QDialog *AppWindow::find(const QWidget *parent, const QString &name)
{
	for (QDialog *dialog : parent->findChildren<QDialog *>(name))
		if (dialog->isVisible()) // a minimised one is; one closed and not deleted yet is not
			return dialog;
	return nullptr;
}

bool AppWindow::isDialog(const QWidget *window)
{
	return window && window->property(DialogProperty).toBool();
}

void AppWindow::closeAll(const QWidget *mainWindow)
{
	QList<QPointer<QWidget>> windows;
	for (QWidget *w : QApplication::topLevelWidgets()) {
		const QWidget *up = w->parentWidget();
		while (up && up != mainWindow)
			up = up->parentWidget();
		if (up && w->isVisible())
			windows.append(w);
	}
	for (const QPointer<QWidget> &w : windows) {
		if (!w)
			continue;
		rejectChildren(w);
		if (isDialog(w))
			w->hide(); // as if it had stayed open: nothing applied, nothing undone
		else
			w->close();
	}
}
