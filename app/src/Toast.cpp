#include "Toast.hpp"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTimer>

#include <algorithm>

namespace {

constexpr const char *Name = "obsmixToast";

// The notice is a small window of its own floating over the obsMix window, not a widget inside it:
// the Preview and Program are native video windows, and a widget fading over them faded unevenly
// (gone over the middle bar, still there over the videos). A window fades as a whole.
class ToastWindow : public QWidget {
public:
	explicit ToastWindow(QWidget *owner)
		: QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus |
					 Qt::NoDropShadowWindowHint),
		  owner(owner)
	{
		setObjectName(QLatin1String(Name));
		setAttribute(Qt::WA_TranslucentBackground);
		setAttribute(Qt::WA_ShowWithoutActivating);
		setAttribute(Qt::WA_TransparentForMouseEvents);
		auto *l = new QHBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 0);
		label = new QLabel(this);
		l->addWidget(label);
		hideTimer.setSingleShot(true);
		fade.setTargetObject(this);
		fade.setPropertyName("windowOpacity");
		fade.setDuration(350);
		fade.setStartValue(1.0);
		fade.setEndValue(0.0);
		QObject::connect(&hideTimer, &QTimer::timeout, this, [this] { fade.start(); });
		QObject::connect(&fade, &QPropertyAnimation::finished, this, &QWidget::hide);
		owner->installEventFilter(this); // follows the window when it moves or is resized
	}

	void showText(const QString &text, Toast::Kind kind, int ms)
	{
		const char *colour = kind == Toast::Kind::Error     ? "#B3261E"
				     : kind == Toast::Kind::Busy    ? "#5B45C2"
				     : kind == Toast::Kind::Message ? "#1E4FB8"
								    : "#1E7A34";
		label->setStyleSheet(QStringLiteral("QLabel { background: %1; color: white; font-size: 15px; font-weight: 600; "
						    "padding: 10px 22px; border-radius: 6px; border: 1px solid rgba(255,255,255,90); }")
					     .arg(QLatin1String(colour)));
		label->setText(text);
		fade.stop();
		setWindowOpacity(1.0);
		place();
		show();
		raise();
		// "Saving..." stays until the result replaces it (a long write never hides it early).
		hideTimer.start(kind == Toast::Kind::Busy ? 15000 : kind == Toast::Kind::Error ? std::max(ms, 4000) : ms);
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (watched == owner && isVisible() &&
		    (event->type() == QEvent::Move || event->type() == QEvent::Resize))
			place();
		if (watched == owner && event->type() == QEvent::Hide)
			hide();
		return false;
	}

private:
	// Bottom right of the window, just above the icons at the right of the bottom bar (out of the way
	// of the monitors and the inputs; the user's choice, 2026-11-23).
	void place()
	{
		adjustSize();
		const QRect area = owner->geometry(); // screen coordinates of a top-level window's inside
		constexpr int Right = 12, AboveBars = 72; // the bottom bar and the status bar under it
		move(area.right() - width() - Right, area.bottom() - height() - AboveBars);
	}

	QPointer<QWidget> owner;
	QLabel *label = nullptr;
	QTimer hideTimer;
	QPropertyAnimation fade;
};

} // namespace

void Toast::show(QWidget *window, const QString &text, Kind kind, int ms)
{
	if (!window)
		return;
	window = window->window();
	// One per window (only this file makes widgets with this name).
	auto *toast = static_cast<ToastWindow *>(window->findChild<QWidget *>(QLatin1String(Name), Qt::FindDirectChildrenOnly));
	if (!toast)
		toast = new ToastWindow(window);
	toast->showText(text, kind, ms);
}
