#include "InputSettingsDialog.hpp"
#include "Link.hpp"

#include <QGuiApplication>
#include <QScreen>

#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "VideoCall.hpp"
#include "SlidesWeb.hpp"
#include "Theme.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QJsonDocument>
#include <QFileDialog>
#include <QFileInfo>
#include <QAbstractSpinBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>

#include <memory>

namespace {

// What the input shows, in words ("Source" line).
QString sourceText(const Input *in)
{
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	switch (in->type) {
	case InputType::Video:
		return QDir::toNativeSeparators(QString::fromUtf8(obs_data_get_string(s, "local_file")));
	case InputType::Image:
	case InputType::Title:
		return QDir::toNativeSeparators(QString::fromUtf8(obs_data_get_string(s, "file")));
	case InputType::Browser:
		return obs_data_get_bool(s, "is_local_file")
			       ? QDir::toNativeSeparators(QString::fromUtf8(obs_data_get_string(s, "local_file")))
			       : QString::fromUtf8(obs_data_get_string(s, "url"));
	case InputType::NDI:
		return QString::fromUtf8(obs_data_get_string(s, "ndi_name"));
	case InputType::OMT:
		return QString::fromUtf8(obs_data_get_string(s, "omt_name"));
	case InputType::Screen:
	case InputType::Window:
		return in->name;
	case InputType::Raffle:
	case InputType::Output:
		return in->name;
	case InputType::Rtsp:
		return QStringLiteral("rtsp://%1:%2%3")
			.arg(QString::fromUtf8(obs_data_get_string(s, "rtsp_host")))
			.arg(obs_data_get_int(s, "rtsp_port"))
			.arg(QString::fromUtf8(obs_data_get_string(s, "rtsp_stream")));
	case InputType::AudioInput:
		return in->name;
	case InputType::Call:
		return VideoCall::guestLink(in->source);
	case InputType::List:
		return QObject::tr("%n item(s)", nullptr, int(in->list.size()));
	case InputType::Photos:
		return in->photos ? QDir::toNativeSeparators(in->photos->folder) : QString();
	case InputType::Slides:
		return in->photos ? QDir::toNativeSeparators(in->photos->deck) : QString();
	case InputType::Stream: {
		OBSDataAutoRelease srt = obs_data_get_obj(s, "obsmix_srt");
		const char *json = srt ? obs_data_get_json(srt) : nullptr;
		return json ? QStringLiteral("SRT ") + SrtSettings::fromJson(QJsonDocument::fromJson(json).object()).describe()
			    : QString::fromUtf8(obs_data_get_string(s, "input"));
	}
	case InputType::Camera:
	case InputType::Colour:
	case InputType::Ptz:
		break;
	}
	return in->name;
}

QString typeText(InputType type)
{
	switch (type) {
	case InputType::Camera:
		return QStringLiteral("Camera");
	case InputType::Video:
		return QStringLiteral("Video");
	case InputType::Image:
		return QStringLiteral("Image");
	case InputType::Colour:
		return QStringLiteral("Colour");
	case InputType::Browser:
		return QStringLiteral("Web Browser");
	case InputType::List:
		return QStringLiteral("List");
	case InputType::NDI:
		return QStringLiteral("NDI");
	case InputType::Title:
		return QStringLiteral("Title");
	case InputType::Photos:
		return QStringLiteral("Photos");
	case InputType::Stream:
		return QStringLiteral("Stream / SRT");
	case InputType::OMT:
		return QStringLiteral("OMT");
	case InputType::AudioInput:
		return QStringLiteral("Audio Input");
	case InputType::Call:
		return QStringLiteral("Video Call");
	case InputType::Ptz:
		return QStringLiteral("PTZ Position");
	case InputType::Rtsp:
		return QStringLiteral("IP Camera (RTSP)");
	case InputType::Screen:
		return QStringLiteral("Desktop Capture");
	case InputType::Window:
		return QStringLiteral("Window Capture");
	case InputType::Raffle:
		return QStringLiteral("Raffle");
	case InputType::Slides:
		return QStringLiteral("PowerPoint");
	case InputType::Output:
		return QStringLiteral("Output");
	}
	return {};
}

QColor colourOf(const Input *in)
{
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const uint32_t abgr = uint32_t(obs_data_get_int(s, "color"));
	return QColor(int(abgr & 0xFF), int((abgr >> 8) & 0xFF), int((abgr >> 16) & 0xFF), int(abgr >> 24));
}

} // namespace

InputSettingsDialog::InputSettingsDialog(Engine *engine_, Input *input_, const QStringList &categoryNames,
					 QWidget *parent)
	: PageDialog(parent),
	  engine(engine_),
	  input(input_)
{
	setWindowTitle(tr("Input Settings — %1  %2").arg(engine->numberText(input)).arg(input->name));
	resize(1100, 820);
	addPage(tr("General"), generalPage(categoryNames));
	addPage(tr("Colour Adjust"), colourAdjustPage());
	addPage(tr("Colour Key"), colourKeyPage());
	positionPageIndex = addPage(tr("Position"), positionPage());
	addPage(tr("Layers"), layersPage());
	addPage(tr("Triggers"), triggersPage());
	if (input->type == InputType::Camera)
		addPage(tr("Camera"), cameraPage());
	if (LinkManager::isLink(input))
		addPage(tr("obsMix Link"), linkPage());
	if (hasPtzPage(input)) {
		ptzPageIndex = addPage(tr("PTZ"), ptzPage()); // PTZ Control and PTZ Picture tabs
		// A larger window for a PTZ camera (its picture is the point of the page), within the screen.
		QScreen *on = parentWidget() ? parentWidget()->screen() : QGuiApplication::primaryScreen();
		const QRect room = on ? on->availableGeometry() : QRect(0, 0, 1400, 920);
		resize(std::min(1400, room.width() * 92 / 100), std::min(920, room.height() * 92 / 100));
	}

	footerLayout()->addStretch(1);
	QPushButton *close = addFooterButton(tr("Close"));
	close->setDefault(true);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	// The input can be closed while this window is open.
	connect(engine, &Engine::inputAboutToBeRemoved, this, [this](Input *removed) {
		if (removed == input) {
			refreshPosition = nullptr;
			refillLayerNames = nullptr;
			reject();
		}
	});
	setPage(0);
}

QWidget *InputSettingsDialog::generalPage(const QStringList &categoryNames)
{
	auto *page = new FormPage;

	auto *name = new QLineEdit(input->name, page);
	name->setMinimumWidth(430);
	connect(name, &QLineEdit::editingFinished, this, [this, name] {
		if (name->isModified()) {
			engine->renameInput(input, name->text());
			name->setModified(false);
		}
		setWindowTitle(tr("Input Settings — %1  %2").arg(engine->numberText(input)).arg(input->name));
	});
	page->addRow(tr("Name"), name, true);

	auto *category = new QComboBox(page);
	category->addItem(tr("None"), -1);
	for (int i = 0; i < 6; i++) {
		QPixmap swatch(14, 14);
		swatch.fill(Theme::CategoryColors[i]);
		const QString label = i < categoryNames.size() && !categoryNames[i].isEmpty() ? categoryNames[i]
											: tr("Category %1").arg(i + 1);
		category->addItem(QIcon(swatch), label, i);
	}
	category->setCurrentIndex(std::max(0, category->findData(input->category)));
	connect(category, &QComboBox::currentIndexChanged, this, [this, category](int i) {
		input->category = category->itemData(i).toInt();
		emit categoryChanged();
	});
	page->addRow(tr("Category"), category, true);
	page->addSpacing(12);

	// Source: what the input shows, and how to change it.
	auto *sourceRow = new QHBoxLayout;
	auto *source = new QLineEdit(sourceText(input), page);
	source->setReadOnly(true);
	source->setMinimumWidth(430);
	sourceRow->addWidget(source, 1);
	// "Change": another source for this input, keeping all its settings (Add Input opens).
	auto *change = new QPushButton(tr("Change"), page);
	connect(change, &QPushButton::clicked, this, [this] { emit changeRequested(input); });
	sourceRow->addWidget(change);
	if (input->type == InputType::List) {
		auto *edit = new QPushButton(tr("Edit Items"), page);
		connect(edit, &QPushButton::clicked, this, [this] { emit editListRequested(input); });
		sourceRow->addWidget(edit);
	} else if (input->type == InputType::Photos || input->type == InputType::Slides) {
		auto *slides = new QPushButton(tr("SlideShow Settings"), page);
		connect(slides, &QPushButton::clicked, this, [this] { emit slideShowRequested(input); });
		sourceRow->addWidget(slides);
	} else if (input->type == InputType::Raffle) {
		auto *raffle = new QPushButton(tr("Raffle Window"), page);
		connect(raffle, &QPushButton::clicked, this, [this] { emit raffleRequested(input); });
		sourceRow->addWidget(raffle);
	} else if (input->type == InputType::Title) {
		auto *edit = new QPushButton(tr("Title Editor"), page);
		connect(edit, &QPushButton::clicked, this, [this] { emit titleEditorRequested(input); });
		sourceRow->addWidget(edit);
	} else if (input->type == InputType::Browser) {
		auto *interact = new QPushButton(tr("Interact"), page);
		connect(interact, &QPushButton::clicked, this, [this] { emit interactRequested(input); });
		sourceRow->addWidget(interact);
	} else if (input->type == InputType::Colour) {
		auto *swatch = new QPushButton(page);
		swatch->setObjectName("swatch");
		auto paint = [swatch](const QColor &c) {
			swatch->setStyleSheet(QStringLiteral("QPushButton#swatch { background: %1; border: 1px solid #565D6E; }")
						      .arg(c.name()));
		};
		paint(colourOf(input));
		connect(swatch, &QPushButton::clicked, this, [this, paint] {
			const QColor c = QColorDialog::getColor(colourOf(input), this, tr("Colour"));
			if (!c.isValid())
				return;
			engine->setInputColour(input, c);
			paint(c);
		});
		source->setText(colourOf(input).alpha() == 0 ? tr("Transparent") : colourOf(input).name().toUpper());
		sourceRow->addWidget(swatch);
	}
	page->addRow(input->audioFile ? QStringLiteral("Audio") : typeText(input->type), sourceRow, true);
	if (input->type == InputType::Slides) {
		// The phone page (docs/37), already on this presentation: read it out or copy it to send.
		auto *phoneRow = new QHBoxLayout;
		auto *link = new QLineEdit(SlidesWeb::phoneLink(input->key), page);
		link->setReadOnly(true);
		phoneRow->addWidget(link, 1);
		auto *copy = new QPushButton(tr("Copy"), page);
		connect(copy, &QPushButton::clicked, this, [link, copy] {
			QGuiApplication::clipboard()->setText(link->text());
			copy->setText(tr("Copied"));
		});
		phoneRow->addWidget(copy);
		page->addRow(tr("Phone control"), phoneRow, true);
	}

	auto *resolution = new QLabel(page);
	auto showResolution = [this, resolution] {
		const uint32_t w = obs_source_get_width(input->source), h = obs_source_get_height(input->source);
		resolution->setText(w && h ? QStringLiteral("%1x%2").arg(w).arg(h) : tr("(no picture yet)"));
	};
	showResolution();
	page->addRow(tr("Resolution"), resolution);

	// Flip: the picture mirrored left-right and / or upside down (kept with its position, docs/16).
	{
		auto *flips = new QWidget(page);
		auto *fl = new QHBoxLayout(flips);
		fl->setContentsMargins(0, 0, 0, 0);
		fl->setSpacing(18);
		auto *flipH = new QCheckBox(tr("Flip Horizontal"), flips);
		auto *flipV = new QCheckBox(tr("Flip Vertical"), flips);
		const Placement now = engine->placement(input, 0);
		flipH->setChecked(now.flipH);
		flipV->setChecked(now.flipV);
		fl->addWidget(flipH);
		fl->addWidget(flipV);
		fl->addStretch(1);
		page->addRow(tr("Flip"), flips);
		auto apply = [this](bool horizontal, bool on) {
			Placement p = engine->placement(input, 0);
			(horizontal ? p.flipH : p.flipV) = on;
			engine->setPlacement(input, 0, p);
		};
		connect(flipH, &QCheckBox::toggled, this, [apply](bool on) { apply(true, on); });
		connect(flipV, &QCheckBox::toggled, this, [apply](bool on) { apply(false, on); });
	}

	// Background: a colour where the picture does not reach (a phone held upright) or is transparent.
	if (input->scene && input->type != InputType::Colour && (obs_source_get_output_flags(input->source) & OBS_SOURCE_VIDEO)) {
		auto *row = new QHBoxLayout;
		row->setSpacing(12);
		auto *fill = new QCheckBox(tr("Fill around the picture with a colour"), page);
		fill->setChecked(input->backColour.isValid());
		auto *swatch = new QPushButton(page);
		swatch->setObjectName("swatch");
		auto colour = std::make_shared<QColor>(input->backColour.isValid() ? input->backColour : QColor(Qt::black));
		auto paint = [swatch, colour] {
			swatch->setStyleSheet(QStringLiteral("QPushButton#swatch { background: %1; border: 1px solid #A3ABBA; }").arg(colour->name()));
		};
		paint();
		connect(fill, &QCheckBox::toggled, this, [this, colour](bool on) { engine->setBackColour(input, on ? *colour : QColor()); });
		connect(swatch, &QPushButton::clicked, this, [this, colour, paint, fill] {
			const QColor c = QColorDialog::getColor(*colour, this, tr("Background"));
			if (!c.isValid())
				return;
			*colour = c;
			paint();
			fill->setChecked(true); // choosing a colour is wanting it
			engine->setBackColour(input, c);
		});
		row->addWidget(fill);
		row->addWidget(swatch);
		row->addStretch(1);
		page->addRow(tr("Background"), row);
	}

	// Show Caption: the input's name in a rounded box at the bottom of its picture (docs/33).
	if (input->scene && (obs_source_get_output_flags(input->source) & OBS_SOURCE_VIDEO)) {
		auto *caption = new QCheckBox(tr("Show Caption (the input's name at the bottom of the picture)"), page);
		caption->setChecked(input->caption);
		connect(caption, &QCheckBox::toggled, this, [this](bool on) { engine->setCaption(input, on); });
		page->addRow(tr("Caption"), caption);
	}

	// Clone: an independent copy (own source, position and layers), right after this input.
	auto *clone = new QPushButton(tr("Clone Input"), page);
	clone->setStyleSheet(QStringLiteral(
		"QPushButton { background: #8B6CFF; color: #FFFFFF; border: none; border-radius: 6px; padding: 7px 22px;"
		" font-weight: 600; } QPushButton:hover { background: #A994FF; } QPushButton:pressed { background: #7458F0; }"));
	connect(clone, &QPushButton::clicked, this, [this] { emit cloneRequested(input); });
	auto *cloneRow = new QHBoxLayout;
	cloneRow->setContentsMargins(0, 0, 0, 0);
	cloneRow->addWidget(clone);
	cloneRow->addStretch(1);
	auto *cloneHolder = new QWidget(page);
	cloneHolder->setLayout(cloneRow);
	page->addField(cloneHolder);
	cloneHolder->setVisible(canClone(input->type));
	page->addSpacing(12);

	// Audio.
	if (input->hasTransport()) {
		auto option = [this, page](const QString &text, bool Input::*flag) {
			auto *box = new QCheckBox(text, page);
			box->setChecked(input->*flag);
			connect(box, &QCheckBox::toggled, this, [this, flag](bool on) { engine->setTransitionOption(input, flag, on); });
			page->addField(box);
		};
		option(tr("Automatically Play with Transition"), &Input::autoPlay);
		option(tr("Automatically Restart with Transition"), &Input::autoRestart);
		option(tr("Automatically Pause after Transition"), &Input::autoPause);
		page->addSpacing(8);
	}
	if (obs_source_get_output_flags(input->source) & OBS_SOURCE_AUDIO) {
		auto *audioSettings = new QPushButton(tr("Audio Settings"), page);
		connect(audioSettings, &QPushButton::clicked, this, [this] { emit audioSettingsRequested(input); });
		auto *row = new QHBoxLayout;
		row->addWidget(audioSettings);
		row->addStretch(1);
		auto *holder = new QWidget(page);
		holder->setLayout(row);
		row->setContentsMargins(0, 0, 0, 0);
		page->addField(holder);
	}
	return page;
}

bool InputSettingsDialog::hasPtzPage(const Input *input)
{
	switch (input->type) {
	case InputType::Camera:
	case InputType::NDI:
	case InputType::OMT:
	case InputType::Stream:
	case InputType::Rtsp:
		return true;
	default:
		return false;
	}
}

void InputSettingsDialog::showPtzPage()
{
	if (ptzPageIndex >= 0)
		setPage(ptzPageIndex);
}

void InputSettingsDialog::showLayer(int layer)
{
	setPage(positionPageIndex);
	positionLayer->setCurrentIndex(layer);
}

void InputSettingsDialog::keyPressEvent(QKeyEvent *event)
{
	const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
	QWidget *focus = focusWidget();
	if (enter && (qobject_cast<QAbstractSpinBox *>(focus) || qobject_cast<QLineEdit *>(focus))) {
		event->accept();
		return;
	}
	PageDialog::keyPressEvent(event);
}
