#include "DataSourcesWindow.hpp"

#include "Icons.hpp"
#include "PageDialog.hpp"
#include "Widgets.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

const char *Style = R"(
QDialog { background: #1B1D23; }
QWidget#topBar, QWidget#bottomBar { background: #1B1D23; }
QWidget#infoBar { background: #23262E; }
QPushButton { background: #3A4050; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 5px 14px;
	font-weight: 600; min-height: 22px; }
QPushButton:hover { background: #3F4553; }
QPushButton:checked { background: #1F7A35; border-color: #2A9A47; }
QPushButton#tab { padding: 6px 16px; }
QPushButton#tab:checked { background: #3A2F6B; border-color: #8B6CFF; }
QPushButton#add { font-size: 16pt; padding: 0; min-width: 40px; max-width: 40px; min-height: 36px; }
QLabel { color: #E7EAF0; background: transparent; }
QLabel#location { font-weight: 600; }
QLabel#error { color: #FF6B6B; font-weight: 600; }
QComboBox, QSpinBox { background: #1B1D23; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 3px 8px; }
QTableWidget { background: #1F2228; color: #E7EAF0; gridline-color: #343945; border: none;
	selection-background-color: #3A2F6B; selection-color: #FFFFFF; }
QHeaderView::section { background: #2A2E37; color: #A3ABBA; border: none; border-right: 1px solid #343945;
	padding: 4px 6px; font-weight: 600; }
QTableCornerButton::section { background: #2A2E37; border: none; }
)";

QString defaultName(const DataSources *sources, const QString &base)
{
	QString name = base;
	for (int i = 2;; i++) {
		bool used = false;
		for (DataSource *s : sources->all())
			if (s->settings().name.compare(name, Qt::CaseInsensitive) == 0)
				used = true;
		if (!used)
			return name;
		name = QStringLiteral("%1 %2").arg(base).arg(i);
	}
}

} // namespace

DataSourcesWindow::DataSourcesWindow(DataSources *sources_, QWidget *parent) : QDialog(parent), sources(sources_)
{
	setWindowTitle(tr("Data Sources"));
	setStyleSheet(QString::fromLatin1(Style));
	resize(1200, 640);

	auto *top = new QWidget(this);
	top->setObjectName("topBar");
	top->setAttribute(Qt::WA_StyledBackground);
	tabRow = new QHBoxLayout(top);
	tabRow->setContentsMargins(10, 10, 10, 10);
	tabRow->setSpacing(6);
	auto *add = new QPushButton(top);
	add->setIcon(Icons::icon(Icons::Glyph::Plus));
	add->setIconSize(QSize(18, 18));
	add->setObjectName("add");
	tabRow->addWidget(add);
	tabRow->addStretch(1);
	tabGroup = new QButtonGroup(this);
	tabGroup->setExclusive(true);

	auto *info = new QWidget(this);
	info->setObjectName("infoBar");
	info->setAttribute(Qt::WA_StyledBackground);
	auto *il = new QGridLayout(info);
	il->setContentsMargins(12, 10, 12, 10);
	il->setHorizontalSpacing(10);
	location = new QLabel(info);
	location->setObjectName("location");
	location->setTextInteractionFlags(Qt::TextSelectableByMouse);
	error = new QLabel(info);
	error->setObjectName("error");
	error->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	tableBox = new QComboBox(info);
	tableBox->setMinimumWidth(260);
	auto *settings = new QPushButton(tr("Settings"), info);
	auto *remove = new QPushButton(tr("Delete"), info);
	il->addWidget(location, 0, 0, 1, 3);
	il->addWidget(error, 0, 3, 1, 2);
	il->addWidget(new QLabel(tr("Table"), info), 1, 0);
	il->addWidget(tableBox, 1, 1);
	il->setColumnStretch(2, 1);
	il->addWidget(settings, 1, 3);
	il->addWidget(remove, 1, 4);

	grid = new QTableWidget(this);
	grid->setSelectionBehavior(QAbstractItemView::SelectRows);
	grid->setSelectionMode(QAbstractItemView::SingleSelection);
	grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
	grid->verticalHeader()->setDefaultSectionSize(26);
	grid->horizontalHeader()->setHighlightSections(false);

	auto *bottom = new QWidget(this);
	bottom->setObjectName("bottomBar");
	bottom->setAttribute(Qt::WA_StyledBackground);
	auto *bl = new QHBoxLayout(bottom);
	bl->setContentsMargins(10, 8, 10, 8);
	bl->setSpacing(8);
	auto *prev = new QPushButton(bottom);
	prev->setIcon(Icons::icon(Icons::Glyph::Previous));
	auto *next = new QPushButton(bottom);
	next->setIcon(Icons::icon(Icons::Glyph::Next));
	autoNext = new QPushButton(tr("Auto Next"), bottom);
	autoNext->setCheckable(true);
	seconds = new QSpinBox(bottom);
	seconds->setRange(1, 3600);
	loop = new QPushButton(tr("Loop"), bottom);
	loop->setCheckable(true);
	pause = new QPushButton(bottom);
	pause->setIcon(Icons::icon(Icons::Glyph::Pause));
	pause->setCheckable(true);
	refreshMs = new QSpinBox(bottom);
	refreshMs->setRange(100, 3600000);
	refreshMs->setSingleStep(100);
	bl->addWidget(prev);
	bl->addWidget(next);
	bl->addSpacing(24);
	bl->addWidget(autoNext);
	bl->addWidget(seconds);
	bl->addWidget(new QLabel(tr("Seconds"), bottom));
	bl->addWidget(loop);
	bl->addStretch(1);
	bl->addWidget(pause);
	bl->addWidget(new QLabel(tr("Update data every"), bottom));
	bl->addWidget(refreshMs);
	bl->addWidget(new QLabel(tr("Milliseconds"), bottom));

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(top);
	layout->addWidget(info);
	layout->addWidget(grid, 1);
	layout->addWidget(bottom);

	connect(add, &QPushButton::clicked, this, [this, add] {
		QMenu menu(this);
		QAction *excel = menu.addAction(tr("Excel/CSV"));
		QAction *json = menu.addAction(tr("JSON"));
		QAction *xml = menu.addAction(tr("XML"));
		QAction *chosen = menu.exec(add->mapToGlobal(QPoint(0, add->height())));
		if (chosen == excel)
			addSource(DataSource::Type::Excel);
		else if (chosen == json)
			addSource(DataSource::Type::Json);
		else if (chosen == xml)
			addSource(DataSource::Type::Xml);
	});
	connect(settings, &QPushButton::clicked, this, [this] {
		if (!current)
			return;
		DataSource::Settings s = current->settings();
		if (editSettings(this, &s, false)) {
			current->setSettings(s);
			rebuildTabs();
		}
	});
	connect(remove, &QPushButton::clicked, this, [this] {
		if (current && confirmDestructive(this, tr("Data Sources"),
						  tr("Remove the data source \"%1\"?").arg(current->settings().name), tr("Delete"),
						  tr("Titles bound to it keep the text they show.")))
			sources->remove(current);
	});
	connect(tableBox, &QComboBox::activated, this, [this](int i) {
		if (!current || updating)
			return;
		DataSource::Settings s = current->settings();
		s.table = tableBox->itemText(i);
		current->setSettings(s);
	});
	connect(grid, &QTableWidget::itemSelectionChanged, this, [this] {
		if (updating || !current)
			return;
		const QList<QTableWidgetItem *> items = grid->selectedItems();
		if (!items.isEmpty())
			current->selectRow(items.first()->row());
	});
	connect(prev, &QPushButton::clicked, this, [this] {
		if (current)
			current->previous();
	});
	connect(next, &QPushButton::clicked, this, [this] {
		if (current)
			current->next();
	});
	connect(autoNext, &QPushButton::toggled, this, [this](bool on) {
		if (current && !updating)
			current->setAutoNext(on);
	});
	connect(seconds, &QSpinBox::valueChanged, this, [this](int v) {
		if (current && !updating)
			current->setAutoNextSeconds(v);
	});
	connect(loop, &QPushButton::toggled, this, [this](bool on) {
		if (current && !updating)
			current->setLoop(on);
	});
	connect(pause, &QPushButton::toggled, this, [this](bool on) {
		if (current && !updating)
			current->setPaused(on);
	});
	connect(refreshMs, &QSpinBox::valueChanged, this, [this](int v) {
		if (current && !updating)
			current->setRefreshMs(v);
	});
	connect(sources, &DataSources::listChanged, this, &DataSourcesWindow::rebuildTabs);

	rebuildTabs();
}

void DataSourcesWindow::rebuildTabs()
{
	for (QAbstractButton *b : tabGroup->buttons()) {
		tabGroup->removeButton(b);
		b->deleteLater();
	}
	DataSource *keep = current;
	if (keep && !sources->find(keep->id()))
		keep = nullptr;
	int at = 1; // after "+"
	for (DataSource *s : sources->all()) {
		auto *tab = new QPushButton(s->settings().name, this);
		tab->setObjectName("tab");
		tab->setCheckable(true);
		tabGroup->addButton(tab);
		tabRow->insertWidget(at++, tab);
		connect(tab, &QPushButton::clicked, this, [this, s] { showSource(s); });
		if (!keep)
			keep = s;
		if (s == keep)
			tab->setChecked(true);
	}
	showSource(keep);
}

void DataSourcesWindow::showSource(DataSource *source)
{
	for (const auto &c : sourceConnections)
		disconnect(c);
	sourceConnections.clear();
	current = source;
	const int index = source ? int(std::find(sources->all().begin(), sources->all().end(), source) - sources->all().begin()) : -1;
	const QList<QAbstractButton *> tabs = tabGroup->buttons();
	if (index >= 0 && index < tabs.size())
		tabs[index]->setChecked(true);
	for (QWidget *w : std::initializer_list<QWidget *>{tableBox, autoNext, seconds, loop, pause, refreshMs})
		w->setEnabled(source != nullptr);
	if (source) {
		sourceConnections << connect(source, &DataSource::dataChanged, this, &DataSourcesWindow::refreshTable);
		sourceConnections << connect(source, &DataSource::selectionChanged, this, &DataSourcesWindow::refreshSelection);
		sourceConnections << connect(source, &DataSource::statusChanged, this, &DataSourcesWindow::refreshStatus);
	}
	refreshStatus();
	refreshTable();
}

void DataSourcesWindow::refreshTable()
{
	updating = true;
	grid->clear();
	if (current) {
		const DataTable &t = current->table();
		grid->setColumnCount(int(t.columns.size()));
		grid->setHorizontalHeaderLabels(t.columns);
		grid->setRowCount(int(t.rows.size()));
		for (int r = 0; r < t.rows.size(); r++)
			for (int c = 0; c < t.columns.size(); c++)
				grid->setItem(r, c, new QTableWidgetItem(t.value(r, c).simplified()));
		grid->resizeColumnsToContents();
		for (int c = 0; c < grid->columnCount(); c++)
			grid->setColumnWidth(c, std::min(grid->columnWidth(c), 360));
	} else {
		grid->setRowCount(0);
		grid->setColumnCount(0);
	}
	updating = false;
	refreshSelection();
}

void DataSourcesWindow::refreshSelection()
{
	if (!current)
		return;
	updating = true;
	const int row = current->selectedRow();
	if (row < grid->rowCount()) {
		grid->selectRow(row);
		if (QTableWidgetItem *item = grid->item(row, 0))
			grid->scrollToItem(item);
	}
	updating = false;
}

void DataSourcesWindow::refreshStatus()
{
	updating = true;
	if (current) {
		const DataSource::Settings &s = current->settings();
		location->setText(s.location);
		error->setText(current->error().isEmpty() ? QString() : tr("ERROR: %1").arg(current->error()));
		tableBox->clear();
		tableBox->addItems(current->tables());
		tableBox->setCurrentIndex(std::max(0, int(current->tables().indexOf(s.table))));
		autoNext->setChecked(s.autoNext);
		seconds->setValue(s.autoNextSeconds);
		loop->setChecked(s.loop);
		pause->setChecked(s.paused);
		refreshMs->setValue(s.refreshMs);
	} else {
		location->setText(tr("No data source yet: click + to add one (Excel/CSV, JSON or XML)."));
		error->clear();
		tableBox->clear();
	}
	updating = false;
}

void DataSourcesWindow::addSource(DataSource::Type type)
{
	DataSource::Settings s;
	s.type = type;
	s.name = defaultName(sources, type == DataSource::Type::Json  ? QStringLiteral("JSON")
				      : type == DataSource::Type::Xml ? QStringLiteral("XML")
								      : QStringLiteral("Excel"));
	if (!editSettings(this, &s, true))
		return; // Cancel leaves nothing behind
	DataSource *added = sources->add(s);
	current = added;
	rebuildTabs();
}

bool DataSourcesWindow::editSettings(QWidget *parent, DataSource::Settings *s, bool adding)
{
	QDialog dialog(parent);
	dialog.setWindowTitle(adding ? tr("Add Data Source") : tr("Edit Data Source"));
	dialog.setStyleSheet(QString::fromLatin1(PageDialog::styleSheet()));
	auto *pages = new QWidget(&dialog);
	pages->setObjectName("pagesHolder");
	auto *form = new FormPage(pages);
	auto *name = new QLineEdit(s->name, form);
	form->addRow(tr("Name"), name, true);
	auto *row = new QHBoxLayout;
	auto *where = new QLineEdit(s->location, form);
	where->setMinimumWidth(460);
	where->setPlaceholderText(s->type == DataSource::Type::Json  ? QStringLiteral("http://127.0.0.1:18452/operacao.json")
				  : s->type == DataSource::Type::Xml ? QStringLiteral("http://localhost/api/state.xml")
								     : tr("Excel (.xlsx) or CSV file"));
	auto *browse = new QPushButton(tr("Browse"), form);
	row->addWidget(where, 1);
	row->addWidget(browse);
	form->addRow(tr("URL/Filename"), row, true);
	QLineEdit *xpath = nullptr;
	if (s->type == DataSource::Type::Xml) {
		xpath = new QLineEdit(s->xpath, form);
		xpath->setPlaceholderText(QStringLiteral("/state/inputs/input[@shortTitle='ANIMAIS']"));
		form->addRow(tr("XPath"), xpath, true);
	}
	QCheckBox *headers = nullptr;
	if (s->type == DataSource::Type::Excel) {
		headers = new QCheckBox(tr("Use first row as column names"), form);
		headers->setChecked(s->firstRowHeaders);
		form->addField(headers);
	}
	form->addNote(s->type == DataSource::Type::Json
			      ? tr("A list of objects: each object is one row, each key a column.")
		      : s->type == DataSource::Type::Xml
			      ? tr("Each element the XPath selects is a row; its attributes and child elements are the columns.")
			      : tr("Excel 2007+ (.xlsx) or CSV. Saving the file updates the titles."));
	QObject::connect(browse, &QPushButton::clicked, &dialog, [&dialog, where, s] {
		const QString filter = s->type == DataSource::Type::Json  ? tr("JSON (*.json);;All files (*)")
				       : s->type == DataSource::Type::Xml ? tr("XML (*.xml);;All files (*)")
									  : tr("Excel / CSV (*.xlsx *.csv *.txt);;All files (*)");
		const QString file = QFileDialog::getOpenFileName(&dialog, tr("Browse"), QFileInfo(where->text()).absolutePath(), filter);
		if (!file.isEmpty())
			where->setText(QDir::toNativeSeparators(file));
	});

	// Same look as the other windows: the page, then a footer with OK / Cancel.
	auto *footer = new QWidget(&dialog);
	footer->setObjectName("footer");
	footer->setAttribute(Qt::WA_StyledBackground);
	footer->setFixedHeight(58);
	auto *fl = new QHBoxLayout(footer);
	fl->setContentsMargins(16, 0, 16, 0);
	fl->addStretch(1);
	auto *ok = new QPushButton(tr("OK"), footer);
	auto *cancel = new QPushButton(tr("Cancel"), footer);
	ok->setDefault(true);
	fl->addWidget(ok);
	fl->addWidget(cancel);
	auto *pageLayout = new QVBoxLayout(pages);
	pageLayout->setContentsMargins(0, 0, 0, 0);
	pageLayout->addWidget(form);
	auto *layout = new QVBoxLayout(&dialog);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(pages, 1);
	layout->addWidget(footer);
	pages->setStyleSheet(QStringLiteral("QWidget#pagesHolder, QWidget#pagesHolder QWidget { background: #23262E; color: #E7EAF0; }"
					    "QLineEdit { background: #1B1D23; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 4px 8px; }"
					    "QPushButton { background: #3A4050; border: 1px solid #4A5163; border-radius: 6px; padding: 5px 14px; }"
					    "QLabel#hint { color: #8A949F; }"));
	dialog.resize(820, 300);

	QObject::connect(ok, &QPushButton::clicked, &dialog, [&dialog, where] {
		if (where->text().trimmed().isEmpty()) {
			where->setFocus();
			return;
		}
		dialog.accept();
	});
	QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
	if (dialog.exec() != QDialog::Accepted)
		return false;
	s->name = name->text().trimmed().isEmpty() ? s->name : name->text().trimmed();
	QString loc = where->text().trimmed();
	if (!loc.startsWith(QLatin1String("http"), Qt::CaseInsensitive))
		loc = QDir::fromNativeSeparators(loc);
	s->location = loc;
	if (headers)
		s->firstRowHeaders = headers->isChecked();
	if (xpath)
		s->xpath = xpath->text().trimmed();
	return true;
}

void DataSourcesWindow::showWindow(DataSources *sources, QWidget *parent)
{
	static QPointer<DataSourcesWindow> window;
	if (!window) {
		window = new DataSourcesWindow(sources, parent);
		window->setAttribute(Qt::WA_DeleteOnClose);
	}
	window->show();
	window->raise();
	window->activateWindow();
}
