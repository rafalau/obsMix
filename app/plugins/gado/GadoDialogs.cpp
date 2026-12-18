#include "GadoDialogs.hpp"

#include "PluginApi.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <thread>

namespace {

// The auctions window: auctions on the left, the chosen one's details and lots on the right.
class AuctionsDialog : public QDialog {
public:
	AuctionsDialog(obsmix::Host *host, const Gado::Data &start, QWidget *parent) : QDialog(parent), host(host), data(start)
	{
		setWindowTitle(tr("Cattle auction — Auctions"));
		resize(980, 620);
		auto *root = new QHBoxLayout(this);

		auto *left = new QVBoxLayout;
		list = new QListWidget(this);
		left->addWidget(list, 1);
		auto *add = new QPushButton(tr("New auction"), this);
		auto *remove = new QPushButton(tr("Remove auction"), this);
		left->addWidget(add);
		left->addWidget(remove);
		root->addLayout(left, 1);

		auto *right = new QVBoxLayout;
		auto *form = new QFormLayout;
		name = new QLineEdit(this);
		place = new QLineEdit(this);
		phones = new QPlainTextEdit(this);
		phones->setFixedHeight(70);
		form->addRow(tr("Auction name:"), name);
		form->addRow(tr("Place:"), place);
		form->addRow(tr("Phones (one per line):"), phones);
		right->addLayout(form);

		lots = new QTableWidget(0, 3, this);
		lots->setHorizontalHeaderLabels({tr("Lot"), tr("Animals / quantity"), tr("Weight (kg)")});
		lots->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
		lots->verticalHeader()->setVisible(false);
		right->addWidget(lots, 1);
		auto *lotButtons = new QHBoxLayout;
		auto *addLot = new QPushButton(tr("Add lot"), this);
		auto *removeLot = new QPushButton(tr("Remove lot"), this);
		importButton = new QPushButton(tr("Import Excel / CSV..."), this);
		lotButtons->addWidget(addLot);
		lotButtons->addWidget(removeLot);
		lotButtons->addStretch(1);
		lotButtons->addWidget(importButton);
		right->addLayout(lotButtons);
		message = new QLabel(this);
		message->setWordWrap(true);
		right->addWidget(message);
		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
		right->addWidget(buttons);
		root->addLayout(right, 3);

		for (const Gado::Auction &a : data.auctions)
			list->addItem(a.name);
		connect(list, &QListWidget::currentRowChanged, this, [this](int row) {
			store();
			shown = row;
			show(row);
		});
		connect(add, &QPushButton::clicked, this, [this] {
			store();
			Gado::Auction a;
			a.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
			a.name = tr("New auction");
			data.auctions.push_back(a);
			list->addItem(a.name);
			list->setCurrentRow(list->count() - 1);
			name->setFocus();
			name->selectAll();
		});
		connect(remove, &QPushButton::clicked, this, [this] {
			const int row = list->currentRow();
			if (row < 0)
				return;
			shown = -1;
			data.auctions.removeAt(row);
			delete list->takeItem(row);
			show(list->currentRow());
			shown = list->currentRow();
		});
		connect(name, &QLineEdit::textEdited, this, [this](const QString &t) {
			if (QListWidgetItem *item = list->currentItem())
				item->setText(t);
		});
		connect(addLot, &QPushButton::clicked, this, [this] {
			const int row = lots->rowCount();
			lots->insertRow(row);
			for (int c = 0; c < 3; c++)
				lots->setItem(row, c, new QTableWidgetItem);
			lots->setCurrentCell(row, 0);
			lots->editItem(lots->item(row, 0));
		});
		connect(removeLot, &QPushButton::clicked, this, [this] {
			if (lots->currentRow() >= 0)
				lots->removeRow(lots->currentRow());
		});
		connect(importButton, &QPushButton::clicked, this, [this] { importLots(); });
		connect(buttons, &QDialogButtonBox::accepted, this, [this] {
			store();
			accept();
		});
		connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

		int current = 0;
		for (int i = 0; i < data.auctions.size(); i++)
			if (data.auctions[i].id == data.currentId)
				current = i;
		list->setCurrentRow(data.auctions.isEmpty() ? -1 : current);
		if (data.auctions.isEmpty())
			show(-1);
	}

	Gado::Data result() const { return data; }

private:
	void show(int row)
	{
		const bool has = row >= 0 && row < data.auctions.size();
		for (QWidget *w : std::initializer_list<QWidget *>{name, place, phones, lots, importButton})
			w->setEnabled(has);
		const Gado::Auction a = has ? data.auctions[row] : Gado::Auction();
		name->setText(a.name);
		place->setText(a.place);
		phones->setPlainText(a.phones.join(QLatin1Char('\n')));
		lots->setRowCount(0);
		for (const Gado::Lot &l : a.lots) {
			const int r = lots->rowCount();
			lots->insertRow(r);
			lots->setItem(r, 0, new QTableWidgetItem(l.number));
			lots->setItem(r, 1, new QTableWidgetItem(l.animals));
			lots->setItem(r, 2, new QTableWidgetItem(l.weight > 0 ? Gado::weight(l.weight) : QString()));
		}
		message->clear();
	}

	void store()
	{
		if (shown < 0 || shown >= data.auctions.size())
			return;
		Gado::Auction &a = data.auctions[shown];
		a.name = name->text().trimmed();
		a.place = place->text().trimmed();
		a.phones.clear();
		for (const QString &p : phones->toPlainText().split(QLatin1Char('\n')))
			if (!p.trimmed().isEmpty())
				a.phones << p.trimmed();
		a.lots.clear();
		for (int r = 0; r < lots->rowCount(); r++) {
			auto cell = [this, r](int c) { return lots->item(r, c) ? lots->item(r, c)->text().trimmed() : QString(); };
			Gado::Lot l{cell(0), cell(1), Gado::parse(cell(2))};
			if (!l.number.isEmpty() || !l.animals.isEmpty())
				a.lots.push_back(l);
		}
	}

	void importLots()
	{
		QSettings settings;
		const QString path = QFileDialog::getOpenFileName(this, tr("Import lots"), settings.value("gado/importDir").toString(),
								  tr("Excel or CSV (*.xlsx *.csv)"));
		if (path.isEmpty())
			return;
		settings.setValue("gado/importDir", QFileInfo(path).absolutePath());
		message->setText(tr("Reading..."));
		importButton->setEnabled(false);
		QPointer<AuctionsDialog> self(this);
		std::thread([self, host = host, path] {
			QString error;
			const QVector<Gado::Lot> read = Gado::lotsFromTable(host->readTable(path, &error));
			QMetaObject::invokeMethod(qApp, [self, read, error] {
				if (self)
					self->imported(read, error);
			}, Qt::QueuedConnection);
		}).detach();
	}

	void imported(const QVector<Gado::Lot> &read, const QString &error)
	{
		importButton->setEnabled(true);
		if (read.isEmpty()) {
			message->setText(error.isEmpty() ? tr("No lot found in this file (columns: lot, animals, weight).")
							 : tr("Could not read the file: %1").arg(error));
			return;
		}
		for (const Gado::Lot &l : read) {
			const int r = lots->rowCount();
			lots->insertRow(r);
			lots->setItem(r, 0, new QTableWidgetItem(l.number));
			lots->setItem(r, 1, new QTableWidgetItem(l.animals));
			lots->setItem(r, 2, new QTableWidgetItem(l.weight > 0 ? Gado::weight(l.weight) : QString()));
		}
		message->setText(tr("%n lots imported.", nullptr, int(read.size())));
	}

	obsmix::Host *host;
	Gado::Data data;
	int shown = -1;
	QListWidget *list;
	QLineEdit *name, *place;
	QPlainTextEdit *phones;
	QTableWidget *lots;
	QPushButton *importButton;
	QLabel *message;
};

} // namespace

namespace GadoDialogs {

bool editAuctions(obsmix::Host *host, Gado::Data *data, QWidget *parent)
{
	AuctionsDialog dialog(host, *data, parent);
	if (dialog.exec() != QDialog::Accepted)
		return false;
	const QString current = data->currentId;
	*data = dialog.result();
	bool found = false;
	for (const Gado::Auction &a : data->auctions)
		found = found || a.id == current;
	if (!found)
		data->currentId = data->auctions.isEmpty() ? QString() : data->auctions.first().id;
	return true;
}

// The GC: a title of the project and, for each value, the field that shows it.
bool editOutput(obsmix::Host *host, Gado::Output *output, QWidget *parent)
{
	QDialog dialog(parent);
	dialog.setWindowTitle(QObject::tr("Cattle auction — GC"));
	dialog.resize(520, 480);
	auto *root = new QVBoxLayout(&dialog);
	auto *form = new QFormLayout;
	auto *title = new QComboBox(&dialog);
	form->addRow(QObject::tr("Title:"), title);
	root->addLayout(form);
	auto *note = new QLabel(QObject::tr("Each value goes to the field chosen for it (None: not sent)."), &dialog);
	note->setWordWrap(true);
	root->addWidget(note);
	auto *fieldsForm = new QFormLayout;
	root->addLayout(fieldsForm);
	QVector<QComboBox *> boxes;
	for (const Gado::Value &v : Gado::values()) {
		auto *box = new QComboBox(&dialog);
		fieldsForm->addRow(QObject::tr(v.label) + QLatin1Char(':'), box);
		boxes << box;
	}
	root->addStretch(1);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	root->addWidget(buttons);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

	QList<obsmix::PluginInput> titles;
	for (const obsmix::PluginInput &in : host->inputs())
		if (in.title)
			titles << in;
	title->addItem(QObject::tr("(none)"));
	for (const obsmix::PluginInput &in : titles)
		title->addItem(QStringLiteral("%1  %2").arg(in.number, in.name), in.key);
	const int at = title->findData(output->titleKey);
	title->setCurrentIndex(at < 0 ? 0 : at);

	// The fields of the title chosen; a value already set keeps its field, a new one takes the field named like it.
	auto fill = [&, first = true]() mutable {
		const int index = title->currentIndex() - 1;
		const QStringList fields = index >= 0 ? titles[index].fields : QStringList();
		for (int i = 0; i < boxes.size(); i++) {
			const Gado::Value &v = Gado::values()[i];
			QComboBox *box = boxes[i];
			box->clear();
			box->addItem(QObject::tr("None"));
			for (const QString &f : fields)
				box->addItem(f.endsWith(QLatin1String(".Text")) ? f.chopped(5) : f, f);
			QString want = first ? output->fields.value(QLatin1String(v.id)).toString() : QString();
			if (want.isEmpty())
				for (const QString &f : fields)
					if (f.startsWith(QLatin1String(v.fieldHint), Qt::CaseInsensitive)) {
						want = f;
						break;
					}
			const int found = box->findData(want);
			box->setCurrentIndex(found < 0 ? 0 : found);
			box->setEnabled(index >= 0);
		}
		first = false;
	};
	fill();
	QObject::connect(title, &QComboBox::currentIndexChanged, &dialog, [&fill] { fill(); });
	if (dialog.exec() != QDialog::Accepted)
		return false;
	output->titleKey = title->currentData().toString();
	output->fields = {};
	for (int i = 0; i < boxes.size(); i++)
		if (!boxes[i]->currentData().toString().isEmpty())
			output->fields.insert(QLatin1String(Gado::values()[i].id), boxes[i]->currentData().toString());
	return true;
}

} // namespace GadoDialogs
