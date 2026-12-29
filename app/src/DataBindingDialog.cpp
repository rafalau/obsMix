#include "DataBindingDialog.hpp"

#include "DataSource.hpp"
#include "DataSourcesWindow.hpp"
#include "PageDialog.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

DataBindingDialog::DataBindingDialog(Engine *engine_, Input *input_, const QString &field_, QWidget *parent,
				     const TitleBinding *initial)
	: QDialog(parent),
	  engine(engine_),
	  input(input_),
	  field(field_)
{
	setWindowTitle(tr("Data Source — %1").arg(field));
	setStyleSheet(QString::fromLatin1(PageDialog::styleSheet()));
	resize(780, 470);

	auto *holder = new QWidget(this);
	holder->setObjectName("pagesHolder");
	holder->setStyleSheet(QStringLiteral(
		"QWidget#pagesHolder, QWidget#pagesHolder QWidget { background: #23262E; color: #E7EAF0; }"
		"QComboBox, QLineEdit, QPlainTextEdit { background: #1B1D23; color: #FFFFFF; border: 1px solid #4A5163; "
		"border-radius: 6px; padding: 4px 8px; }"
		"QPushButton { background: #3A4050; border: 1px solid #4A5163; border-radius: 6px; padding: 5px 14px; }"
		"QLabel#heading { font-weight: 600; color: #FFFFFF; }"));
	auto *form = new FormPage(holder);
	auto *sourceRow = new QHBoxLayout;
	source = new QComboBox(form);
	source->setMinimumWidth(320);
	auto *manage = new QPushButton(tr("Manage"), form);
	sourceRow->addWidget(source, 1);
	sourceRow->addWidget(manage);
	form->addRow(tr("Data Source"), sourceRow, true);
	table = new QComboBox(form);
	form->addRow(tr("Table"), table);
	column = new QComboBox(form);
	form->addRow(tr("Column"), column);
	row = new QComboBox(form);
	form->addRow(tr("Row"), row);
	format = new QLineEdit(form);
	form->addRow(tr("Format"), format);
	form->addSpacing(8);
	preview = new QPlainTextEdit(form);
	preview->setReadOnly(true);
	preview->setFixedHeight(90);
	form->addRow(tr("Preview"), preview, true);
	all = new QCheckBox(tr("Apply to all Fields in this Title"), form);
	form->addField(all);
	auto *hl = new QVBoxLayout(holder);
	hl->setContentsMargins(0, 0, 0, 0);
	hl->addWidget(form);

	auto *footer = new QWidget(this);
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
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(holder, 1);
	layout->addWidget(footer);

	const TitleBinding current = initial ? *initial : engine->titleBindings(input).value(field);
	all->setVisible(input != nullptr);
	format->setText(current.format.isEmpty() ? QStringLiteral("{0}") : current.format);
	fillSources();
	source->setCurrentIndex(std::max(0, source->findData(current.source)));
	fillColumns();
	column->setCurrentIndex(std::max(0, column->findText(current.column)));
	row->setCurrentIndex(std::max(0, row->findData(current.row)));
	updatePreview();

	connect(source, &QComboBox::currentIndexChanged, this, [this] {
		fillColumns();
		updatePreview();
	});
	for (QComboBox *box : {table, column, row})
		connect(box, &QComboBox::currentIndexChanged, this, &DataBindingDialog::updatePreview);
	connect(format, &QLineEdit::textChanged, this, &DataBindingDialog::updatePreview);
	connect(manage, &QPushButton::clicked, this, [this] { DataSourcesWindow::showWindow(engine->dataSources(), parentWidget()); });
	connect(engine->dataSources(), &DataSources::listChanged, this, [this] {
		const QString keep = source->currentData().toString();
		fillSources();
		source->setCurrentIndex(std::max(0, source->findData(keep)));
	});
	connect(engine->dataSources(), &DataSources::sourceChanged, this, [this](DataSource *s) {
		if (s->id() == source->currentData().toString()) {
			const QString keepColumn = column->currentText();
			const QVariant keepRow = row->currentData();
			fillColumns();
			column->setCurrentIndex(std::max(0, column->findText(keepColumn)));
			row->setCurrentIndex(std::max(0, row->findData(keepRow)));
			updatePreview();
		}
	});
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
}

void DataBindingDialog::fillSources()
{
	const QSignalBlocker block(source);
	source->clear();
	source->addItem(tr("None"), QString());
	for (DataSource *s : engine->dataSources()->all())
		source->addItem(s->settings().name, s->id());
}

void DataBindingDialog::fillColumns()
{
	const QSignalBlocker b1(table), b2(column), b3(row);
	table->clear();
	column->clear();
	row->clear();
	const DataSource *s = engine->dataSources()->find(source->currentData().toString());
	const bool on = s != nullptr;
	for (QWidget *w : std::initializer_list<QWidget *>{table, column, row, format, all})
		w->setEnabled(on);
	table->addItem(tr("Default"));
	column->addItem(QStringLiteral("Auto"));
	row->addItem(tr("Selected"), -1);
	if (!s)
		return;
	for (const QString &t : s->tables())
		if (t != s->typeName())
			table->addItem(t);
	column->addItems(s->table().columns);
	for (int i = 0; i < s->table().rows.size(); i++)
		row->addItem(QString::number(i + 1), i);
}

TitleBinding DataBindingDialog::binding() const
{
	TitleBinding b;
	b.source = source->currentData().toString();
	b.table = table->currentIndex() > 0 ? table->currentText() : QString();
	b.column = column->currentText();
	b.row = row->currentData().toInt();
	b.format = format->text();
	return b;
}

bool DataBindingDialog::applyToAll() const
{
	return all->isChecked();
}

void DataBindingDialog::updatePreview()
{
	const TitleBinding b = binding();
	preview->setPlainText(b.source.isEmpty() ? QString() : engine->bindingValue(input, field, b));
}
