#include "BrowserInteract.hpp"

#include "Engine.hpp"
#include "ObsDisplay.hpp"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

uint32_t keyModifiers(const QInputEvent *event, bool mouse)
{
	uint32_t m = INTERACT_NONE;
	const Qt::KeyboardModifiers mods = event->modifiers();
	if (mods & Qt::ShiftModifier)
		m |= INTERACT_SHIFT_KEY;
	if (mods & Qt::AltModifier)
		m |= INTERACT_ALT_KEY;
#ifdef __APPLE__
	if (mods & Qt::ControlModifier)
		m |= INTERACT_COMMAND_KEY;
	if (mods & Qt::MetaModifier)
		m |= INTERACT_CONTROL_KEY;
#else
	if (mods & Qt::ControlModifier)
		m |= INTERACT_CONTROL_KEY;
#endif
	if (!mouse && (mods & Qt::KeypadModifier))
		m |= INTERACT_IS_KEY_PAD;
	return m;
}

uint32_t mouseModifiers(const QMouseEvent *event)
{
	uint32_t m = keyModifiers(event, true);
	if (event->buttons() & Qt::LeftButton)
		m |= INTERACT_MOUSE_LEFT;
	if (event->buttons() & Qt::MiddleButton)
		m |= INTERACT_MOUSE_MIDDLE;
	if (event->buttons() & Qt::RightButton)
		m |= INTERACT_MOUSE_RIGHT;
	return m;
}

} // namespace

BrowserInteract::BrowserInteract(Engine *engine, Input *input_, QWidget *parent) : QDialog(parent), input(input_)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("Web Browser — %1").arg(input->name));
	resize(1100, 700);

	auto *bar = new QHBoxLayout;
	bar->setSpacing(6);
	address = new QLineEdit(this);
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	address->setText(QString::fromUtf8(
		obs_data_get_string(settings, obs_data_get_bool(settings, "is_local_file") ? "local_file" : "url")));
	auto *go = new QPushButton(tr("Go"), this);
	auto *refresh = new QPushButton(tr("Reload"), this);
	bar->addWidget(address, 1);
	bar->addWidget(go);
	bar->addWidget(refresh);
	connect(address, &QLineEdit::returnPressed, this, &BrowserInteract::navigate);
	connect(go, &QPushButton::clicked, this, &BrowserInteract::navigate);
	connect(refresh, &QPushButton::clicked, this, &BrowserInteract::reload);

	view = new ObsDisplay(ObsDisplay::Mode::Source, this);
	view->setSource(input->source);
	view->setBaseSize(std::max(obs_source_get_width(input->source), 1u),
			  std::max(obs_source_get_height(input->source), 1u));
	view->setMouseTracking(true);
	view->setFocusPolicy(Qt::StrongFocus);
	view->installEventFilter(this);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(6, 6, 6, 6);
	layout->addLayout(bar);
	layout->addWidget(view, 1);

	connect(engine, &Engine::inputAboutToBeRemoved, this, [this](Input *removed) {
		if (removed == input) {
			view->setSource(nullptr);
			close();
		}
	});
	view->setFocus();
}

// Widget position → page pixel (the page is letterboxed inside the view, like ObsDisplay draws it).
bool BrowserInteract::toPage(QPointF pos, int &x, int &y) const
{
	const double pw = std::max(obs_source_get_width(input->source), 1u);
	const double ph = std::max(obs_source_get_height(input->source), 1u);
	const double vw = view->width(), vh = view->height();
	const double scale = std::min(vw / pw, vh / ph);
	if (scale <= 0)
		return false;
	const double left = (vw - pw * scale) / 2, top = (vh - ph * scale) / 2;
	x = int(std::lround((pos.x() - left) / scale));
	y = int(std::lround((pos.y() - top) / scale));
	return x >= 0 && y >= 0 && x <= int(pw) && y <= int(ph);
}

bool BrowserInteract::eventFilter(QObject *watched, QEvent *event)
{
	if (watched != view)
		return QDialog::eventFilter(watched, event);
	obs_source_t *source = input->source;

	switch (event->type()) {
	case QEvent::MouseButtonPress:
	case QEvent::MouseButtonRelease:
	case QEvent::MouseButtonDblClick: {
		auto *e = static_cast<QMouseEvent *>(event);
		int32_t button;
		switch (e->button()) {
		case Qt::LeftButton:
			button = MOUSE_LEFT;
			break;
		case Qt::MiddleButton:
			button = MOUSE_MIDDLE;
			break;
		case Qt::RightButton:
			button = MOUSE_RIGHT;
			break;
		default:
			return true;
		}
		if (event->type() == QEvent::MouseButtonPress)
			view->setFocus();
		obs_mouse_event m = {};
		m.modifiers = mouseModifiers(e);
		const bool up = event->type() == QEvent::MouseButtonRelease;
		const bool inside = toPage(e->position(), m.x, m.y);
		if (up || inside)
			obs_source_send_mouse_click(source, &m, button, up,
						    event->type() == QEvent::MouseButtonDblClick ? 2 : 1);
		return true;
	}
	case QEvent::MouseMove: {
		auto *e = static_cast<QMouseEvent *>(event);
		obs_mouse_event m = {};
		m.modifiers = mouseModifiers(e);
		const bool leave = !toPage(e->position(), m.x, m.y);
		obs_source_send_mouse_move(source, &m, leave);
		return true;
	}
	case QEvent::Leave: {
		obs_mouse_event m = {};
		obs_source_send_mouse_move(source, &m, true);
		return true;
	}
	case QEvent::Wheel: {
		auto *e = static_cast<QWheelEvent *>(event);
		obs_mouse_event m = {};
		m.modifiers = keyModifiers(e, true);
		const QPoint delta = e->pixelDelta().isNull() ? e->angleDelta() : e->pixelDelta();
		if (toPage(e->position(), m.x, m.y))
			obs_source_send_mouse_wheel(source, &m, delta.x(), delta.y());
		return true;
	}
	case QEvent::FocusIn:
	case QEvent::FocusOut:
		obs_source_send_focus(source, event->type() == QEvent::FocusIn);
		return false;
	case QEvent::KeyPress:
	case QEvent::KeyRelease: {
		auto *e = static_cast<QKeyEvent *>(event);
		const QByteArray text = e->text().toUtf8();
		obs_key_event k = {};
		k.modifiers = keyModifiers(e, false);
		k.text = const_cast<char *>(text.constData());
		k.native_modifiers = e->nativeModifiers();
		k.native_scancode = e->nativeScanCode();
		k.native_vkey = e->nativeVirtualKey();
		obs_source_send_key_click(source, &k, event->type() == QEvent::KeyRelease);
		return true;
	}
	default:
		return QDialog::eventFilter(watched, event);
	}
}

void BrowserInteract::navigate()
{
	QString url = address->text().trimmed();
	if (url.isEmpty())
		return;
	if (!url.contains(QLatin1String("://")))
		url.prepend(QStringLiteral("https://"));
	address->setText(url);
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "url", url.toUtf8().constData());
	obs_data_set_bool(settings, "is_local_file", false);
	obs_source_update(input->source, settings);
	view->setFocus();
}

void BrowserInteract::reload()
{
	OBSProperties props = obs_source_properties(input->source);
	if (obs_property_t *button = props ? obs_properties_get(props, "refreshnocache") : nullptr)
		obs_property_button_clicked(button, input->source);
	view->setFocus();
}
