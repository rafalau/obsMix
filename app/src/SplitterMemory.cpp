#include "SplitterMemory.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QSettings>
#include <QSplitter>

#include <algorithm>

namespace {

class Keeper : public QObject {
public:
	Keeper(QSplitter *splitter, const QString &key) : QObject(splitter), splitter(splitter), key(key)
	{
		share = QSettings().value(key, -1.0).toDouble();
		splitter->installEventFilter(this);
		connect(splitter, &QSplitter::splitterMoved, this, [this] {
			// Only the operator's drag: the splitter also reports moves it makes itself (a pane's
			// minimum size while the window comes up), which are not a choice to keep.
			if (!(QGuiApplication::mouseButtons() & Qt::LeftButton))
				return;
			const QList<int> sizes = this->splitter->sizes();
			const int total = sizes.value(0) + sizes.value(1);
			if (sizes.size() != 2 || total <= 0)
				return;
			share = double(sizes[0]) / total;
			QSettings().setValue(this->key, share);
		});
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (watched == splitter && event->type() == QEvent::Resize)
			apply();
		return QObject::eventFilter(watched, event);
	}

private:
	void apply()
	{
		const QList<int> sizes = splitter->sizes();
		if (share <= 0 || share >= 1 || sizes.size() != 2)
			return;
		const int total = std::max(0, (splitter->orientation() == Qt::Vertical ? splitter->height() : splitter->width()) -
						      splitter->handleWidth());
		if (total <= 0)
			return;
		const int first = int(total * share + 0.5);
		splitter->setSizes({first, total - first}); // the panes' minimum sizes still win
	}

	QSplitter *splitter;
	QString key;
	double share = -1;
};

} // namespace

void SplitterMemory::keep(QSplitter *splitter, const QString &key)
{
	if (splitter)
		new Keeper(splitter, key);
}
