#include "StingerDialog.hpp"

#include "DataBindingDialog.hpp"
#include "DataSource.hpp"
#include "Engine.hpp"
#include "Stinger.hpp"
#include "TitleAnim.hpp"
#include "VideoFrames.hpp"

#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <thread>

// A title opened for the preview (on a worker thread): its pictures and animations.
struct StingerTitle {
	QString file;
	QString error;
	Title::Document doc;
	std::unique_ptr<TitleAnim::Plan> plan;
	QVector<Title::Sprite> sprites;
	QVector<Title::Field> imageFields;
	double entrance = 0.0, exit = 0.0; // TransitionIn / Out, s

	// The title at `ms` of its run (in, then out). Worker thread.
	QImage at(int ms) const
	{
		QImage image(doc.size, QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);
		QPainter painter(&image);
		painter.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
		const double time = ms / 1000.0;
		const bool out = time >= entrance;
		for (const Title::Sprite &sprite : sprites) {
			const TitleAnim::Pose pose = plan->pose(sprite.object, sprite.box,
								out ? TitleAnim::Phase::Out : TitleAnim::Phase::In,
								out ? time - entrance : time, time);
			if (pose.opacity <= 0.002) {
				continue;
			}
			painter.save();
			painter.setOpacity(std::clamp(pose.opacity, 0.0, 1.0));
			painter.setWorldTransform(pose.inherited, true);
			const QRectF reference = pose.referenceBox.isEmpty() ? sprite.box : pose.referenceBox;
			const QPointF anchor(reference.left() + pose.ax * reference.width(),
					     reference.top() + pose.ay * reference.height());
			painter.translate(anchor + QPointF(pose.dx, pose.dy));
			painter.rotate(pose.rotate);
			painter.scale(pose.sx, pose.sy);
			painter.translate(-anchor);
			if (pose.clipping) {
				QPainterPath clip;
				clip.addPolygon(pose.clip);
				painter.setClipPath(clip, Qt::IntersectClip);
			}
			const QRectF wipe(sprite.origin.x() + pose.left * sprite.image.width(),
					  sprite.origin.y() + pose.top * sprite.image.height(),
					  (pose.right - pose.left) * sprite.image.width(),
					  (pose.bottom - pose.top) * sprite.image.height());
			painter.setClipRect(wipe, Qt::IntersectClip);
			painter.drawImage(sprite.origin, sprite.image);
			painter.restore();
		}
		return image;
	}
};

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

StingerDialog::StingerDialog(const QString &title, const StingerSettings &settings, QWidget *parent, Engine *engine_,
			     std::function<void(const StingerSettings &)> apply)
	: QDialog(parent),
	  engine(engine_),
	  applyChanges(std::move(apply)),
	  imageBindings(settings.bindings),
	  imageValues(settings.values),
	  frames(new VideoFrames(this)),
	  picture(new StingerPicture(this))
{
	setWindowTitle(title);
	auto *l = new QVBoxLayout(this);

	auto *fileRow = new QHBoxLayout;
	path = new QLineEdit(QDir::toNativeSeparators(settings.path), this);
	path->setMinimumWidth(360);
	auto *browse = new QPushButton(tr("Browse"), this);
	auto *remove = new QPushButton(tr("Remove"), this);
	remove->setEnabled(!settings.path.isEmpty());
	fileRow->addWidget(new QLabel(tr("Video / title"), this));
	fileRow->addWidget(path, 1);
	fileRow->addWidget(browse);
	fileRow->addWidget(remove);
	l->addLayout(fileRow);

	// A title's pictures: each can be another file, or come from a data source.
	imageFields = new QWidget(this);
	imageLayout = new QFormLayout(imageFields);
	imageFields->hide();
	l->addWidget(imageFields);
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

	auto *info = new QLabel(
		tr("Drag to the moment the video covers the whole screen: the picture underneath switches there. "
		   "Where the squares show, the video is transparent and the switch would be seen. "
		   "A title plays its TransitionIn, then its TransitionOut."),
		this);
	info->setWordWrap(true);
	l->addWidget(info);
	applyState = new QLabel(this);
	applyState->setWordWrap(true);
	applyState->hide();
	l->addWidget(applyState);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	if (applyChanges) {
		connect(buttons->addButton(QDialogButtonBox::Apply), &QPushButton::clicked, this,
			&StingerDialog::applyCurrentChanges);
	}
	l->addWidget(buttons);

	connect(browse, &QPushButton::clicked, this, [this, remove] {
		const QString start = path->text().isEmpty() ? QString() : QFileInfo(path->text()).absolutePath();
		const QString file = QFileDialog::getOpenFileName(
			this, tr("Stinger video or title"), start,
			tr("Videos and titles (*.webm *.mov *.mp4 *.mkv *.avi *.m4v *.mxf *.gtzip *.obstitle);;All files (*)"));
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
		if (file != this->settings().path || shownTitle) {
			return; // another one was chosen meanwhile
		}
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
		if (file == this->settings().path && !shownTitle) {
			picture->show(image);
		}
	});
	connect(buttons, &QDialogButtonBox::accepted, this, [this] {
		if (QFileInfo(this->settings().path).isFile())
			accept();
		else
			path->setFocus();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	// A picture tied to a data source: the preview follows it.
	if (engine) {
		connect(engine->dataSources(), &DataSources::sourceChanged, this, [this](DataSource *) {
			if (shownTitle && !imageBindings.isEmpty() &&
			    engine->resolvedStingerSettings(this->settings()).values != previewValues) {
				openVideo();
			}
		});
	}
	openVideo();
}

StingerSettings StingerDialog::settings() const
{
	StingerSettings s;
	s.path = QDir::fromNativeSeparators(path->text().trimmed());
	s.pointMs = point->value();
	s.values = imageValues;
	s.bindings = imageBindings;
	return s;
}

void StingerDialog::applyCurrentChanges()
{
	if (!applyChanges || !QFileInfo(settings().path).isFile()) {
		return;
	}
	applyChanges(settings());
	applyState->setText(tr("Applied: the stinger runs like this now."));
	applyState->show();
	if (auto *buttons = findChild<QDialogButtonBox *>()) {
		if (QPushButton *close = buttons->button(QDialogButtonBox::Cancel)) {
			close->setText(tr("Close"));
		}
	}
}

void StingerDialog::openVideo()
{
	shownTitle.reset();
	lengthMs = -1;
	for (QWidget *w : {static_cast<QWidget *>(slider), static_cast<QWidget *>(previous), static_cast<QWidget *>(next)})
		w->setEnabled(false);
	const QString file = settings().path;
	const bool newFile = openedFile != file;
	if (newFile && !openedFile.isEmpty()) {
		imageValues.clear(); // the pictures of the file before
		imageBindings.clear();
	}
	openedFile = file;
	picture->show({}, file.isEmpty() ? tr("Choose a video or a title with Browse.") : tr("Opening..."));
	point->setMaximum(60000);
	showPoint();
	if (Stinger::isTitle(file)) {
		openTitle(file, newFile);
		return;
	}
	while (imageLayout->rowCount()) {
		imageLayout->removeRow(0);
	}
	imageFields->hide();
	if (!file.isEmpty())
		frames->open(file);
}

// The title is read and drawn on a worker thread (a .gtzip can be large).
void StingerDialog::openTitle(const QString &file, bool newFile)
{
	previewValues = engine ? engine->resolvedStingerSettings(settings()).values : imageValues;
	const int load = ++titleLoads;
	QPointer<StingerDialog> self(this);
	std::thread([self, load, file, values = previewValues, newFile] {
		auto opened = std::make_shared<StingerTitle>();
		opened->file = file;
		if (Title::load(file, &opened->doc, &opened->error)) {
			opened->plan = std::make_unique<TitleAnim::Plan>(opened->doc);
			opened->sprites = Title::sprites(opened->doc, values, opened->plan->animated());
			for (const Title::Field &f : Title::fields(opened->doc)) {
				if (f.image) {
					opened->imageFields.push_back(f);
				}
			}
			opened->entrance = opened->plan->inLength();
			opened->exit = opened->plan->outLength();
		}
		QMetaObject::invokeMethod(
			qApp,
			[self, load, opened, newFile] {
				if (self && load == self->titleLoads && opened->file == self->settings().path) {
					self->titleOpened(opened, newFile);
				}
			},
			Qt::QueuedConnection);
	}).detach();
}

void StingerDialog::titleOpened(const std::shared_ptr<StingerTitle> &opened, bool newFile)
{
	while (imageLayout->rowCount()) {
		imageLayout->removeRow(0);
	}
	if (!opened->plan) {
		imageFields->hide();
		picture->show({}, opened->error);
		return;
	}
	shownTitle = opened;
	for (const Title::Field &field : opened->imageFields) {
		auto *row = new QWidget(imageFields);
		auto *layout = new QHBoxLayout(row);
		layout->setContentsMargins(0, 0, 0, 0);
		const bool bound = imageBindings.contains(field.name);
		auto *value = new QLineEdit(
			bound ? previewValues.value(field.name) : imageValues.value(field.name, field.value), row);
		value->setReadOnly(bound); // it comes from the data source
		layout->addWidget(value, 1);
		auto *browse = new QPushButton(tr("Picture..."), row);
		browse->setEnabled(!bound);
		layout->addWidget(browse);
		if (engine) {
			auto *data = new QPushButton(bound ? tr("Data Source: on") : tr("Data Source..."), row);
			layout->addWidget(data);
			connect(data, &QPushButton::clicked, this,
				[this, name = field.name] { editImageBinding(name); });
		}
		imageLayout->addRow(field.name, row);
		connect(value, &QLineEdit::editingFinished, this, [this, value, name = field.name] {
			if (!value->isModified()) {
				return;
			}
			value->setModified(false);
			imageValues[name] = value->text();
			QTimer::singleShot(0, this, [this] { openVideo(); });
		});
		connect(browse, &QPushButton::clicked, this, [this, name = field.name, value] {
			const QString file = QFileDialog::getOpenFileName(
				this, tr("Stinger picture"), value->text(),
				tr("Pictures (*.png *.jpg *.jpeg *.webp *.bmp *.gif);;All files (*)"));
			if (file.isEmpty()) {
				return;
			}
			imageValues[name] = file;
			QTimer::singleShot(0, this, [this] { openVideo(); });
		});
	}
	imageFields->setVisible(imageLayout->rowCount() > 0);
	lengthMs = std::max<qint64>(1, qint64(std::lround((opened->entrance + opened->exit) * 1000)));
	frameMs = 1000.0 / 60.0;
	{
		const QSignalBlocker block(slider);
		slider->setRange(0, int(lengthMs));
	}
	for (QWidget *w :
	     {static_cast<QWidget *>(slider), static_cast<QWidget *>(previous), static_cast<QWidget *>(next)}) {
		w->setEnabled(true);
	}
	point->setMaximum(int(lengthMs));
	if (newFile) {
		point->setValue(
			int(std::lround(opened->entrance * 1000))); // a new title: cut when its TransitionIn is done
	}
	showPoint();
}

void StingerDialog::editImageBinding(const QString &field)
{
	const QJsonObject json = imageBindings.value(field);
	TitleBinding initial;
	initial.source = json["source"].toString();
	initial.table = json["table"].toString();
	initial.column = json["column"].toString(QStringLiteral("Auto"));
	initial.format = json["format"].toString(QStringLiteral("{0}"));
	initial.row = json["row"].toInt(-1);
	DataBindingDialog dialog(engine, nullptr, field, this, &initial);
	if (dialog.exec() != QDialog::Accepted) {
		return;
	}
	const TitleBinding binding = dialog.binding();
	if (!binding.linked()) {
		imageBindings.remove(field);
	} else {
		imageBindings[field] = QJsonObject{{"source", binding.source},
						   {"table", binding.table},
						   {"column", binding.column},
						   {"format", binding.format},
						   {"row", binding.row}};
	}
	applyCurrentChanges(); // a stinger on air follows its data source too
	QTimer::singleShot(0, this, [this] { openVideo(); });
}

void StingerDialog::stepFrame(int direction)
{
	// Whole frames from the one shown; half a frame in, so rounding never lands on its neighbour.
	const double frame = std::floor((point->value() + 0.5) / frameMs) + direction;
	point->setValue(int(std::ceil(std::max(0.0, frame) * frameMs)));
}

// A title's picture at the cut point, drawn on a worker thread; while one is drawn, only the latest moment waits.
void StingerDialog::renderTitle()
{
	if (!shownTitle || rendering || renderWanted < 0) {
		return;
	}
	rendering = true;
	const int ms = renderWanted;
	renderWanted = -1;
	QPointer<StingerDialog> self(this);
	std::thread([self, shown = shownTitle, ms] {
		const QImage image = shown->at(ms);
		QMetaObject::invokeMethod(
			qApp,
			[self, shown, image] {
				if (!self) {
					return;
				}
				self->rendering = false;
				if (self->shownTitle == shown) {
					self->picture->show(image);
				}
				self->renderTitle();
			},
			Qt::QueuedConnection);
	}).detach();
}

void StingerDialog::showPoint()
{
	moment->setText(lengthMs > 0 ? tr("of %1 ms").arg(lengthMs) : QString());
	if (shownTitle) {
		renderWanted = point->value();
		renderTitle();
	} else if (lengthMs > 0) {
		frames->request(point->value());
	}
}
