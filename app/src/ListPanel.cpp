#include "ListPanel.hpp"
#include "Widgets.hpp"

#include "AppWindow.hpp"
#include "Engine.hpp"
#include "StingerDialog.hpp"
#include "Icons.hpp"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSpinBox>
#include <QStackedLayout>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString clock(qint64 ms)
{
	if (ms < 0)
		return QStringLiteral("--:--:--");
	const qint64 s = ms / 1000;
	return QStringLiteral("%1:%2:%3")
		.arg(s / 3600, 2, 10, QChar('0'))
		.arg((s / 60) % 60, 2, 10, QChar('0'))
		.arg(s % 60, 2, 10, QChar('0'));
}

QPushButton *toggle(const QString &text, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setCheckable(true);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

QPushButton *action(const QString &text, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

const char *FileFilter = QT_TRANSLATE_NOOP(
	"ListPanel", "Vídeos, áudios e listas (*.mp4 *.m4v *.mov *.mkv *.avi *.wmv *.flv *.webm *.ts *.mts *.m2ts "
		     "*.mxf *.mpg *.mpeg *.vob *.3gp *.ogv *.dv *.mp3 *.wav *.aac *.m4a *.flac *.ogg *.opus *.wma *.aif "
		     "*.aiff *.m3u *.m3u8 *.png *.jpg *.jpeg *.bmp *.gif *.tga *.webp *.tif *.tiff);;Todos (*)");

} // namespace

ListPanel::ListPanel(Engine *engine_, QWidget *parent) : QWidget(parent), engine(engine_)
{
	setAcceptDrops(true);
	setStyleSheet("QPushButton { background: #343945; border: 1px solid #4A5163; padding: 3px 8px; }"
		      "QPushButton:checked { background: #006400; border-color: #00A000; }"
		      "QTreeWidget { background: #16181D; border: 1px solid #2A3138; }"
		      "QTreeWidget::item { padding: 3px 0; }"
		      "QTreeWidget::item:selected { background: #4B3A99; }"
		      "QHeaderView::section { background: #23262E; border: none; padding: 3px 6px; }");

	pages = new QStackedLayout(this);

	// Page 0: nothing to edit yet.
	auto *empty = new QLabel(tr("Nenhuma entrada List.\n\nCrie uma em Add Input → List."),
				 this);
	empty->setAlignment(Qt::AlignCenter);
	empty->setWordWrap(true);
	empty->setStyleSheet("color: #8A96A2; padding: 20px;");
	pages->addWidget(empty);

	// Page 1: the editor.
	auto *editor = new QWidget(this);
	auto *l = new QVBoxLayout(editor);
	l->setContentsMargins(4, 4, 4, 4);
	l->setSpacing(4);

	// Which List input to edit, when there is more than one.
	selector = new QComboBox(editor);
	l->addWidget(selector);

	auto *toggles = new QHBoxLayout;
	toggles->setSpacing(3);
	autoNext = toggle(tr("Auto Next"), editor);
	autoFirst = toggle(tr("Auto First"), editor);
	loop = toggle(tr("Loop"), editor);
	interlaced = toggle(tr("Interlaced"), editor);
	for (auto *b : {autoNext, autoFirst, loop, interlaced})
		toggles->addWidget(b);
	toggles->addStretch();
	// How long an image item stays before the List goes on (Auto Next / Loop decide what follows).
	auto *imageLabel = new QLabel(tr("Image duration:"), editor);
	imageSeconds = new QSpinBox(editor);
	imageSeconds->setRange(1, 3600);
	imageSeconds->setSuffix(QStringLiteral(" s"));
	imageSeconds->setKeyboardTracking(false);
	imageSeconds->setFixedWidth(68);
	auto *imageRow = new QHBoxLayout;
	imageRow->setSpacing(6);
	imageRow->addWidget(imageLabel);
	imageRow->addWidget(imageSeconds);
	imageRow->addSpacing(10);
	// Type to show only the items whose name has that text (a long playlist, on air).
	filter = new QLineEdit(editor);
	filter->setPlaceholderText(tr("Filter"));
	filter->setClearButtonEnabled(true);
	imageRow->addWidget(filter, 1);

	auto *actions = new QHBoxLayout;
	actions->setSpacing(3);
	auto *add = action(tr("Add"), editor);
	auto *edit = action(tr("Edit"), editor);
	auto *remove = action(tr("Remove"), editor);
	auto *shuffleButton = action(tr("Shuffle"), editor);
	auto *exportButton = action(tr("Export"), editor);
	auto *up = action(QString(), editor);
	auto *down = action(QString(), editor);
	up->setIcon(Icons::icon(Icons::Glyph::ArrowUp));
	down->setIcon(Icons::icon(Icons::Glyph::ArrowDown));
	for (QPushButton *b : {up, down})
		b->setIconSize(QSize(14, 14));
	for (auto *b : {add, edit, remove, shuffleButton, exportButton})
		actions->addWidget(b);
	actions->addStretch();
	actions->addWidget(up);
	actions->addWidget(down);
	l->addLayout(actions);

	items = new QTreeWidget(editor);
	items->setColumnCount(2);
	items->setHeaderHidden(true);
	items->setRootIsDecorated(false);
	items->setSelectionMode(QAbstractItemView::ExtendedSelection);
	items->setUniformRowHeights(true);
	items->header()->setStretchLastSection(false);
	items->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	items->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	l->addWidget(items, 1);
	l->addLayout(toggles);
	l->addLayout(imageRow);
	// How it goes from one item to the next.
	auto *changeRow = new QHBoxLayout;
	changeRow->setSpacing(6);
	transition = new QComboBox(editor);
	transition->addItems({tr("Cut"), tr("Fade"), tr("Stinger")}); // as ListTransition
	fadeMs = new QSpinBox(editor);
	fadeMs->setRange(50, 5000);
	fadeMs->setSingleStep(50);
	fadeMs->setSuffix(tr(" ms"));
	fadeMs->setKeyboardTracking(false);
	stinger = action(QString(), editor);
	changeRow->addWidget(new QLabel(tr("Item change:"), editor));
	changeRow->addWidget(transition);
	changeRow->addWidget(fadeMs);
	changeRow->addWidget(stinger);
	changeRow->addStretch(1);
	l->addLayout(changeRow);

	pages->addWidget(editor);

	connect(selector, &QComboBox::activated, this, [this](int index) {
		if (Input *in = engine->findInput(selector->itemData(index).toInt()))
			setInput(in);
	});
	connect(engine, &Engine::inputsChanged, this, &ListPanel::refresh);
	connect(autoNext, &QPushButton::toggled, this, [this](bool on) {
		if (!rebuilding)
			engine->setListAutoNext(input(), on);
	});
	connect(autoFirst, &QPushButton::toggled, this, [this](bool on) {
		if (!rebuilding)
			engine->setListAutoFirst(input(), on);
	});
	connect(loop, &QPushButton::toggled, this, [this](bool on) {
		if (!rebuilding)
			engine->setLooping(input(), on);
	});
	connect(imageSeconds, &QSpinBox::valueChanged, this, [this](int seconds) {
		if (!rebuilding)
			engine->setListImageSeconds(input(), seconds);
	});
	connect(interlaced, &QPushButton::toggled, this, [this](bool on) {
		if (!rebuilding)
			engine->setListInterlaced(input(), on);
	});
	connect(transition, &QComboBox::activated, this, &ListPanel::transitionChosen);
	connect(stinger, &QPushButton::clicked, this, &ListPanel::editStinger);
	connect(fadeMs, &QSpinBox::valueChanged, this, [this](int ms) {
		Input *in = input();
		if (in && !rebuilding)
			engine->setListTransition(in, in->listTransition, ms, in->listStinger);
	});
	connect(filter, &QLineEdit::textChanged, this, &ListPanel::applyFilter);
	connect(add, &QPushButton::clicked, this, &ListPanel::addFiles);
	connect(edit, &QPushButton::clicked, this, &ListPanel::editSelected);
	connect(remove, &QPushButton::clicked, this, &ListPanel::removeSelected);
	connect(shuffleButton, &QPushButton::clicked, this, &ListPanel::shuffle);
	connect(exportButton, &QPushButton::clicked, this, &ListPanel::exportM3u);
	connect(up, &QPushButton::clicked, this, [this] { moveSelected(-1); });
	connect(down, &QPushButton::clicked, this, [this] { moveSelected(1); });
	connect(items, &QTreeWidget::itemChanged, this, [this] {
		if (!rebuilding)
			applyCheckboxes();
	});
	connect(items, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
		Input *in = input();
		if (!in)
			return;
		const bool play = engine->isPlaying(in) || engine->program() == in;
		engine->listGoTo(in, items->indexOfTopLevelItem(item), play);
	});
	connect(engine, &Engine::listChanged, this, [this](Input *in) {
		if (in && in->id == inputId)
			refresh();
	});
	connect(engine, &Engine::inputAboutToBeRemoved, this, [this](Input *in) {
		if (in && in->id == inputId) {
			inputId = 0;
			itemsSignature.clear();
			// Its rows must not be read as another List's items (a new List starts empty).
			rebuilding = true;
			items->clear();
			rebuilding = false;
			// Refresh after the input is gone, so the next List (if any) is picked.
			QTimer::singleShot(0, this, &ListPanel::refresh);
		}
	});

	// Current item and time left move while the list plays.
	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, [this] {
		syncSelector();
		if (Input *in = input())
			updateLive(in);
	});
	timer->start(500);

	refresh();
}

Input *ListPanel::input() const
{
	Input *in = engine->findInput(inputId);
	return (in && in->type == InputType::List) ? in : nullptr;
}

void ListPanel::setInput(Input *in)
{
	inputId = (in && in->type == InputType::List) ? in->id : 0;
	itemsSignature = QStringLiteral("-"); // never equal to a real list: the rows are rebuilt
	refresh();
}

void ListPanel::syncSelector()
{
	// Lists in input order, shown as "number  name"; rebuilt only when that changes (renames too).
	QStringList labels;
	QList<int> ids;
	for (const auto &input : engine->inputs()) {
		if (input->type != InputType::List)
			continue;
		labels << QStringLiteral("%1   %2").arg(engine->numberText(input.get())).arg(input->name);
		ids << input->id;
	}
	if (labels != selectorLabels || ids != selectorIds) {
		selectorLabels = labels;
		selectorIds = ids;
		const QSignalBlocker block(selector);
		selector->clear();
		for (int i = 0; i < labels.size(); i++)
			selector->addItem(labels[i], ids[i]);
	}
	const QSignalBlocker block(selector);
	selector->setCurrentIndex(selectorIds.indexOf(inputId));
}

void ListPanel::refresh()
{
	// Nothing chosen yet (or it was removed): edit the first List there is.
	if (!input()) {
		inputId = 0;
		for (const auto &candidate : engine->inputs())
			if (candidate->type == InputType::List) {
				inputId = candidate->id;
				itemsSignature = QStringLiteral("-");
				break;
			}
	}
	syncSelector();
	Input *in = input();
	pages->setCurrentIndex(in ? 1 : 0);
	if (!in)
		return;

	rebuilding = true;
	autoNext->setChecked(in->listAutoNext);
	autoFirst->setChecked(in->listAutoFirst);
	loop->setChecked(in->looping);
	interlaced->setChecked(in->listInterlaced);
	imageSeconds->setValue(in->imageSeconds);
	transition->setCurrentIndex(int(in->listTransition));
	fadeMs->setValue(in->listFadeMs);
	fadeMs->setVisible(in->listTransition == ListTransition::Fade);
	stinger->setVisible(in->listTransition == ListTransition::Stinger);
	stinger->setText(tr("%1, cut at %2 ms...")
				 .arg(stinger->fontMetrics().elidedText(QFileInfo(in->listStinger.path).fileName(), Qt::ElideMiddle, 150))
				 .arg(in->listStinger.pointMs));
	rebuilding = false;

	QString signature = QString::number(in->imageSeconds) + QLatin1Char(';'); // image items show this time
	for (const ListItem &item : in->list)
		signature += item.path + QLatin1Char('|') + item.title + QLatin1Char('|') +
			     QString::number(item.enabled) + QLatin1Char('|') + QString::number(item.durationMs) +
			     QLatin1Char('\n');
	if (signature != itemsSignature) {
		itemsSignature = signature;
		rebuildItems(in);
	}
	updateLive(in);
}

void ListPanel::rebuildItems(Input *in)
{
	rebuilding = true;
	const int selected = items->currentIndex().row();
	items->clear();
	for (const ListItem &entry : in->list) {
		auto *row = new QTreeWidgetItem(items);
		row->setText(0, entry.title);
		row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
		row->setCheckState(0, entry.enabled ? Qt::Checked : Qt::Unchecked);
		const qint64 ms = Engine::isImageFile(entry.path) ? qint64(in->imageSeconds) * 1000 : entry.durationMs;
		row->setText(1, entry.durationMs < 0 && !Engine::isImageFile(entry.path) ? tr("lendo...") : clock(ms));
		row->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
	}
	if (selected >= 0 && selected < items->topLevelItemCount())
		items->setCurrentItem(items->topLevelItem(selected));
	rebuilding = false;
	applyFilter();
}

void ListPanel::applyFilter()
{
	const QString text = filter->text().trimmed();
	for (int i = 0; i < items->topLevelItemCount(); i++) {
		QTreeWidgetItem *row = items->topLevelItem(i);
		row->setHidden(!text.isEmpty() && !row->text(0).contains(text, Qt::CaseInsensitive));
	}
}

void ListPanel::updateLive(Input *in)
{
	rebuilding = true;
	const int rows = std::min(items->topLevelItemCount(), int(in->list.size()));
	for (int i = 0; i < rows; i++) {
		QTreeWidgetItem *row = items->topLevelItem(i);
		const bool current = i == in->listIndex;
		const bool enabled = row->checkState(0) == Qt::Checked;
		QFont font = row->font(0);
		font.setBold(current);
		for (int c = 0; c < 2; c++) {
			row->setFont(c, font);
			row->setForeground(c, current ? QColor(0x3C, 0xE0, 0x6E) : enabled ? QColor(Qt::white) : QColor(0x6E, 0x7A, 0x86));
		}
		// The item playing: a flat play icon in the item's colour (no text symbol).
		row->setIcon(0, current ? Icons::icon(Icons::Glyph::Play, QColor(0x3C, 0xE0, 0x6E)) : QIcon());
		const QString text = in->list[size_t(i)].title;
		if (row->text(0) != text)
			row->setText(0, text);
	}
	rebuilding = false;
}

void ListPanel::applyCheckboxes()
{
	Input *in = input();
	if (!in)
		return;
	std::vector<ListItem> list = in->list;
	for (int i = 0; i < items->topLevelItemCount() && i < int(list.size()); i++)
		list[size_t(i)].enabled = items->topLevelItem(i)->checkState(0) == Qt::Checked;
	engine->setListItems(in, std::move(list)); // all off is allowed: the List shows nothing
}

void ListPanel::transitionChosen(int mode)
{
	Input *in = input();
	if (!in)
		return;
	const auto chosen = ListTransition(mode);
	if (chosen == ListTransition::Stinger && in->listStinger.path.isEmpty())
		editStinger(); // no video yet: it is a Stinger once one is chosen
	else
		engine->setListTransition(in, chosen, in->listFadeMs, in->listStinger);
	refresh();
}

void ListPanel::editStinger()
{
	Input *in = input();
	if (!in)
		return;
	const QString name = QStringLiteral("listStinger%1").arg(in->id);
	if (QDialog *open = AppWindow::find(window(), name)) {
		AppWindow::show(open);
		return;
	}
	StingerSettings settings = in->listStinger;
	for (int i = 0; settings.path.isEmpty() && i < Engine::TransitionSlotCount; i++)
		settings = engine->slot(i).stinger; // start from the one of a transition button, if there is one
	auto *dialog = new StingerDialog(tr("Stinger - %1").arg(in->name), settings, window());
	dialog->setObjectName(name);
	AppWindow::showDialog(dialog, [this, dialog, id = in->id](bool accepted) {
		Input *edited = engine->findInput(id);
		if (!edited || !accepted)
			return;
		if (dialog->removed())
			engine->setListTransition(edited, ListTransition::Cut, edited->listFadeMs, {});
		else
			engine->setListTransition(edited, ListTransition::Stinger, edited->listFadeMs, dialog->settings());
	});
}

void ListPanel::addFiles()
{
	Input *in = input();
	if (!in)
		return;
	const QStringList files = QFileDialog::getOpenFileNames(this, tr("Adicionar à lista"), QString(), tr(FileFilter));
	if (!files.isEmpty())
		engine->addListFiles(in, files);
}

void ListPanel::editSelected()
{
	Input *in = input();
	const int row = items->currentIndex().row();
	if (!in || row < 0 || row >= int(in->list.size()))
		return;
	bool ok = false;
	const QString name = QInputDialog::getText(this, tr("Edit"), tr("Nome do item:"), QLineEdit::Normal,
						   in->list[size_t(row)].title, &ok);
	if (!ok || name.trimmed().isEmpty())
		return;
	std::vector<ListItem> list = in->list;
	list[size_t(row)].title = name.trimmed();
	engine->setListItems(in, std::move(list));
}

void ListPanel::removeSelected()
{
	Input *in = input();
	if (!in)
		return;
	std::vector<int> rows;
	for (QTreeWidgetItem *row : items->selectedItems())
		rows.push_back(items->indexOfTopLevelItem(row));
	if (rows.empty())
		return;
	std::sort(rows.rbegin(), rows.rend());
	std::vector<ListItem> list = in->list;
	for (int row : rows)
		if (row >= 0 && row < int(list.size()))
			list.erase(list.begin() + row);
	engine->setListItems(in, std::move(list)); // every item removed is allowed: the List stays, black
}

void ListPanel::shuffle()
{
	Input *in = input();
	if (!in)
		return;
	std::vector<ListItem> list = in->list;
	std::shuffle(list.begin(), list.end(), *QRandomGenerator::global());
	engine->setListItems(in, std::move(list));
}

void ListPanel::exportM3u()
{
	Input *in = input();
	if (!in)
		return;
	QString path = QFileDialog::getSaveFileName(this, tr("Exportar lista"), in->name + QStringLiteral(".m3u"),
						    tr("Lista M3U (*.m3u)"));
	if (path.isEmpty())
		return;
	if (!Engine::writeM3u(path, in->list))
		showMessage(this, tr("Export"), tr("Não foi possível salvar %1").arg(path));
}

void ListPanel::moveSelected(int delta)
{
	Input *in = input();
	const int row = items->currentIndex().row();
	const int target = row + delta;
	if (!in || row < 0 || target < 0 || target >= int(in->list.size()))
		return;
	std::vector<ListItem> list = in->list;
	std::swap(list[size_t(row)], list[size_t(target)]);
	engine->setListItems(in, std::move(list));
	items->setCurrentItem(items->topLevelItem(target));
}

void ListPanel::dragEnterEvent(QDragEnterEvent *event)
{
	if (input() && event->mimeData()->hasUrls())
		event->acceptProposedAction();
}

void ListPanel::dropEvent(QDropEvent *event)
{
	Input *in = input();
	if (!in)
		return;
	QStringList files;
	for (const QUrl &url : event->mimeData()->urls())
		if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
			files << url.toLocalFile();
	event->acceptProposedAction();
	if (!files.isEmpty())
		engine->addListFiles(in, files);
}
