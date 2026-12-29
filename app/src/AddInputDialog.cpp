#include "AddInputDialog.hpp"
#include "Widgets.hpp"

#include "Engine.hpp"
#include "PtzManager.hpp"
#include "FlowLayout.hpp"
#include "Icons.hpp"
#include "Ndi.hpp"
#include "Omt.hpp"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCollator>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <thread>

namespace {

constexpr int HistorySize = 20;
const char *LastPageKey = "addInput/lastPage";

QLabel *infoBar(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text, parent);
	label->setObjectName("info");
	label->setWordWrap(true); // a long text breaks into lines instead of widening the window
	return label;
}

// Picture of an NDI source: its live thumbnail (or a monitor until the first one arrives), with
// the NDI badge in the corner.
// The tile of a network source: its picture (or a monitor) with an NDI / OMT tag.
QIcon ndiTileIcon(const QImage &picture = {}, const QString &tag = QStringLiteral("NDI"))
{
	QPixmap pm(160, 90);
	pm.fill(picture.isNull() ? QColor(0x1B, 0x1D, 0x23) : QColor(Qt::black));
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	if (picture.isNull()) {
		Icons::icon(Icons::Glyph::Monitor, QColor(0x5A, 0x64, 0x70)).paint(&p, QRect(56, 20, 48, 48));
	} else {
		const QSize size = picture.size().scaled(pm.size(), Qt::KeepAspectRatio);
		p.drawImage(QRect(QPoint((pm.width() - size.width()) / 2, (pm.height() - size.height()) / 2), size),
			    picture);
	}
	p.fillRect(QRect(0, 76, 30, 14), Qt::white);
	QFont f = p.font();
	f.setPixelSize(10);
	f.setBold(true);
	p.setFont(f);
	p.setPen(Qt::black);
	p.drawText(QRect(0, 76, 30, 14), Qt::AlignCenter, tag);
	return QIcon(pm);
}

// A source tile: click selects, double-click selects and confirms.
class SourceTile : public QToolButton {
public:
	using QToolButton::QToolButton;
	std::function<void()> onDoubleClick;

protected:
	void mouseDoubleClickEvent(QMouseEvent *) override
	{
		setChecked(true);
		if (onDoubleClick)
			onDoubleClick();
	}
};

} // namespace

AddInputDialog::AddInputDialog(Engine *engine_, int page, QWidget *parent) : PageDialog(parent), engine(engine_)
{
	setWindowTitle(tr("Input Select"));
	resize(1090, 672);

	addPage(tr("Video"),
		filePage(Video, tr("Select the video or audio file to open."), QStringLiteral("video"),
			 tr("Videos and audio (*.mp4 *.mov *.mkv *.avi *.wmv *.webm *.ts *.mts *.m2ts *.mxf *.m4v *.mpg *.mpeg *.flv *.mp3 *.wav *.aac *.m4a *.flac *.ogg *.wma);;All (*)")),
		Icons::icon(Icons::Glyph::Video));
	addPage(tr("List"), listPage(), Icons::icon(Icons::Glyph::List));
	addPage(tr("Camera"), cameraPage(), Icons::icon(Icons::Glyph::Camera));
	addPage(Omt::Supported ? tr("NDI / OMT") : tr("NDI"), ndiPage(), Icons::icon(Icons::Glyph::Monitor));
	addPage(tr("Stream / SRT"), streamPage(), Icons::icon(Icons::Glyph::Stream)); // AddInputStream.cpp
	addPage(tr("IP Camera (RTSP)"), rtspPage(), Icons::icon(Icons::Glyph::Camera)); // AddInputRtsp.cpp
	addPage(tr("SRT PTZ Camera"), ptzPage(), Icons::icon(Icons::Glyph::Camera));         // AddInputPtz.cpp
	addPage(tr("Desktop Capture"), desktopPage(), Icons::icon(Icons::Glyph::Monitor)); // AddInputDesktop.cpp
	addPage(tr("Image"),
		filePage(Image, tr("This input is for a single picture, such as JPEG, PNG and BMP."), QStringLiteral("image"),
			 tr("Images (*.png *.jpg *.jpeg *.bmp *.gif *.tga *.webp *.tif *.tiff);;All (*)")),
		Icons::icon(Icons::Glyph::Image));
	addPage(tr("Photos"), photosPage(), Icons::icon(Icons::Glyph::Photos));
	addPage(tr("PowerPoint"),
		filePage(Slides,
			 tr("A presentation shown slide by slide. Change slides on the input, with shortcuts / "
			    "Stream Deck or from a phone (right-click the input > Copy Phone Control Link)."),
			 QStringLiteral("slides"),
			 tr("Presentations (*.pptx *.ppt *.pps *.ppsx *.odp *.key *.pdf);;All (*)")),
		Icons::icon(Icons::Glyph::Photos));
	addPage(tr("Colour"), colourPage(), Icons::icon(Icons::Glyph::Colour));
	addPage(tr("Audio Input"), audioInputPage(), Icons::icon(Icons::Glyph::Microphone)); // AddInputAudio.cpp
	addPage(tr("Audio"),
		filePage(AudioFile, tr("Select a sound file to play (MP3, WAV, AAC, FLAC...)."), QStringLiteral("audio"),
			 tr("Sound files (*.mp3 *.wav *.aac *.m4a *.flac *.ogg *.opus *.wma *.aif *.aiff *.ac3);;All (*)")),
		Icons::icon(Icons::Glyph::Speaker));
	addPage(tr("Title"), titlePage(), titleIcon()); // AddInputTitle.cpp
	addPage(tr("Web Browser"), browserPage(), Icons::icon(Icons::Glyph::Browser));
	addPage(tr("Video Call"), callPage(), Icons::icon(Icons::Glyph::Camera)); // AddInputCall.cpp
	addPage(tr("Raffle"), rafflePage(), Icons::icon(Icons::Glyph::Raffle)); // AddInputRaffle.cpp
	addPage(tr("obsMix Connect"), linkPage(), Icons::icon(Icons::Glyph::Stream)); // AddInputLink.cpp

	// Number / OK / Cancel.
	QHBoxLayout *l = footerLayout();
	l->addStretch(1);
	l->addWidget(new QLabel(tr("Number"), this));
	number = new QComboBox(this);
	// Inputs may come and go while this window is open: "last" stays last.
	auto fillNumbers = [this] {
		if (changeMode)
			return;
		const int chosen = number->currentIndex();
		const bool last = chosen == number->count() - 1;
		const int count = int(engine->inputs().size());
		number->clear();
		for (int i = 1; i <= count + 1; i++)
			number->addItem(QString::number(i), i);
		number->setCurrentIndex(last ? count : std::min(chosen, count));
	};
	fillNumbers();
	connect(engine, &Engine::inputsChanged, this, fillNumbers);
	l->addWidget(number);
	l->addSpacing(16);
	QPushButton *ok = addFooterButton(tr("OK"));
	QPushButton *cancel = addFooterButton(tr("Cancel"));
	ok->setDefault(true);
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

	connect(this, &PageDialog::pageChanged, this, &AddInputDialog::showPage);
	if (page < 0 || page >= PageCount)
		page = qBound(0, QSettings().value(LastPageKey).toInt(), PageCount - 1);
	setPage(page);
}

AddInputDialog::~AddInputDialog() = default;

void AddInputDialog::setChangeMode(int inputNumber)
{
	changeMode = true;
	setWindowTitle(tr("Change Input %1").arg(inputNumber));
	const int i = number->findData(inputNumber);
	if (i >= 0)
		number->setCurrentIndex(i);
	number->setEnabled(false);
}

int AddInputDialog::pageFor(int inputType)
{
	switch (InputType(inputType)) {
	case InputType::Video:
		return Video;
	case InputType::List:
		return List;
	case InputType::Camera:
		return Camera;
	case InputType::NDI:
	case InputType::OMT:
		return Ndi;
	case InputType::Stream:
		return Stream;
	case InputType::Rtsp:
		return Rtsp;
	case InputType::Screen:
	case InputType::Window:
		return Desktop;
	case InputType::Raffle:
		return Raffle;
	case InputType::Image:
		return Image;
	case InputType::Photos:
		return Photos;
	case InputType::Slides:
		return Slides;
	case InputType::Colour:
		return Colour;
	case InputType::AudioInput:
		return AudioInput;
	case InputType::Call:
		return Call;
	case InputType::Title:
		return Title;
	case InputType::Browser:
		return Browser;
	case InputType::Ptz:
		return Camera;
	case InputType::Output: // added from the arrow next to Add Input; nothing to change
		return Colour;
	}
	return Video;
}

QStringList AddInputDialog::history(const QString &key)
{
	return QSettings().value("addInput/history/" + key).toStringList();
}

void AddInputDialog::remember(const QString &key, const QString &value)
{
	QStringList list = history(key);
	list.removeAll(value);
	list.prepend(value);
	while (list.size() > HistorySize)
		list.removeLast();
	QSettings().setValue("addInput/history/" + key, list);
}

void AddInputDialog::showPage(int page)
{
	if (ndiPreviews && page != Ndi)
		ndiPreviews->setSources({}); // receive thumbnails only while they are seen
	QSettings().setValue(LastPageKey, page);
	if (onShow[page])
		onShow[page]();
}

void AddInputDialog::accept()
{
	QString problem;
	const int page = pages->currentIndex();
	const int wanted = number->currentData().toInt(); // before the new input changes the numbers
	Input *in = makers[page] ? makers[page](&problem) : nullptr;
	if (!in) {
		if (!problem.isEmpty())
			showMessage(this, windowTitle(), problem);
		return;
	}
	if (!changeMode && wanted != engine->numberOf(in))
		engine->moveInput(in, wanted);
	input = in;
	QDialog::accept();
}

// Video and Image: a path, Browse, and the files opened before (click picks, double-click opens).
// "Audio Visible in Mixer" (Video and List), ticked: unticked, the input has no channel in the Audio Mixer.
// Either way a new input's audio starts off (AudioEngine::addInput).
QCheckBox *AddInputDialog::audioInMixerBox(QWidget *parent)
{
	auto *box = new QCheckBox(tr("Audio Visible in Mixer"), parent);
	box->setChecked(true);
	return box;
}

QWidget *AddInputDialog::filePage(int page, const QString &info, const QString &historyKey, const QString &filter)
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(8);
	l->addWidget(infoBar(info, w));
	auto *row = new QHBoxLayout;
	auto *path = new QLineEdit(w);
	auto *browse = new QPushButton(tr("Browse"), w);
	row->addWidget(path, 1);
	row->addWidget(browse);
	l->addLayout(row);
	auto *recent = new QListWidget(w);
	const QIcon fileIcon = style()->standardIcon(QStyle::SP_FileIcon);
	for (const QString &file : history(historyKey))
		new QListWidgetItem(fileIcon, QDir::toNativeSeparators(file), recent);
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout;
	// Video: unticked, the input is added with no channel in the Audio Mixer (picture only).
	QCheckBox *inMixer = page == Video ? audioInMixerBox(w) : nullptr;
	if (inMixer)
		bottom->addWidget(inMixer);
	bottom->addStretch(1);
	auto *clear = new QPushButton(tr("Clear"), w);
	bottom->addWidget(clear);
	l->addLayout(bottom);

	connect(browse, &QPushButton::clicked, w, [this, path, filter] {
		const QString start = path->text().isEmpty() ? QString() : QFileInfo(path->text()).absolutePath();
		const QString file = QFileDialog::getOpenFileName(this, tr("Open"), start, filter);
		if (!file.isEmpty())
			path->setText(QDir::toNativeSeparators(file));
	});
	connect(recent, &QListWidget::currentTextChanged, path, &QLineEdit::setText);
	connect(recent, &QListWidget::itemDoubleClicked, this, [this, path](QListWidgetItem *item) {
		path->setText(item->text());
		accept();
	});
	connect(clear, &QPushButton::clicked, w, [recent, historyKey] {
		recent->clear();
		QSettings().remove("addInput/history/" + historyKey);
	});

	makers[page] = [this, path, historyKey, inMixer](QString *problem) -> Input * {
		const QString file = QDir::fromNativeSeparators(path->text().trimmed());
		if (file.isEmpty()) {
			*problem = tr("Choose a file (Browse).");
			return nullptr;
		}
		if (!QFileInfo(file).isFile()) {
			*problem = tr("File not found: %1").arg(QDir::toNativeSeparators(file));
			return nullptr;
		}
		Input *in = engine->addFileInput(file, !inMixer || inMixer->isChecked());
		if (!in)
			*problem = tr("Format not supported: %1").arg(QFileInfo(file).fileName());
		else
			remember(historyKey, file);
		return in;
	};
	return w;
}

// Photos: a folder (Browse), the folders opened before, and "Disable Thumbnails" (the SlideShow
// window then lists the names only: quicker for folders of many big photos).
QWidget *AddInputDialog::photosPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(8);
	l->addWidget(infoBar(tr("Select an entire folder of photos to display as a SlideShow."), w));
	auto *row = new QHBoxLayout;
	auto *path = new QLineEdit(w);
	auto *browse = new QPushButton(tr("Browse"), w);
	row->addWidget(path, 1);
	row->addWidget(browse);
	l->addLayout(row);
	auto *recent = new QListWidget(w);
	const QIcon folderIcon = style()->standardIcon(QStyle::SP_DirIcon);
	for (const QString &folder : history(QStringLiteral("photos")))
		new QListWidgetItem(folderIcon, QDir::toNativeSeparators(folder), recent);
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout;
	auto *noThumbnails = new QCheckBox(tr("Disable Thumbnails"), w);
	bottom->addWidget(noThumbnails);
	bottom->addStretch(1);
	auto *clear = new QPushButton(tr("Clear"), w);
	bottom->addWidget(clear);
	l->addLayout(bottom);

	connect(browse, &QPushButton::clicked, w, [this, path] {
		const QString folder = QFileDialog::getExistingDirectory(this, tr("Photos folder"), path->text());
		if (!folder.isEmpty())
			path->setText(QDir::toNativeSeparators(folder));
	});
	connect(recent, &QListWidget::currentTextChanged, path, &QLineEdit::setText);
	connect(recent, &QListWidget::itemDoubleClicked, this, [this, path](QListWidgetItem *item) {
		path->setText(item->text());
		accept();
	});
	connect(clear, &QPushButton::clicked, w, [recent] {
		recent->clear();
		QSettings().remove("addInput/history/photos");
	});

	makers[Photos] = [this, path, noThumbnails](QString *problem) -> Input * {
		const QString folder = QDir::fromNativeSeparators(path->text().trimmed());
		if (folder.isEmpty()) {
			*problem = tr("Choose a folder (Browse).");
			return nullptr;
		}
		if (!QFileInfo(folder).isDir()) {
			*problem = tr("Folder not found: %1").arg(QDir::toNativeSeparators(folder));
			return nullptr;
		}
		PhotoSettings settings;
		settings.thumbnails = !noThumbnails->isChecked();
		Input *in = engine->addPhotosInput(folder, settings);
		if (!in)
			*problem = tr("Could not create the Photos input.");
		else
			remember(QStringLiteral("photos"), folder);
		return in;
	};
	return w;
}

QWidget *AddInputDialog::listPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(8);
	l->addWidget(infoBar(tr("A List takes videos, audio, images and playlists (M3U)."), w));
	auto *files = new QListWidget(w);
	files->setSelectionMode(QAbstractItemView::ExtendedSelection);
	files->setDragDropMode(QAbstractItemView::InternalMove);
	l->addWidget(files, 1);
	auto *row = new QHBoxLayout;
	auto *add = new QPushButton(tr("Add"), w);
	auto *addFolder = new QPushButton(tr("Add Folder..."), w);
	auto *remove = new QPushButton(tr("Remove"), w);
	auto *clear = new QPushButton(tr("Clear"), w);
	auto *shuffle = new QPushButton(tr("Shuffle"), w);
	row->addWidget(add);
	row->addWidget(addFolder);
	row->addWidget(remove);
	row->addWidget(clear);
	row->addStretch(1);
	row->addWidget(shuffle);
	l->addLayout(row);
	auto *inMixer = audioInMixerBox(w);
	l->addWidget(inMixer);
	auto *syncNote = new QLabel(w);
	syncNote->setWordWrap(true);
	syncNote->hide();
	l->addWidget(syncNote);
	// A folder alone: the List follows it (new files come in by themselves). Files picked one by one: no.
	struct Source {
		QString folder;
		bool loose = false; // files added one by one too
	};
	auto source = std::make_shared<Source>();
	auto showSync = [source, syncNote] {
		const bool sync = !source->folder.isEmpty() && !source->loose;
		syncNote->setText(sync ? tr("Sync with Folder: new files in %1 come into the List by themselves.")
					       .arg(QDir::toNativeSeparators(source->folder))
				       : QString());
		syncNote->setVisible(sync);
	};
	connect(addFolder, &QPushButton::clicked, w, [this, files, source, showSync] {
		const QString folder = QFileDialog::getExistingDirectory(this, tr("Add a folder to the List"),
									 QSettings().value("addInput/listFolder").toString());
		if (folder.isEmpty())
			return;
		QSettings().setValue("addInput/listFolder", folder);
		if (source->folder.isEmpty() && files->count() == 0)
			source->folder = folder;
		else
			source->loose = true; // a second folder or files already there: a fixed List
		showSync();
		// Read on a worker thread (a network folder may be slow).
		QPointer<QListWidget> view(files);
		std::thread([view, folder] {
			QStringList found;
			for (const QFileInfo &entry : QDir(folder).entryInfoList(QDir::Files))
				if (Engine::isListFile(entry.fileName()))
					found << entry.absoluteFilePath();
			QCollator order;
			order.setNumericMode(true);
			order.setCaseSensitivity(Qt::CaseInsensitive);
			std::sort(found.begin(), found.end(), [&order](const QString &x, const QString &y) {
				return order.compare(QFileInfo(x).fileName(), QFileInfo(y).fileName()) < 0;
			});
			QMetaObject::invokeMethod(
				qApp,
				[view, found] {
					if (view)
						for (const QString &file : found)
							view->addItem(QDir::toNativeSeparators(file));
				},
				Qt::QueuedConnection);
		}).detach();
	});

	connect(add, &QPushButton::clicked, w, [this, files, source, showSync] {
		const QStringList chosen = QFileDialog::getOpenFileNames(
			this, tr("Add to the List"), QString(),
			tr("Videos, audio, images and lists (*.mp4 *.m4v *.mov *.mkv *.avi *.wmv *.flv *.webm *.ts *.mts *.m2ts *.mxf *.mpg *.mpeg *.vob *.3gp *.ogv *.dv *.mp3 *.wav *.aac *.m4a *.flac *.ogg *.opus *.wma *.aif *.aiff *.m3u *.m3u8 *.png *.jpg *.jpeg *.bmp *.gif *.tga *.webp *.tif *.tiff);;All (*)"));
		for (const QString &file : chosen)
			files->addItem(QDir::toNativeSeparators(file));
		if (!chosen.isEmpty()) {
			source->loose = true;
			showSync();
		}
	});
	connect(remove, &QPushButton::clicked, w, [files] { qDeleteAll(files->selectedItems()); });
	connect(clear, &QPushButton::clicked, w, [files, source, showSync] {
		files->clear();
		*source = Source();
		showSync();
	});
	connect(shuffle, &QPushButton::clicked, w, [files] {
		QStringList all;
		for (int i = 0; i < files->count(); i++)
			all << files->item(i)->text();
		std::shuffle(all.begin(), all.end(), *QRandomGenerator::global());
		files->clear();
		files->addItems(all);
	});

	makers[List] = [this, files, inMixer, source](QString *problem) -> Input * {
		QStringList all;
		for (int i = 0; i < files->count(); i++)
			all << QDir::fromNativeSeparators(files->item(i)->text());
		const bool sync = !source->folder.isEmpty() && !source->loose;
		// No files is fine: an empty List (black) whose items are added later in the List panel.
		Input *in = engine->addListInput(sync ? QFileInfo(source->folder).fileName() : tr("List"), all, inMixer->isChecked());
		if (!in)
			*problem = tr("Could not create the List.");
		else if (sync)
			engine->setListFolder(in, source->folder, true);
		return in;
	};
	return w;
}

QWidget *AddInputDialog::cameraPage()
{
	auto *w = new QWidget;
	auto *grid = new QGridLayout(w);
	grid->setContentsMargins(60, 12, 20, 12);
	grid->setHorizontalSpacing(14);
	grid->setVerticalSpacing(10);
	auto label = [w](const QString &text, bool bold = false) {
		auto *l = new QLabel(text, w);
		l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		if (bold)
			l->setStyleSheet("font-weight: bold;");
		return l;
	};
	auto *camera = new QComboBox(w);
	auto *resolution = new QComboBox(w);
	auto *frameRate = new QComboBox(w);
	auto *audio = new QComboBox(w);
	for (auto *c : {camera, resolution, frameRate, audio})
		c->setMinimumWidth(440);
	// While the drivers answer: the box greyed out, a spinner beside it.
	auto *listing = new Spinner(w), *reading = new Spinner(w);
	grid->addWidget(label(tr("Camera:"), true), 0, 0);
	grid->addWidget(camera, 0, 1);
	grid->addWidget(listing, 0, 2, Qt::AlignLeft | Qt::AlignVCenter);
	grid->addWidget(label(tr("Resolution:")), 1, 0);
	grid->addWidget(resolution, 1, 1);
	grid->addWidget(reading, 1, 2, Qt::AlignLeft | Qt::AlignVCenter);
	grid->addWidget(label(tr("Frame Rate:")), 2, 0);
	grid->addWidget(frameRate, 2, 1);
	grid->addWidget(label(tr("Audio:")), 3, 0);
	grid->addWidget(audio, 3, 1);
	auto *hint = new QLabel(w);
	hint->setObjectName("hint");
	grid->addWidget(hint, 4, 1);
	grid->setColumnStretch(3, 1);
	grid->setRowStretch(5, 1);

	// Nothing is opened until a device is chosen (asking a capture card for its modes opens it), and
	// every question to the drivers runs on a thread of its own: the window never freezes.
	const QString deviceDefault = tr("Device default");
	auto ids = std::make_shared<QStringList>(); // camera ids; the combo's item i + 1 (item 0 = None)
	auto asked = std::make_shared<int>(0);      // newer questions make older answers stale
	camera->addItem(tr("None"));
	resolution->addItem(deviceDefault);
	frameRate->addItem(deviceDefault, qint64(0));
	audio->addItem(tr("None (picture only)"), QString::fromLatin1(Engine::CameraNoAudio));
	audio->addItem(tr("The device's own audio"), QString::fromLatin1(Engine::CameraOwnAudio));
	audio->setCurrentIndex(1);
	auto deviceId = [camera, ids]() -> QString {
		const int i = camera->currentIndex() - 1;
		return i >= 0 && i < ids->size() ? ids->at(i) : QString();
	};

	auto fillRates = [this, w, resolution, frameRate, deviceId, asked, deviceDefault, reading] {
		frameRate->clear();
		frameRate->addItem(deviceDefault, qint64(0));
		const QString id = deviceId();
		if (id.isEmpty() || resolution->currentIndex() <= 0)
			return;
		const QString res = resolution->currentText();
		const int mine = ++*asked;
		frameRate->setEnabled(false);
		reading->start();
		engine->askDevices(
			w,
			[this, id, res]() -> QVariant {
				QVariantList out;
				for (const auto &[name, interval] : engine->cameraFrameRates(id, res))
					out << QVariant(QVariantList{name, interval});
				return out;
			},
			[frameRate, asked, mine, deviceDefault, reading](const QVariant &result) {
				if (mine != *asked)
					return;
				reading->stop();
				frameRate->setEnabled(true);
				frameRate->clear();
				frameRate->addItem(deviceDefault, qint64(0));
				for (const QVariant &v : result.toList())
					frameRate->addItem(v.toList().value(0).toString(), v.toList().value(1).toLongLong());
			});
	};
	auto fillResolutions = [this, w, resolution, frameRate, deviceId, asked, deviceDefault, fillRates, reading] {
		const QSignalBlocker block(resolution);
		resolution->clear();
		resolution->addItem(deviceDefault);
		frameRate->clear();
		frameRate->addItem(deviceDefault, qint64(0));
		const QString id = deviceId();
		resolution->setEnabled(false);
		frameRate->setEnabled(false);
		reading->stop();
		if (id.isEmpty())
			return;
		const int mine = ++*asked;
		reading->start();
		engine->askDevices(
			w, [this, id]() -> QVariant { return engine->cameraResolutions(id); },
			[resolution, frameRate, asked, mine, deviceDefault, fillRates, reading](const QVariant &result) {
				if (mine != *asked)
					return;
				reading->stop();
				resolution->setEnabled(true);
				frameRate->setEnabled(true);
				const QSignalBlocker block(resolution);
				resolution->clear();
				resolution->addItem(deviceDefault);
				resolution->addItems(result.toStringList());
				fillRates();
			});
	};
	resolution->setEnabled(false);
	frameRate->setEnabled(false);
	connect(camera, &QComboBox::currentIndexChanged, w, fillResolutions);
	connect(resolution, &QComboBox::currentIndexChanged, w, fillRates);

	// The device lists: asked once, when the page is first shown, in the background.
	auto listed = std::make_shared<bool>(false);
	onShow[Camera] = [this, w, camera, audio, ids, hint, listed, listing] {
		if (*listed)
			return;
		*listed = true;
		camera->setEnabled(false);
		audio->setEnabled(false);
		listing->start();
		hint->setText(tr("Looking for cameras and capture cards..."));
		engine->askDevices(
			w,
			[this]() -> QVariant {
				QStringList cameraIds, audioIds;
				const QStringList cameras = engine->cameraDevices(&cameraIds);
				const QStringList sounds = engine->cameraAudioDevices(&audioIds);
				return QVariantList{cameras, cameraIds, sounds, audioIds};
			},
			[this, camera, audio, ids, hint, listing](const QVariant &result) {
				listing->stop();
				camera->setEnabled(true);
				audio->setEnabled(true);
				camera->setFocus(); // greyed out it lost the focus: back where the operator starts
				const QVariantList r = result.toList();
				const QStringList names = r.value(0).toStringList();
				*ids = r.value(1).toStringList();
				{
					const QSignalBlocker block(camera);
					camera->addItems(names); // after "None": nothing is opened until one is chosen
				}
				// Change of a capture: the same device, its modes read now (it was let go).
				if (const qsizetype i = ids->indexOf(preferredCamera); !preferredCamera.isEmpty() && i >= 0)
					camera->setCurrentIndex(int(i) + 1);
				const QStringList sounds = r.value(2).toStringList(), soundIds = r.value(3).toStringList();
				for (int i = 0; i < sounds.size() && i < soundIds.size(); i++)
					audio->addItem(sounds[i], soundIds[i]);
				hint->setText(names.isEmpty() ? tr("No camera found.") : QString());
			});
	};

	makers[Camera] = [this, camera, resolution, frameRate, audio, deviceId](QString *problem) -> Input * {
		const QString id = deviceId();
		if (id.isEmpty()) {
			*problem = tr("Choose a camera or capture card.");
			return nullptr;
		}
		// The same camera / capture card opened twice freezes: point to the input that has it.
		if (const Input *used = engine->inputUsingCamera(id)) {
			*problem = tr("%1 is already open in input %2 (%3).").arg(camera->currentText()).arg(engine->numberText(used)).arg(used->name);
			return nullptr;
		}
		const QString res = resolution->currentIndex() > 0 ? resolution->currentText() : QString();
		Input *in = engine->addCameraInput(camera->currentText(), id, res, frameRate->currentData().toLongLong(),
						   audio->currentData().toString());
		if (!in)
			*problem = tr("Could not open the camera.");
		return in;
	};
	return w;
}

// "NDI / OMT / Desktop Capture" → Network: the sources found, grouped by machine.
QWidget *AddInputDialog::ndiPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(8, 8, 8, 10);
	l->setSpacing(8);
	auto *top = new QHBoxLayout;
	auto *network = new QPushButton(tr("Network"), w);
	network->setObjectName("tab");
	network->setEnabled(true);
	network->setFocusPolicy(Qt::NoFocus);
	top->addWidget(network);
	top->addStretch(1);
	// "NDI / OMT": which networks to list (both by default).
	auto *showNdi = new QPushButton(QStringLiteral("NDI"), w);
	auto *showOmt = new QPushButton(QStringLiteral("OMT"), w);
	for (QPushButton *b : {showNdi, showOmt}) {
		b->setCheckable(true);
		b->setChecked(true);
		b->setMinimumWidth(70);
		b->setVisible(Omt::Supported); // only NDI: nothing to choose
		top->addWidget(b);
	}
	top->addSpacing(12);
	l->addLayout(top);

	auto *scroll = new QScrollArea(w);
	scroll->setWidgetResizable(true);
	auto *content = new QWidget;
	auto *sections = new QVBoxLayout(content);
	sections->setContentsMargins(10, 6, 10, 6);
	sections->setSpacing(4);
	sections->addStretch(1);
	scroll->setWidget(content);
	l->addWidget(scroll, 1);
	auto *status = new QLabel(w);
	status->setObjectName("hint");
	l->addWidget(status);

	auto *options = new QHBoxLayout;
	auto *low = new QCheckBox(tr("Low Bandwidth Mode"), w);
	options->addWidget(low);
	options->addSpacing(30);
	options->addWidget(new QLabel(tr("Extra IPs:"), w));
	auto *ips = new QLineEdit(Ndi::extraIps(), w);
	ips->setPlaceholderText(tr("cameras on another network: 192.168.1.50, 10.0.0.7"));
	options->addWidget(ips, 1);
	l->addLayout(options);
	connect(ips, &QLineEdit::editingFinished, w, [ips] {
		Ndi::setExtraIps(ips->text());
		QSettings().setValue("ndi/extraIps", Ndi::extraIps());
	});

	auto *group = new QButtonGroup(w);
	group->setExclusive(true);
	auto selected = std::make_shared<QString>();
	connect(group, &QButtonGroup::buttonClicked, w,
		[selected](QAbstractButton *b) { *selected = b->property("source").toString(); });
	auto shown = std::make_shared<QStringList>();
	const QIcon tileIcon = ndiTileIcon();
	const QIcon omtTileIcon = ndiTileIcon({}, QStringLiteral("OMT"));
	// Last thumbnail of each source, and its tile (tiles are rebuilt when sources come and go).
	auto pictures = std::make_shared<QMap<QString, QIcon>>();
	auto tilesBySource = std::make_shared<QMap<QString, QPointer<SourceTile>>>();

	// Sources come and go on the network: rebuild when the list changes, keeping the selection.
	// OMT sources are kept with an "omt:" prefix (the same name can exist on both networks).
	auto refresh = [this, content, sections, group, selected, shown, status, tileIcon, omtTileIcon, pictures, tilesBySource,
			showNdi, showOmt] {
		const QStringList ndiFound = showNdi->isChecked() && Ndi::available() ? Ndi::sources() : QStringList();
		QStringList found = ndiFound;
		if (showOmt->isChecked() && Omt::available())
			for (const QString &s : Omt::sources())
				found << QStringLiteral("omt:") + s;
		status->setText(found.isEmpty() ? (Omt::Supported ? tr("Looking for NDI / OMT sources on the network...")
								  : tr("Looking for NDI sources on the network..."))
						: tr("%1 source(s) found").arg(found.size()));
		if (found == *shown)
			return;
		*shown = found;
		if (ndiPreviews)
			ndiPreviews->setSources(ndiFound);
		tilesBySource->clear();
		while (sections->count() > 1) {
			QLayoutItem *item = sections->takeAt(0);
			delete item->widget();
			delete item;
		}
		QMap<QString, QStringList> byMachine;
		for (const QString &key : found) {
			const QString source = key.startsWith(QLatin1String("omt:")) ? key.mid(4) : key;
			const qsizetype open = source.indexOf(QLatin1String(" ("));
			byMachine[open > 0 ? source.left(open) : source] << key;
		}
		int at = 0;
		for (auto it = byMachine.begin(); it != byMachine.end(); ++it) {
			auto *header = new QLabel(it.key(), content);
			header->setObjectName("machine");
			sections->insertWidget(at++, header);
			auto *tiles = new QWidget(content);
			auto *flow = new FlowLayout(tiles, 10);
			for (const QString &key : it.value()) {
				const bool omt = key.startsWith(QLatin1String("omt:"));
				const QString source = omt ? key.mid(4) : key;
				auto *tile = new SourceTile(tiles);
				tile->setObjectName("source");
				tile->setCheckable(true);
				tile->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
				tile->setIcon(pictures->value(key, omt ? omtTileIcon : tileIcon));
				(*tilesBySource)[key] = tile;
				tile->setIconSize(QSize(160, 90));
				const qsizetype open = source.indexOf(QLatin1Char('('));
				const qsizetype close = source.lastIndexOf(QLatin1Char(')'));
				const QString shortName = open >= 0 && close > open ? source.mid(open + 1, close - open - 1) : source;
				tile->setText(shortName);
				tile->setProperty("source", key);
				tile->setChecked(key == *selected);
				tile->onDoubleClick = [this, selected, key] {
					*selected = key;
					accept();
				};
				group->addButton(tile);
				flow->addWidget(tile);
			}
			sections->insertWidget(at++, tiles);
		}
		if (!found.contains(*selected))
			selected->clear();
	};
	auto *timer = new QTimer(w);
	timer->setInterval(1000);
	connect(timer, &QTimer::timeout, w, refresh);

	for (QPushButton *b : {showNdi, showOmt})
		connect(b, &QPushButton::toggled, w, refresh);
	onShow[Ndi] = [this, status, timer, refresh, scroll, pictures, tilesBySource, shown] {
		QString error, omtError;
		const bool ndiOk = Ndi::available(&error), omtOk = Omt::available(&omtError);
		if (!ndiOk && !omtOk) {
			status->setText(Omt::Supported ? error + QStringLiteral("  ") + omtError : error);
			scroll->setEnabled(false);
			return;
		}
		Omt::startDiscovery();
		if (!ndiOk) {
			refresh();
			timer->start();
			return;
		}
		Ndi::startDiscovery();
		if (!ndiPreviews) {
			// Pictures arrive on the previews thread; tiles are updated on the UI thread.
			ndiPreviews = std::make_unique<Ndi::Previews>([this, pictures, tilesBySource](
									      const QString &source, const QImage &picture) {
				QMetaObject::invokeMethod(
					this,
					[pictures, tilesBySource, source, picture] {
						const QIcon icon = ndiTileIcon(picture);
						(*pictures)[source] = icon;
						if (SourceTile *tile = tilesBySource->value(source))
							tile->setIcon(icon);
					},
					Qt::QueuedConnection);
			});
		}
		ndiPreviews->setSources(*shown);
		refresh();
		timer->start();
	};

	makers[Ndi] = [this, selected, low](QString *problem) -> Input * {
		if (selected->isEmpty()) {
			*problem = Omt::Supported ? tr("Choose an NDI or OMT source.") : tr("Choose an NDI source.");
			return nullptr;
		}
		const bool omt = selected->startsWith(QLatin1String("omt:"));
		Input *in = omt ? engine->addOmtInput(selected->mid(4)) : engine->addNdiInput(*selected, low->isChecked());
		if (!in)
			*problem = omt ? tr("Could not create the OMT input.") : tr("Could not create the NDI input.");
		else if (!omt)
			engine->ptz()->autoConnect(in); // a PTZ camera is ready to move at once
		return in;
	};
	return w;
}

QWidget *AddInputDialog::colourPage()
{
	auto *w = new QWidget;
	auto *grid = new QGridLayout(w);
	grid->setContentsMargins(60, 36, 20, 20);
	grid->setHorizontalSpacing(30);
	grid->setVerticalSpacing(22);
	auto *solid = new QRadioButton(tr("Colour"), w);
	auto *transparent = new QRadioButton(tr("Transparent"), w);
	solid->setChecked(true);
	auto colour = std::make_shared<QColor>(QSettings().value("addInput/colour", QColor(Qt::black)).value<QColor>());
	auto *swatch = new QPushButton(w);
	swatch->setObjectName("swatch");
	auto paintSwatch = [swatch, colour] {
		swatch->setStyleSheet(QStringLiteral("QPushButton#swatch { background: %1; border: 1px solid #565D6E; }")
					      .arg(colour->name()));
	};
	paintSwatch();
	auto *pick = new QPushButton(w);
	pick->setIcon(Icons::icon(Icons::Glyph::ColourBars));
	pick->setIconSize(QSize(18, 18));
	pick->setStyleSheet("min-width: 30px; max-width: 30px;");
	auto choose = [this, colour, paintSwatch, solid] {
		const QColor c = QColorDialog::getColor(*colour, this, tr("Colour"));
		if (!c.isValid())
			return;
		*colour = c;
		QSettings().setValue("addInput/colour", c);
		paintSwatch();
		solid->setChecked(true);
	};
	connect(swatch, &QPushButton::clicked, w, choose);
	connect(pick, &QPushButton::clicked, w, choose);
	grid->addWidget(solid, 0, 0);
	auto *pickers = new QHBoxLayout;
	pickers->setSpacing(10);
	pickers->addWidget(swatch);
	pickers->addWidget(pick);
	pickers->addStretch(1);
	grid->addLayout(pickers, 0, 1);
	grid->addWidget(transparent, 1, 0);
	grid->setColumnStretch(1, 1);
	grid->setRowStretch(2, 1);

	makers[Colour] = [this, colour, transparent](QString *problem) -> Input * {
		Input *in = engine->addColourInput(transparent->isChecked() ? QColor(0, 0, 0, 0) : *colour);
		if (!in)
			*problem = tr("Could not create the colour.");
		return in;
	};
	return w;
}

QWidget *AddInputDialog::browserPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(10, 8, 8, 10);
	l->setSpacing(8);
	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(10);
	auto right = [w](const QString &text) {
		auto *label = new QLabel(text, w);
		label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		return label;
	};
	auto *url = new QLineEdit(w);
	url->setPlaceholderText(QStringLiteral("https://"));
	auto *width = new QSpinBox(w);
	auto *height = new QSpinBox(w);
	for (auto *s : {width, height}) {
		s->setRange(16, 7680);
		s->setButtonSymbols(QAbstractSpinBox::NoButtons);
		s->setFixedWidth(140);
	}
	width->setValue(int(engine->baseWidth()));
	height->setValue(int(engine->baseHeight()));
	grid->addWidget(right(tr("URL")), 0, 0);
	grid->addWidget(url, 0, 1, 1, 3);
	grid->addWidget(right(tr("Width")), 1, 0);
	grid->addWidget(width, 1, 1);
	grid->addWidget(right(tr("Height")), 2, 0);
	grid->addWidget(height, 2, 1);
	auto *transparent = new QCheckBox(tr("Transparent Background"), w);
	grid->addWidget(transparent, 3, 1, 1, 2);
	grid->setColumnStretch(3, 1);
	l->addLayout(grid);

	auto *recent = new QListWidget(w);
	const QIcon pageIcon = style()->standardIcon(QStyle::SP_FileIcon);
	for (const QString &address : history(QStringLiteral("browser")))
		new QListWidgetItem(pageIcon, address, recent);
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout;
	bottom->addStretch(1);
	auto *clear = new QPushButton(tr("Clear"), w);
	bottom->addWidget(clear);
	l->addLayout(bottom);
	connect(recent, &QListWidget::currentTextChanged, url, &QLineEdit::setText);
	connect(recent, &QListWidget::itemDoubleClicked, this, [this, url](QListWidgetItem *item) {
		url->setText(item->text());
		accept();
	});
	connect(clear, &QPushButton::clicked, w, [recent] {
		recent->clear();
		QSettings().remove("addInput/history/browser");
	});
	onShow[Browser] = [url] { url->setFocus(); };

	makers[Browser] = [this, url, width, height, transparent](QString *problem) -> Input * {
		QString address = url->text().trimmed();
		if (address.isEmpty() || address == QLatin1String("https://")) {
			*problem = tr("Type the address (URL).");
			return nullptr;
		}
		if (!address.contains(QLatin1String("://")))
			address.prepend(QStringLiteral("https://"));
		Input *in = engine->addBrowserInput(address, width->value(), height->value(), transparent->isChecked());
		if (!in)
			*problem = tr("Could not create the browser.");
		else
			remember(QStringLiteral("browser"), address);
		return in;
	};
	return w;
}
