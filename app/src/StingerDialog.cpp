#include "StingerDialog.hpp"

#include "VideoFrames.hpp"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

// The video's picture at the cut point, over a checkerboard: where squares show, the switch would be seen.
class StingerPicture : public QWidget {
public:
	explicit StingerPicture(QWidget *parent) : QWidget(parent)
	{
		setMinimumSize(640, 360);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	}
	void show(const QImage &picture, const QString &message = {})
	{
		image = picture;
		text = message;
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), Qt::black);
		if (image.isNull()) {
			p.setPen(QColor(0x9A, 0xA3, 0xAF));
			p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, text);
			return;
		}
		const QSize size = image.size().scaled(this->size(), Qt::KeepAspectRatio);
		const QRect box(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size);
		p.setClipRect(box);
		constexpr int Square = 16;
		for (int y = box.top(), row = 0; y <= box.bottom(); y += Square, row++)
			for (int x = box.left(), column = 0; x <= box.right(); x += Square, column++)
				p.fillRect(x, y, Square, Square, (row + column) % 2 ? QColor(0xB8, 0xB8, 0xB8) : QColor(0x80, 0x80, 0x80));
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.drawImage(box, image);
	}

private:
	QImage image;
	QString text;
};

StingerDialog::StingerDialog(int slot, const StingerSettings &settings, QWidget *parent)
	: QDialog(parent), frames(new VideoFrames(this)), picture(new StingerPicture(this))
{
	setWindowTitle(tr("Stinger %1").arg(slot + 1));
	auto *l = new QVBoxLayout(this);

	auto *fileRow = new QHBoxLayout;
	path = new QLineEdit(QDir::toNativeSeparators(settings.path), this);
	path->setMinimumWidth(360);
	auto *browse = new QPushButton(tr("Browse"), this);
	auto *remove = new QPushButton(tr("Remove"), this);
	remove->setEnabled(!settings.path.isEmpty());
	fileRow->addWidget(new QLabel(tr("Video"), this));
	fileRow->addWidget(path, 1);
	fileRow->addWidget(browse);
	fileRow->addWidget(remove);
	l->addLayout(fileRow);

	l->addWidget(picture, 1);

	slider = new QSlider(Qt::Horizontal, this);
	l->addWidget(slider);
	auto *pointRow = new QHBoxLayout;
	point = new QSpinBox(this);
	point->setRange(0, 60000);
	point->setSuffix(tr(" ms"));
	point->setMinimumWidth(120);
	point->setValue(settings.pointMs);
	previous = new QPushButton(tr("Previous frame"), this);
	next = new QPushButton(tr("Next frame"), this);
	moment = new QLabel(this);
	pointRow->addWidget(new QLabel(tr("Cut at"), this));
	pointRow->addWidget(point);
	pointRow->addWidget(previous);
	pointRow->addWidget(next);
	pointRow->addWidget(moment);
	pointRow->addStretch(1);
	l->addLayout(pointRow);

	auto *info = new QLabel(tr("Drag to the moment the video covers the whole screen: the picture underneath switches there. "
				   "Where the squares show, the video is transparent and the switch would be seen."),
				this);
	info->setWordWrap(true);
	l->addWidget(info);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	l->addWidget(buttons);

	connect(browse, &QPushButton::clicked, this, [this, remove] {
		const QString start = path->text().isEmpty() ? QString() : QFileInfo(path->text()).absolutePath();
		const QString file = QFileDialog::getOpenFileName(this, tr("Stinger video"), start,
								  tr("Videos (*.webm *.mov *.mp4 *.mkv *.avi *.m4v *.mxf);;All files (*)"));
		if (file.isEmpty())
			return;
		path->setText(QDir::toNativeSeparators(file));
		remove->setEnabled(true);
		openVideo();
	});
	connect(path, &QLineEdit::editingFinished, this, [this] {
		if (path->isModified()) {
			path->setModified(false);
			openVideo();
		}
	});
	connect(remove, &QPushButton::clicked, this, [this] {
		removing = true;
		accept();
	});
	connect(slider, &QSlider::valueChanged, point, &QSpinBox::setValue);
	connect(point, &QSpinBox::valueChanged, this, [this](int ms) {
		const QSignalBlocker block(slider);
		slider->setValue(ms);
		showPoint();
	});
	connect(previous, &QPushButton::clicked, this, [this] { stepFrame(-1); });
	connect(next, &QPushButton::clicked, this, [this] { stepFrame(1); });
	connect(frames, &VideoFrames::opened, this, [this](const QString &file, qint64 length, double frame) {
		if (file != this->settings().path)
			return; // another one was chosen meanwhile
		lengthMs = length;
		frameMs = std::max(1.0, frame);
		const bool ok = length > 0;
		slider->setEnabled(ok);
		previous->setEnabled(ok);
		next->setEnabled(ok);
		if (!ok) {
			picture->show({}, tr("This video could not be read."));
			showPoint();
			return;
		}
		const int value = std::min(point->value(), int(length));
		{
			const QSignalBlocker block(slider);
			slider->setRange(0, int(length));
			slider->setSingleStep(std::max(1, int(std::lround(frameMs))));
			slider->setPageStep(std::max(1, int(std::lround(frameMs * 5))));
			slider->setValue(value);
		}
		const QSignalBlocker block(point);
		point->setRange(0, int(length));
		point->setSingleStep(1);
		point->setValue(value);
		showPoint();
	});
	connect(frames, &VideoFrames::frameReady, this, [this](const QString &file, qint64, const QImage &image) {
		if (file == this->settings().path)
			picture->show(image);
	});
	connect(buttons, &QDialogButtonBox::accepted, this, [this] {
		if (QFileInfo(this->settings().path).isFile())
			accept();
		else
			path->setFocus();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	openVideo();
}

StingerSettings StingerDialog::settings() const
{
	StingerSettings s;
	s.path = QDir::fromNativeSeparators(path->text().trimmed());
	s.pointMs = point->value();
	return s;
}

void StingerDialog::openVideo()
{
	lengthMs = -1;
	for (QWidget *w : {static_cast<QWidget *>(slider), static_cast<QWidget *>(previous), static_cast<QWidget *>(next)})
		w->setEnabled(false);
	const QString file = settings().path;
	picture->show({}, file.isEmpty() ? tr("Choose a video with Browse.") : tr("Opening..."));
	point->setMaximum(60000);
	showPoint();
	if (!file.isEmpty())
		frames->open(file);
}

void StingerDialog::stepFrame(int direction)
{
	// Whole frames from the one shown; half a frame in, so rounding never lands on its neighbour.
	const double frame = std::floor((point->value() + 0.5) / frameMs) + direction;
	point->setValue(int(std::ceil(std::max(0.0, frame) * frameMs)));
}

void StingerDialog::showPoint()
{
	moment->setText(lengthMs > 0 ? tr("of %1 ms").arg(lengthMs) : QString());
	if (lengthMs > 0)
		frames->request(point->value());
}
