#include "BigPreview.hpp"
#include "Placeholder.hpp"

#include "Engine.hpp"
#include "ObsDisplay.hpp"

#include <QEvent>
#include <QVBoxLayout>

BigPreview::BigPreview(QWidget *area_, QWidget *top_, QWidget *bottom_)
	: QWidget(area_), area(area_), top(top_), bottom(bottom_)
{
	setAttribute(Qt::WA_StyledBackground);
	setStyleSheet(QStringLiteral("BigPreview { background: #FFFFFF; }")); // the border
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(1, 1, 1, 1);
	display = new ObsDisplay(ObsDisplay::Mode::Source, this);
	layout->addWidget(display);
	connect(display, &ObsDisplay::clicked, this, &BigPreview::close);
	hide();
	area->installEventFilter(this);
}

void BigPreview::showInput(Input *input, uint32_t outputWidth, uint32_t outputHeight)
{
	shown = input;
	if (outputWidth && outputHeight)
		aspect = double(outputWidth) / double(outputHeight);
	display->setSource(input->sceneSource());
	display->setPlaceholder(int(Placeholder::kindOf(input)));
	place();
	show();
	raise();
}

void BigPreview::close()
{
	hide();
	display->setSource(nullptr);
	shown = nullptr;
}

bool BigPreview::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == area && event->type() == QEvent::Resize && isVisible())
		place();
	return QWidget::eventFilter(watched, event);
}

void BigPreview::place()
{
	// Between the bars, as large as fits in the output's aspect, centred.
	const int y0 = top->geometry().bottom() + 1;
	const int y1 = bottom->geometry().top();
	const QRect room(0, y0, area->width(), std::max(0, y1 - y0));
	int w = room.width();
	int h = int(w / aspect);
	if (h > room.height()) {
		h = room.height();
		w = int(h * aspect);
	}
	setGeometry(room.x() + (room.width() - w) / 2, room.y() + (room.height() - h) / 2, w, h);
}
