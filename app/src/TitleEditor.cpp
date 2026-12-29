#include "TitleEditor.hpp"

#include "DataBindingDialog.hpp"
#include "DataSource.hpp"
#include "DataSourcesWindow.hpp"
#include "Engine.hpp"
#include "Icons.hpp"
#include "TitleSource.hpp"
#include "PageDialog.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QFontComboBox>
#include <QDoubleSpinBox>
#include <QJsonDocument>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QMenu>
#include <QRadioButton>
#include <QTimeEdit>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QButtonGroup>
#include <QFrame>
#include <QPainter>
#include <QVBoxLayout>
#include <algorithm>

namespace {

// The component's own name: "Headline" for the field "Headline.Text" (our titles are JSON
// components; the ".Text" / ".Source" part is only how the field is addressed).
QString displayName(const QString &field)
{
	const int dot = int(field.lastIndexOf(QLatin1Char('.')));
	return dot > 0 ? field.left(dot) : field;
}

const char *EditorStyle = R"(
QPushButton#live { background: #2A2E37; color: #A3ABBA; border: 1px solid #4A5163; border-radius: 6px;
	font-weight: 600; min-height: 34px; }
QPushButton#live:checked { background: #1F7A35; color: #FFFFFF; border-color: #2A9A47; }
QStackedWidget#pages QPlainTextEdit { background: #1B1D23; color: #FFFFFF; border: 1px solid #4A5163;
	border-radius: 6px; padding: 6px; font-size: 14pt; selection-background-color: #8B6CFF; }
QStackedWidget#pages QPlainTextEdit:focus { border-color: #8B6CFF; }
QStackedWidget#pages QLabel#fieldName { font-size: 12pt; font-weight: 600; color: #FFFFFF; }
QStackedWidget#pages QPushButton#link { background: #8B6CFF; color: #FFFFFF; border: none; font-weight: 600; }
QStackedWidget#pages QPushButton#link:hover { background: #A994FF; }
QStackedWidget#pages QPushButton#link:disabled { background: #2A2E37; color: #6A7285; }
)";

// Date / time of a field: a format with a live example.
bool editClock(QWidget *parent, TitleBinding *b)
{
	QDialog d(parent);
	d.setWindowTitle(QObject::tr("Date / Time"));
	auto *form = new QFormLayout(&d);
	auto *format = new QComboBox(&d);
	format->setEditable(true);
	format->addItems({"HH:mm:ss", "HH:mm", "dd/MM/yyyy", "dd/MM/yyyy HH:mm", "dd/MM/yyyy HH:mm:ss", "dddd, d 'de' MMMM",
			  "dddd, d 'de' MMMM, HH:mm:ss", "hh:mm AP"});
	format->setCurrentText(b->kind == TitleBinding::Kind::Clock ? b->timeFormat : QStringLiteral("HH:mm:ss"));
	// Language of month and weekday names; the first entry follows the system.
	auto *language = new QComboBox(&d);
	language->addItem(QObject::tr("System (%1)").arg(QLocale::system().nativeLanguageName()), QString());
	for (const char *name : {"pt_BR", "pt_PT", "en_US", "en_GB", "es_ES", "es_AR", "fr_FR", "it_IT", "de_DE"}) {
		const QLocale l(QString::fromLatin1(name));
		language->addItem(QStringLiteral("%1 (%2)").arg(l.nativeLanguageName(), l.nativeTerritoryName()),
				  QString::fromLatin1(name));
	}
	if (b->kind == TitleBinding::Kind::Clock && !b->language.isEmpty()) {
		int i = language->findData(b->language);
		if (i < 0) {
			language->addItem(b->language, b->language);
			i = language->count() - 1;
		}
		language->setCurrentIndex(i);
	}
	auto *example = new QLabel(&d);
	auto showExample = [format, language, example] {
		const QString code = language->currentData().toString();
		example->setText((code.isEmpty() ? QLocale::system() : QLocale(code))
					 .toString(QDateTime::currentDateTime(), format->currentText()));
	};
	showExample();
	QObject::connect(format, &QComboBox::currentTextChanged, &d, showExample);
	QObject::connect(language, &QComboBox::currentIndexChanged, &d, showExample);
	auto *help = new QLabel(QObject::tr("dd day, MM month, yyyy year, HH hours, mm minutes, ss seconds, dddd weekday"), &d);
	help->setWordWrap(true);
	form->addRow(QObject::tr("Format:"), format);
	form->addRow(QObject::tr("Language:"), language);
	form->addRow(QObject::tr("Now:"), example);
	form->addRow(help);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
	form->addRow(buttons);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	if (d.exec() != QDialog::Accepted)
		return false;
	*b = TitleBinding();
	b->kind = TitleBinding::Kind::Clock;
	b->timeFormat = format->currentText();
	b->language = language->currentData().toString();
	return true;
}

// Countdown of a field: a duration, or to a time of day; how it is shown; counting up instead.
bool editCountdown(QWidget *parent, TitleBinding *b)
{
	const bool was = b->kind == TitleBinding::Kind::Countdown;
	QDialog d(parent);
	d.setWindowTitle(QObject::tr("Countdown"));
	auto *form = new QFormLayout(&d);
	auto *byDuration = new QRadioButton(QObject::tr("Duration"), &d);
	auto *duration = new QTimeEdit(&d);
	duration->setDisplayFormat(QStringLiteral("HH:mm:ss"));
	duration->setTime(QTime(0, 0).addMSecs(int(was ? b->durationMs : 5 * 60 * 1000)));
	auto *byTime = new QRadioButton(QObject::tr("Until the time"), &d);
	auto *stop = new QTimeEdit(&d);
	stop->setDisplayFormat(QStringLiteral("HH:mm:ss"));
	const QTime stopTime = was ? QTime::fromString(b->stopTime, QStringLiteral("HH:mm:ss")) : QTime();
	stop->setTime(stopTime.isValid() ? stopTime : QTime::currentTime().addSecs(15 * 60));
	(was && !b->stopTime.isEmpty() ? byTime : byDuration)->setChecked(true);
	auto *format = new QComboBox(&d);
	format->addItems({"HH:mm:ss", "mm:ss", "ss"});
	format->setCurrentText(was ? b->timeFormat : QStringLiteral("mm:ss"));
	auto *up = new QCheckBox(QObject::tr("Count up (from 00:00 to the duration)"), &d);
	up->setChecked(was && b->countUp);
	form->addRow(byDuration, duration);
	form->addRow(byTime, stop);
	form->addRow(QObject::tr("Display:"), format);
	form->addRow(up);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
	form->addRow(buttons);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	if (d.exec() != QDialog::Accepted)
		return false;
	*b = TitleBinding();
	b->kind = TitleBinding::Kind::Countdown;
	b->durationMs = QTime(0, 0).msecsTo(duration->time());
	b->stopTime = byTime->isChecked() ? stop->time().toString(QStringLiteral("HH:mm:ss")) : QString();
	b->timeFormat = format->currentText();
	b->countUp = up->isChecked();
	return true;
}

} // namespace

TitleEditor::TitleEditor(Engine *engine_, Input *input_, QWidget *parent)
	: QDialog(parent), engine(engine_), input(input_)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("Title Editor: %1").arg(input->name));
	setStyleSheet(QString::fromLatin1(PageDialog::styleSheet()) + QString::fromLatin1(EditorStyle));
	resize(980, 600);

	// Left: the fields, Live at the bottom.
	auto *left = new QWidget(this);
	left->setFixedWidth(250);
	left->setObjectName("menuColumn");
	left->setStyleSheet(QStringLiteral("QWidget#menuColumn { background: #1B1D23; border-right: 1px solid #2C3039; }"));
	left->setAttribute(Qt::WA_StyledBackground);
	auto *ll = new QVBoxLayout(left);
	ll->setContentsMargins(0, 0, 0, 10);
	ll->setSpacing(8);
	fieldList = new QListWidget(left);
	fieldList->setIconSize(QSize(16, 16));
	fieldList->setObjectName("menu");
	fieldList->setFocusPolicy(Qt::NoFocus);
	ll->addWidget(fieldList, 1);
	live = new QPushButton(tr("Live"), left);
	live->setObjectName("live");
	live->setCheckable(true);
	live->setChecked(true);
	auto *liveRow = new QHBoxLayout;
	liveRow->setContentsMargins(10, 0, 10, 0);
	liveRow->addWidget(live);
	ll->addLayout(liveRow);

	// Right: the selected field's editor, then the presets.
	auto *pages = new QStackedWidget(this);
	pages->setObjectName("pages");
	auto *page = new QWidget;
	pages->addWidget(page);
	auto *pl = new QVBoxLayout(page);
	pl->setContentsMargins(20, 16, 20, 16);
	pl->setSpacing(10);
	heading = new QLabel(page);
	heading->setObjectName("fieldName");
	auto *headingRow = new QHBoxLayout;
	headingRow->addWidget(heading, 1);
	// Two different things, so two different looks: the window that manages the data sources
	// (grey), and what fills THIS field (blue): a data source column, the date / time, a countdown.
	auto *dataSourcesButton = new QPushButton(tr("Edit Data Sources…"), page);
	dataButton = new QPushButton(tr("Link Field"), page);
	dataButton->setObjectName("link");
	auto *linkMenu = new QMenu(dataButton);
	linkMenu->addAction(tr("Data Source Column…"), this, &TitleEditor::editBinding);
	linkMenu->addAction(tr("Date / Time…"), this, [this] { editTimeBinding(false); });
	linkMenu->addAction(tr("Countdown…"), this, [this] { editTimeBinding(true); });
	linkMenu->addSeparator();
	unlinkAction = linkMenu->addAction(tr("Unlink (type the text)"), this, [this] {
		if (current < 0 || !input)
			return;
		engine->setTitleBinding(input, fields[current].name, TitleBinding());
		shownRow = -1;
		selectField(current);
	});
	dataButton->setMenu(linkMenu);
	headingRow->addWidget(dataSourcesButton);
	headingRow->addWidget(dataButton);
	pl->addLayout(headingRow);
	boundNote = new QLabel(page);
	boundNote->setObjectName("hint");
	boundNote->setWordWrap(true);
	pl->addWidget(boundNote);
	// The text's own look on this input (font, size, bold, italic, colour, alignment): the title file stays as it
	// is. One row, as in a word processor: font and size, then the format buttons grouped in two strips.
	styleRow = new QWidget(page);
	styleRow->setObjectName(QStringLiteral("textStyle"));
	styleRow->hide();
	styleRow->setStyleSheet(QStringLiteral(
		"QFrame#strip { background: #1B1E25; border: 1px solid #3F4554; border-radius: 6px; }"
		"QFrame#strip QToolButton { background: transparent; border: none; border-radius: 4px; padding: 0; }"
		"QFrame#strip QToolButton:hover { background: #343945; }"
		"QFrame#strip QToolButton:checked { background: #5B45C9; }"
		"QFrame#strip QToolButton:checked:hover { background: #6A55D6; }"
		"QToolButton#plain { background: transparent; border: none; color: #9AA5B1; padding: 4px 8px; border-radius: 4px; }"
		"QToolButton#plain:hover { background: #343945; color: #FFFFFF; }"));
	auto *styleLayout = new QHBoxLayout(styleRow);
	styleLayout->setContentsMargins(0, 0, 0, 0);
	styleLayout->setSpacing(8);
	fontFamily = new QFontComboBox(styleRow);
	fontFamily->setMinimumWidth(160);
	fontSize = new QDoubleSpinBox(styleRow);
	fontSize->setRange(1, 2000);
	fontSize->setDecimals(0);
	fontSize->setSuffix(QStringLiteral(" px"));
	fontSize->setKeyboardTracking(false);
	fontSize->setFixedWidth(96);
	auto strip = [this] {
		auto *frame = new QFrame(styleRow);
		frame->setObjectName(QStringLiteral("strip"));
		auto *l = new QHBoxLayout(frame);
		l->setContentsMargins(3, 3, 3, 3);
		l->setSpacing(2);
		return frame;
	};
	auto iconButton = [](QFrame *in, Icons::Glyph glyph) {
		auto *b = new QToolButton(in);
		b->setIcon(Icons::icon(glyph));
		b->setIconSize(QSize(18, 18));
		b->setFixedSize(32, 30);
		b->setFocusPolicy(Qt::NoFocus);
		b->setCursor(Qt::PointingHandCursor);
		in->layout()->addWidget(b);
		return b;
	};
	QFrame *format = strip();
	fontBold = iconButton(format, Icons::Glyph::Bold);
	fontItalic = iconButton(format, Icons::Glyph::Italic);
	fontBold->setCheckable(true);
	fontItalic->setCheckable(true);
	fontColor = iconButton(format, Icons::Glyph::TextColour);
	QFrame *aligns = strip();
	fontAlign = new QButtonGroup(styleRow);
	fontAlign->setExclusive(true);
	const std::pair<Icons::Glyph, Qt::Alignment> alignButtons[] = {{Icons::Glyph::AlignLeft, Qt::AlignLeft},
								      {Icons::Glyph::AlignCentre, Qt::AlignHCenter},
								      {Icons::Glyph::AlignRight, Qt::AlignRight},
								      {Icons::Glyph::AlignJustify, Qt::AlignJustify}};
	for (const auto &[glyph, align] : alignButtons) {
		QToolButton *b = iconButton(aligns, glyph);
		b->setCheckable(true);
		fontAlign->addButton(b, int(align));
	}
	auto *defaultStyle = new QToolButton(styleRow);
	defaultStyle->setObjectName(QStringLiteral("plain"));
	defaultStyle->setText(tr("As designed"));
	defaultStyle->setIcon(Icons::icon(Icons::Glyph::Undo, QColor(0x9A, 0xA5, 0xB1)));
	defaultStyle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	defaultStyle->setFocusPolicy(Qt::NoFocus);
	defaultStyle->setCursor(Qt::PointingHandCursor);
	styleLayout->addWidget(fontFamily, 1);
	styleLayout->addWidget(fontSize);
	styleLayout->addWidget(format);
	styleLayout->addWidget(aligns);
	styleLayout->addWidget(defaultStyle);
	pl->addWidget(styleRow);
	connect(fontFamily, &QFontComboBox::currentFontChanged, this,
		[this](const QFont &font) { changeTextStyle(QStringLiteral("family"), font.family()); });
	connect(fontSize, &QDoubleSpinBox::valueChanged, this,
		[this](double size) { changeTextStyle(QStringLiteral("size"), size); });
	connect(fontBold, &QToolButton::toggled, this,
		[this](bool bold) { changeTextStyle(QStringLiteral("weight"), bold ? 700 : 400); });
	connect(fontItalic, &QToolButton::toggled, this,
		[this](bool italic) { changeTextStyle(QStringLiteral("italic"), italic); });
	connect(fontAlign, &QButtonGroup::idClicked, this, [this](int align) { changeTextStyle(QStringLiteral("align"), align); });
	connect(fontColor, &QToolButton::clicked, this, [this] {
		const QColor color = QColorDialog::getColor(
			fontColor->property("textColor").value<QColor>(), this, tr("Text colour"),
			QColorDialog::ShowAlphaChannel | QColorDialog::DontUseNativeDialog);
		if (color.isValid()) {
			changeTextStyle(QStringLiteral("color"), color.name(QColor::HexArgb));
		}
	});
	connect(defaultStyle, &QToolButton::clicked, this, [this] { changeTextStyle(QString(), QJsonValue()); });
	// A countdown field: run it from here.
	countdownRow = new QWidget(page);
	auto *cr = new QHBoxLayout(countdownRow);
	cr->setContentsMargins(0, 0, 0, 0);
	auto *start = new QPushButton(tr("Start"), countdownRow);
	auto *pause = new QPushButton(tr("Pause"), countdownRow);
	auto *reset = new QPushButton(tr("Reset"), countdownRow);
	cr->addWidget(start);
	cr->addWidget(pause);
	cr->addWidget(reset);
	cr->addStretch(1);
	pl->addWidget(countdownRow);
	connect(start, &QPushButton::clicked, this, [this] { if (current >= 0) engine->countdownStart(input, fields[current].name); });
	connect(pause, &QPushButton::clicked, this, [this] { if (current >= 0) engine->countdownPause(input, fields[current].name); });
	connect(reset, &QPushButton::clicked, this, [this] { if (current >= 0) engine->countdownReset(input, fields[current].name); });
	connect(dataSourcesButton, &QPushButton::clicked, this,
		[this] { DataSourcesWindow::showWindow(engine->dataSources(), parentWidget()); });
	// A clock / countdown field shows its value as it changes (the editor is read-only then).
	auto *timeRefresh = new QTimer(this);
	timeRefresh->setInterval(500);
	connect(timeRefresh, &QTimer::timeout, this, [this] {
		if (!input || current < 0 || current >= fields.size())
			return;
		const TitleBinding b = engine->titleBindings(input).value(fields[current].name);
		if (b.kind != TitleBinding::Kind::Data) {
			const QString value = currentValue(fields[current]);
			if (textEdit->toPlainText() != value) {
				loading = true;
				textEdit->setPlainText(value);
				loading = false;
			}
		}
	});
	connect(timeRefresh, &QTimer::timeout, this, &TitleEditor::updateSavePreset); // changed from outside (API, scripts)
	timeRefresh->start();
	// A bound field shows the data as it changes.
	connect(engine->dataSources(), &DataSources::sourceChanged, this, [this] { QTimer::singleShot(0, this, [this] { selectField(current); }); });
	connect(engine->dataSources(), &DataSources::listChanged, this, [this] { selectField(current); });
	editors = new QStackedWidget(page);
	textEdit = new QPlainTextEdit(editors);
	editors->addWidget(textEdit);
	auto *imagePage = new QWidget(editors);
	auto *il = new QHBoxLayout(imagePage);
	il->setContentsMargins(0, 0, 0, 0);
	imagePath = new QLineEdit(imagePage);
	imagePath->setReadOnly(true);
	auto *browse = new QPushButton(tr("Browse"), imagePage);
	auto *original = new QPushButton(tr("Default"), imagePage);
	il->addWidget(imagePath, 1);
	il->addWidget(browse);
	il->addWidget(original);
	auto *imageHolder = new QWidget(editors);
	auto *ih = new QVBoxLayout(imageHolder);
	ih->setContentsMargins(0, 0, 0, 0);
	ih->addWidget(imagePage);
	ih->addStretch(1);
	editors->addWidget(imageHolder);
	pl->addWidget(editors, 3);

	auto *presetsRow = new QHBoxLayout;
	auto *presetsLabel = new QLabel(tr("Presets"), page);
	presetsLabel->setObjectName("heading");
	auto *add = new QPushButton(page);
	auto *remove = new QPushButton(page);
	add->setObjectName("addPreset");
	add->setIcon(Icons::icon(Icons::Glyph::Plus));
	remove->setIcon(Icons::icon(Icons::Glyph::Minus));
	auto *clear = new QPushButton(tr("Clear"), page);
	for (QPushButton *b : {add, remove})
		b->setStyleSheet(QStringLiteral("min-width: 34px; max-width: 34px; font-weight: bold;"));
	presetsRow->addWidget(presetsLabel);
	presetsRow->addSpacing(8);
	presetsRow->addWidget(add);
	presetsRow->addWidget(remove);
	presetsRow->addWidget(clear);
	presetsRow->addStretch(1);
	savePreset = new QPushButton(tr("Save Preset"), page);
	savePreset->setObjectName("link");
	savePreset->setEnabled(false);
	presetsRow->addWidget(savePreset);
	pl->addLayout(presetsRow);
	presetList = new QListWidget(page);
	presetList->setObjectName("presets");
	pl->addWidget(presetList, 2);

	auto *footer = new QWidget(this);
	footer->setObjectName("footer");
	footer->setAttribute(Qt::WA_StyledBackground);
	footer->setFixedHeight(58);
	auto *fl = new QHBoxLayout(footer);
	fl->setContentsMargins(16, 0, 16, 0);
	fl->addStretch(1);
	auto *close = new QPushButton(tr("Close"), footer);
	close->setDefault(true);
	fl->addWidget(close);

	auto *right = new QVBoxLayout;
	right->setContentsMargins(0, 0, 0, 0);
	right->setSpacing(0);
	right->addWidget(pages, 1);
	right->addWidget(footer);
	auto *layout = new QHBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(left);
	layout->addLayout(right, 1);

	typingTimer = new QTimer(this);
	typingTimer->setSingleShot(true);
	typingTimer->setInterval(TypingPauseMs);
	connect(typingTimer, &QTimer::timeout, this, &TitleEditor::applyPending);
	connect(fieldList, &QListWidget::currentRowChanged, this, &TitleEditor::selectField);
	connect(textEdit, &QPlainTextEdit::textChanged, this, [this] {
		if (loading || current < 0)
			return;
		QTimer::singleShot(0, this, &TitleEditor::updateSavePreset); // after the value below is in
		if (live->isChecked() && !TitleSource::hasChangeAnimation(input->source, fields[current].name)) {
			engine->setTitleValue(input, fields[current].name, textEdit->toPlainText());
			return;
		}
		pending = true;
		// Live on a field that animates its changes: sent once typing stops, so the old value goes
		// out and the whole new one comes in (each key would show half-typed values: "1", "12"...).
		if (live->isChecked())
			typingTimer->start();
	});
	connect(live, &QPushButton::toggled, this, [this](bool on) {
		if (on)
			applyPending();
	});
	connect(browse, &QPushButton::clicked, this, [this] {
		if (current < 0)
			return;
		const QString start = QFileInfo(imagePath->text()).absolutePath();
		const QString file = QFileDialog::getOpenFileName(this, tr("Image"), start,
								  tr("Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp);;All files (*)"));
		if (file.isEmpty())
			return;
		engine->setTitleValue(input, fields[current].name, QDir::toNativeSeparators(file));
		imagePath->setText(QDir::toNativeSeparators(file));
		updateSavePreset();
	});
	connect(original, &QPushButton::clicked, this, [this] {
		if (current < 0)
			return;
		engine->setTitleValue(input, fields[current].name, fields[current].value);
		imagePath->setText(fields[current].value);
		updateSavePreset();
	});
	connect(add, &QPushButton::clicked, this, [this] {
		applyPending();
		QHash<QString, QString> values;
		for (const Title::Field &f : fields)
			values.insert(f.name, currentValue(f));
		for (const Title::Field &f : fields) {
			if (!f.style.isEmpty()) {
				const QString key = displayName(f.name) + QStringLiteral(".Style");
				values.insert(key, engine->titleValues(input).value(key));
			}
		}
		auto presets = engine->titlePresets(input);
		presets.push_back(values);
		engine->setTitlePresets(input, presets);
		refreshPresets(int(presets.size()) - 1);
	});
	connect(savePreset, &QPushButton::clicked, this, [this] {
		applyPending();
		auto presets = engine->titlePresets(input);
		if (openPreset < 0 || openPreset >= presets.size())
			return;
		presets[openPreset] = editedPreset();
		engine->setTitlePresets(input, presets);
		refreshPresets(openPreset);
	});
	// Another line reached without a click (arrow keys, dragging): its values are not in the fields,
	// so there is nothing to save in it. A click comes right after this and opens it.
	connect(presetList, &QListWidget::currentRowChanged, this, [this] {
		openPreset = -1;
		updateSavePreset();
	});
	connect(remove, &QPushButton::clicked, this, [this] {
		const int row = presetList->currentRow();
		auto presets = engine->titlePresets(input);
		if (row < 0 || row >= presets.size())
			return;
		presets.removeAt(row);
		engine->setTitlePresets(input, presets);
		refreshPresets();
	});
	connect(clear, &QPushButton::clicked, this, [this] {
		engine->setTitlePresets(input, {});
		refreshPresets();
	});
	connect(presetList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
		const auto presets = engine->titlePresets(input);
		const int row = presetList->row(item);
		if (row < 0 || row >= presets.size())
			return;
		pending = false;
		stylePending = false;
		queuedStyle = {};
		engine->setTitleValues(input, presets[row]);
		selectField(current); // show the new value
		openPreset = row;
		updateSavePreset();
	});
	connect(close, &QPushButton::clicked, this, &QWidget::close);
	connect(engine, &Engine::inputAboutToBeRemoved, this, [this](Input *gone) {
		if (gone == input) {
			input = nullptr;
			deleteLater();
		}
	});

	loadFields();
	refreshPresets();
}

void TitleEditor::loadFields()
{
	if (!input)
		return;
	fields = TitleSource::fields(input->source);
	if (fields.isEmpty()) {
		// The title loads on its own thread; ask again in a moment (it takes milliseconds).
		const QString error = TitleSource::loadError(input->source);
		heading->setText(error.isEmpty() ? tr("Loading…") : error);
		if (error.isEmpty())
			QTimer::singleShot(150, this, &TitleEditor::loadFields);
		return;
	}
	fieldList->clear();
	for (const Title::Field &f : fields)
		new QListWidgetItem(displayName(f.name), fieldList);
	fieldList->setCurrentRow(0);
	refreshPresets();
}

QString TitleEditor::currentValue(const Title::Field &field) const
{
	const QHash<QString, QString> values = engine->titleValues(input);
	return values.contains(field.name) ? values.value(field.name) : field.value;
}

void TitleEditor::applyPending()
{
	typingTimer->stop();
	if ((!pending && !stylePending) || current < 0 || !input) {
		return;
	}
	QHash<QString, QString> changes;
	if (pending) {
		changes.insert(fields[current].name, textEdit->toPlainText());
	}
	if (stylePending) {
		changes.insert(styleKey(),
			       QString::fromUtf8(QJsonDocument(queuedStyle).toJson(QJsonDocument::Compact)));
	}
	pending = false;
	stylePending = false;
	queuedStyle = {};
	engine->setTitleValues(input, changes);
}

QString TitleEditor::styleKey() const
{
	return current >= 0 && current < fields.size() ? displayName(fields[current].name) + QStringLiteral(".Style")
						       : QString();
}

namespace {
// The text colour button: an A over a strip of the colour (as in word processors). A dark colour gets a light edge.
QIcon colourIcon(const QColor &colour)
{
	QPixmap pixmap(48, 48);
	pixmap.fill(Qt::transparent);
	QPainter p(&pixmap);
	p.setRenderHint(QPainter::Antialiasing);
	Icons::paint(p, Icons::Glyph::TextColour, QRectF(0, 0, 48, 48));
	const QRectF strip(6, 38, 36, 7);
	p.setPen(QPen(QColor(0x8A, 0x94, 0x9E), 1.5));
	p.setBrush(colour.isValid() ? colour : QColor(Qt::white));
	p.drawRoundedRect(strip, 1.5, 1.5);
	p.end();
	return QIcon(pixmap);
}
} // namespace

void TitleEditor::showTextStyle()
{
	const bool text = current >= 0 && current < fields.size() && !fields[current].style.isEmpty();
	styleRow->setVisible(text);
	if (!text || !input) {
		return;
	}
	QJsonObject style = fields[current].style;
	const QJsonObject overrides =
		stylePending ? queuedStyle
			     : QJsonDocument::fromJson(engine->titleValues(input).value(styleKey()).toUtf8()).object();
	for (auto it = overrides.begin(); it != overrides.end(); ++it) {
		style.insert(it.key(), it.value());
	}
	const bool wasLoading = loading;
	loading = true;
	fontFamily->setCurrentFont(QFont(style["family"].toString()));
	fontSize->setValue(style["size"].toDouble());
	fontBold->setChecked(style["weight"].toInt() >= 600);
	fontItalic->setChecked(style["italic"].toBool());
	if (QAbstractButton *align = fontAlign->button(style["align"].toInt()))
		align->setChecked(true);
	const QColor color(style["color"].toString());
	fontColor->setProperty("textColor", color);
	fontColor->setIcon(colourIcon(color));
	loading = wasLoading;
}

void TitleEditor::changeTextStyle(const QString &property, const QJsonValue &value)
{
	if (loading || !input || current < 0 || current >= fields.size() || fields[current].style.isEmpty()) {
		return;
	}
	QJsonObject style =
		stylePending ? queuedStyle
			     : QJsonDocument::fromJson(engine->titleValues(input).value(styleKey()).toUtf8()).object();
	if (property.isEmpty()) {
		style = {};
	} else {
		style.insert(property, value);
	}
	if (live->isChecked()) {
		engine->setTitleValue(input, styleKey(),
				      QString::fromUtf8(QJsonDocument(style).toJson(QJsonDocument::Compact)));
	} else {
		queuedStyle = style;
		stylePending = true;
	}
	showTextStyle();
	updateSavePreset();
}

void TitleEditor::selectField(int row)
{
	if (!input)
		return;
	if (row != current)
		applyPending();
	current = row;
	if (row < 0 || row >= fields.size())
		return;
	const Title::Field &f = fields[row];
	heading->setText(displayName(f.name));
	// Bound to a data source: say where the value comes from; typing is disabled (it would be
	// replaced by the next data anyway).
	const TitleBinding binding = engine->titleBindings(input).value(f.name);
	const DataSource *source = engine->dataSources()->find(binding.source);
	boundNote->setVisible(binding.linked());
	if (binding.kind == TitleBinding::Kind::Clock)
		boundNote->setText(tr("Date / time now, as %1 (%2)")
					   .arg(binding.timeFormat,
						binding.language.isEmpty() ? tr("system language") : binding.language));
	else if (binding.kind == TitleBinding::Kind::Countdown)
		boundNote->setText(!binding.stopTime.isEmpty()
					   ? tr("Countdown until %1, shown as %2").arg(binding.stopTime, binding.timeFormat)
					   : tr("Countdown of %1%2, shown as %3")
						     .arg(QTime(0, 0).addMSecs(int(binding.durationMs)).toString(QStringLiteral("HH:mm:ss")),
							  binding.countUp ? tr(" (counting up)") : QString(), binding.timeFormat));
	else if (binding.linked())
		boundNote->setText(source ? tr("From data source %1 › %2 (row: %3)")
						    .arg(source->settings().name, binding.column,
							 binding.row < 0 ? tr("selected") : QString::number(binding.row + 1))
					  : tr("Data source missing (removed?)"));
	countdownRow->setVisible(binding.kind == TitleBinding::Kind::Countdown && binding.stopTime.isEmpty());
	unlinkAction->setEnabled(binding.linked());
	textEdit->setReadOnly(binding.linked());
	const QHash<QString, TitleBinding> all = engine->titleBindings(input);
	for (int i = 0; i < fieldList->count() && i < fields.size(); i++) {
		const TitleBinding b = all.value(fields[i].name);
		// A flat white icon says what fills the field (nothing = typed).
		const QIcon icon = b.kind == TitleBinding::Kind::Clock       ? Icons::icon(Icons::Glyph::Clock)
				   : b.kind == TitleBinding::Kind::Countdown ? Icons::icon(Icons::Glyph::Stopwatch)
				   : b.linked()				     ? Icons::icon(Icons::Glyph::Database)
									     : QIcon();
		fieldList->item(i)->setIcon(icon);
	}
	loading = true;
	if (f.image) {
		editors->setCurrentIndex(1);
		imagePath->setText(QDir::toNativeSeparators(currentValue(f)));
	} else {
		editors->setCurrentIndex(0);
		const QString value = currentValue(f);
		if (textEdit->toPlainText() != value || row != shownRow) {
			textEdit->setPlainText(value);
			if (!binding.linked()) {
				textEdit->setFocus();
				textEdit->selectAll();
			}
		}
	}
	shownRow = row;
	loading = false;
	showTextStyle();
}

void TitleEditor::editBinding()
{
	if (!input || current < 0 || current >= fields.size())
		return;
	applyPending();
	DataBindingDialog dialog(engine, input, fields[current].name, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	TitleBinding binding = dialog.binding();
	if (dialog.applyToAll()) {
		// Every field that has a column named like it (NOME.Text <- NOME) gets that column; fields
		// with no such column are left as they are (by position they would get unrelated data).
		const DataSource *source = engine->dataSources()->find(binding.source);
		const QStringList columns = source ? source->table().columns : QStringList();
		for (const Title::Field &f : fields) {
			if (f.name == fields[current].name) {
				engine->setTitleBinding(input, f.name, binding);
				continue;
			}
			const QString base = f.name.section(QLatin1Char('.'), 0, -2);
			bool match = false;
			for (const QString &c : columns)
				if (c.compare(base, Qt::CaseInsensitive) == 0)
					match = true;
			if (!match)
				continue;
			TitleBinding each = binding;
			each.column = QStringLiteral("Auto");
			each.row = binding.row;
			engine->setTitleBinding(input, f.name, each);
		}
	} else {
		engine->setTitleBinding(input, fields[current].name, binding);
	}
	shownRow = -1;
	selectField(current);
}

void TitleEditor::editTimeBinding(bool countdown)
{
	if (!input || current < 0 || current >= fields.size() || fields[current].image)
		return;
	applyPending();
	TitleBinding b = engine->titleBindings(input).value(fields[current].name);
	if (!(countdown ? editCountdown(this, &b) : editClock(this, &b)))
		return;
	engine->setTitleBinding(input, fields[current].name, b);
	if (countdown)
		engine->countdownReset(input, fields[current].name); // a new countdown starts from the beginning
	shownRow = -1;
	selectField(current);
}

QString TitleEditor::presetText(const QHash<QString, QString> &values) const
{
	// The values of every field, in field order, separated by commas.
	QStringList parts;
	for (const Title::Field &f : fields)
		parts << values.value(f.name).simplified();
	if (fields.isEmpty())
		for (const QString &v : values)
			parts << v.simplified();
	return parts.join(QStringLiteral(", "));
}

void TitleEditor::refreshPresets(int select)
{
	presetList->clear();
	if (!input)
		return;
	for (const auto &preset : engine->titlePresets(input))
		new QListWidgetItem(presetText(preset), presetList);
	presetList->setCurrentRow(select);
	openPreset = select;
	updateSavePreset();
}

QHash<QString, QString> TitleEditor::editedPreset() const
{
	QHash<QString, QString> values = engine->titlePresets(input).value(openPreset);
	const QHash<QString, TitleBinding> bindings = engine->titleBindings(input);
	for (int i = 0; i < fields.size(); i++) {
		const Title::Field &f = fields[i];
		if (!f.style.isEmpty()) {
			const QString key = displayName(f.name) + QStringLiteral(".Style");
			const auto all = engine->titleValues(input);
			if (all.contains(key) || values.contains(key) || (stylePending && i == current)) {
				values.insert(key, stylePending && i == current
							   ? QString::fromUtf8(QJsonDocument(queuedStyle)
										       .toJson(QJsonDocument::Compact))
							   : all.value(key));
			}
		}
		if (bindings.value(f.name).linked())
			continue; // a clock or a data column: not typed here, the preset keeps its own
		values.insert(f.name, pending && i == current ? textEdit->toPlainText() : currentValue(f));
	}
	return values;
}

void TitleEditor::updateSavePreset()
{
	savePreset->setEnabled(input && !fields.isEmpty() && openPreset >= 0 &&
			       editedPreset() != engine->titlePresets(input).value(openPreset));
}

void TitleEditor::closeEvent(QCloseEvent *event)
{
	applyPending();
	QDialog::closeEvent(event);
}
