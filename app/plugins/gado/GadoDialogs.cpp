#include "GadoDialogs.hpp"

#include "PluginApi.hpp"

#include <QApplication>
#include <QClipboard>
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
#include <QDir>
#include <QFrame>
#include <QSize>
#include <QSpinBox>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QSettings>
#include <QTableWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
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
		form->addRow(tr("Auction name:"), name);
		form->addRow(tr("Place:"), place);
		right->addLayout(form);

		// Phones for bids (as the GC shows them): description and number, in order.
		phonesBox = new QFrame(this);
		phonesBox->setObjectName(QStringLiteral("phonesBox"));
		phonesBox->setStyleSheet(QStringLiteral("#phonesBox { border: 1px solid #3A4150; border-radius: 6px; }"));
		auto *pb = new QVBoxLayout(phonesBox);
		auto *head = new QHBoxLayout;
		auto *phonesTitle = new QLabel(tr("Phones for bids — the numbers shown on the auction's screen."), phonesBox);
		phonesTitle->setStyleSheet(QStringLiteral("font-weight: 600;"));
		head->addWidget(phonesTitle, 1);
		auto *newPhone = new QPushButton(tr("New phone"), phonesBox);
		head->addWidget(newPhone);
		pb->addLayout(head);
		phoneRows = new QVBoxLayout;
		phoneRows->setSpacing(4);
		pb->addLayout(phoneRows);
		right->addWidget(phonesBox);
		connect(newPhone, &QPushButton::clicked, this, [this] {
			phones.push_back({});
			showPhones();
			if (!phoneEdits.isEmpty())
				phoneEdits.last()->setFocus();
		});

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
		for (QWidget *w : std::initializer_list<QWidget *>{name, place, phonesBox, lots, importButton})
			w->setEnabled(has);
		const Gado::Auction a = has ? data.auctions[row] : Gado::Auction();
		name->setText(a.name);
		place->setText(a.place);
		phones = a.phones;
		showPhones();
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
		for (const Gado::Phone &p : phones)
			if (!p.description.trimmed().isEmpty() || !p.number.trimmed().isEmpty())
				a.phones.push_back({p.description.trimmed(), p.number.trimmed()});
		a.lots.clear();
		for (int r = 0; r < lots->rowCount(); r++) {
			auto cell = [this, r](int c) { return lots->item(r, c) ? lots->item(r, c)->text().trimmed() : QString(); };
			Gado::Lot l{cell(0), cell(1), Gado::parse(cell(2))};
			if (!l.number.isEmpty() || !l.animals.isEmpty())
				a.lots.push_back(l);
		}
	}

	// One row per phone: description (upper case), number (00 0.0000-0000), up, down, remove.
	void showPhones()
	{
		while (QLayoutItem *item = phoneRows->takeAt(0)) {
			if (QLayout *l = item->layout()) {
				while (QLayoutItem *inner = l->takeAt(0)) {
					delete inner->widget();
					delete inner;
				}
			}
			delete item->widget();
			delete item;
		}
		phoneEdits.clear();
		if (phones.isEmpty()) {
			auto *none = new QLabel(tr("No phone yet."), phonesBox);
			none->setStyleSheet(QStringLiteral("color: #9AA3B2;"));
			phoneRows->addWidget(none);
		}
		for (int i = 0; i < phones.size(); i++) {
			auto *row = new QHBoxLayout;
			auto *description = new QLineEdit(phones[i].description, phonesBox);
			description->setPlaceholderText(tr("Description (e.g. BIDS 1)"));
			auto *number = new QLineEdit(phones[i].number, phonesBox);
			number->setPlaceholderText(QStringLiteral("00 0.0000-0000"));
			connect(description, &QLineEdit::textEdited, this, [this, i, description](const QString &t) {
				const int at = description->cursorPosition();
				description->setText(t.toUpper());
				description->setCursorPosition(at);
				phones[i].description = t.toUpper();
			});
			connect(number, &QLineEdit::textEdited, this, [this, i, number](const QString &t) {
				const QString masked = Gado::phone(t);
				number->setText(masked);
				phones[i].number = masked;
			});
			row->addWidget(description, 3);
			row->addWidget(number, 2);
			auto button = [this, row](const QString &text, bool enabled, std::function<void()> act) {
				auto *b = new QPushButton(text, phonesBox);
				b->setEnabled(enabled);
				connect(b, &QPushButton::clicked, this, [this, act] {
					act();
					QMetaObject::invokeMethod(this, [this] { showPhones(); }, Qt::QueuedConnection); // not while in its own click
				});
				row->addWidget(b);
			};
			button(tr("Up"), i > 0, [this, i] { phones.swapItemsAt(i, i - 1); });
			button(tr("Down"), i + 1 < phones.size(), [this, i] { phones.swapItemsAt(i, i + 1); });
			button(tr("Remove"), true, [this, i] { phones.removeAt(i); });
			phoneRows->addLayout(row);
			phoneEdits << description;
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
	QFrame *phonesBox;
	QVBoxLayout *phoneRows;
	QVector<Gado::Phone> phones; // of the auction shown
	QList<QLineEdit *> phoneEdits;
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

bool editSettings(obsmix::Host *host, Gado::Recording *recording, QWidget *parent)
{
	QDialog dialog(parent);
	dialog.setWindowTitle(QObject::tr("Cattle auction — Settings"));
	dialog.resize(760, 500);
	auto *root = new QVBoxLayout(&dialog);
	auto *form = new QFormLayout;
	form->setVerticalSpacing(10);

	auto *folderRow = new QHBoxLayout;
	auto *folder = new QLineEdit(QDir::toNativeSeparators(recording->folder), &dialog);
	auto *browse = new QPushButton(QObject::tr("Browse..."), &dialog);
	folderRow->addWidget(folder, 1);
	folderRow->addWidget(browse);
	form->addRow(QObject::tr("Recording folder:"), folderRow);
	QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
		const QString picked = QFileDialog::getExistingDirectory(&dialog, QObject::tr("Recording folder"), folder->text());
		if (!picked.isEmpty())
			folder->setText(QDir::toNativeSeparators(picked));
	});

	auto *gc = new QComboBox(&dialog);
	gc->addItem(QObject::tr("(choose)"), QString());
	for (const obsmix::PluginInput &in : host->inputs())
		gc->addItem(QStringLiteral("%1  %2").arg(in.number, in.name), in.key);
	const int at = gc->findData(recording->gcInput);
	gc->setCurrentIndex(at < 0 ? 0 : at);
	form->addRow(QObject::tr("GC input:"), gc);

	auto *output = new QComboBox(&dialog);
	for (int i = 1; i <= 4; i++)
		output->addItem(QStringLiteral("Output %1").arg(i), i);
	output->setCurrentIndex(std::clamp(recording->output, 1, 4) - 1);
	form->addRow(QObject::tr("Record:"), output);

	auto *size = new QComboBox(&dialog);
	size->addItem(QObject::tr("The output's size"), QSize());
	size->addItem(QStringLiteral("1920x1080"), QSize(1920, 1080));
	size->addItem(QStringLiteral("1280x720"), QSize(1280, 720));
	size->addItem(QStringLiteral("854x480"), QSize(854, 480));
	const int sizeAt = size->findData(QSize(recording->width, recording->height));
	size->setCurrentIndex(recording->width > 0 && sizeAt >= 0 ? sizeAt : 0);
	form->addRow(QObject::tr("Size:"), size);

	auto *video = new QSpinBox(&dialog);
	video->setRange(1000, 60000);
	video->setSingleStep(1000);
	video->setSuffix(QStringLiteral(" kbps"));
	video->setValue(recording->videoKbps);
	form->addRow(QObject::tr("Video bitrate:"), video);

	auto *audio = new QComboBox(&dialog);
	for (int kbps : {128, 160, 192, 256, 320})
		audio->addItem(QStringLiteral("%1 kbps").arg(kbps), kbps);
	const int audioAt = audio->findData(recording->audioKbps);
	audio->setCurrentIndex(audioAt < 0 ? 1 : audioAt);
	form->addRow(QObject::tr("Audio bitrate:"), audio);
	root->addLayout(form);

	auto *note = new QLabel(QObject::tr("ENTER GC puts the GC input on Overlay 1 and records; TAKE GC OUT takes it off and the video is "
					    "saved in the folder as LOT-ANIMALS-WEIGHT.mp4. A List of this folder comes into the project "
					    "and gets each video by itself."),
				&dialog);
	note->setWordWrap(true);
	note->setStyleSheet(QStringLiteral("color: #9AA3B2;"));
	root->addWidget(note);

	// The addresses the GC reads, each with Copy.
	auto *links = new QFormLayout;
	links->setVerticalSpacing(10);
	auto link = [&](const QString &title, const QString &name) {
		const QString address = host->jsonUrl(name);
		auto *row = new QHBoxLayout;
		auto *url = new QLineEdit(address.isEmpty() ? QObject::tr("turn the Web Controller / API on in Settings") : address,
					  &dialog);
		url->setReadOnly(true);
		row->addWidget(url, 1);
		auto *copy = new QPushButton(QObject::tr("Copy"), &dialog);
		copy->setAutoDefault(false);
		copy->setEnabled(!address.isEmpty());
		QObject::connect(copy, &QPushButton::clicked, copy, [address, copy] {
			QApplication::clipboard()->setText(address);
			copy->setText(QObject::tr("Copied"));
			QTimer::singleShot(1200, copy, [copy] { copy->setText(QObject::tr("Copy")); });
		});
		row->addWidget(copy);
		links->addRow(title, row);
	};
	link(QObject::tr("JSON for the GC (operation):"), QStringLiteral("gado"));
	link(QObject::tr("JSON of the phones (one at a time):"), QStringLiteral("gado-telefones"));
	root->addSpacing(10);
	root->addLayout(links);
	root->addStretch(1);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	root->addWidget(buttons);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (dialog.exec() != QDialog::Accepted)
		return false;
	recording->folder = QDir::cleanPath(QDir::fromNativeSeparators(folder->text().trimmed()));
	if (folder->text().trimmed().isEmpty())
		recording->folder.clear();
	recording->gcInput = gc->currentData().toString();
	recording->output = output->currentData().toInt();
	const QSize s = size->currentData().toSize();
	recording->width = s.isValid() ? s.width() : 0;
	recording->height = s.isValid() ? s.height() : 0;
	recording->videoKbps = video->value();
	recording->audioKbps = audio->currentData().toInt();
	return true;
}

} // namespace GadoDialogs
