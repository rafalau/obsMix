#include <functional>
#include <vector>
#include <QSettings>
#include "GadoDialogs.hpp"

#include "PluginApi.hpp"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QIcon>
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
#include <QTabBar>
#include <QTabWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <thread>

namespace {

// Both windows: cards on the graphite page, small captions over the fields, one violet button (OK).
const char *Look = R"(
QDialog { background: #23262E; }
QLabel { background: transparent; }
QFrame#card { background: #2A2E37; border: 1px solid #3A4150; border-radius: 10px; }
QFrame#side { background: #1B1D23; border: none; }
QLabel#title { font-size: 11pt; font-weight: 700; color: #FFFFFF; }
QLabel#caption { color: #9AA3B2; font-size: 8pt; font-weight: 600; }
QLabel#hint { color: #9AA3B2; font-size: 9pt; }
QLabel#count { background: #3A2F6B; color: #D9CFFF; border-radius: 9px; padding: 1px 9px; font-size: 9pt; font-weight: 700; }
QLineEdit, QComboBox, QSpinBox { min-height: 22px; }
QLineEdit:read-only { color: #C9D1DD; }
QPushButton { padding: 5px 14px; min-height: 18px; }
QPushButton#primary { background: #8B6CFF; border-color: #8B6CFF; color: #FFFFFF; font-weight: 700; min-width: 90px; }
QPushButton#primary:hover { background: #9C80FF; }
QPushButton#cancel { min-width: 90px; }
QPushButton#small { padding: 5px 8px; }
QPushButton#danger { background: transparent; border-color: #5A3A3E; color: #FF8A80; }
QPushButton#danger:hover { background: #B3261E; border-color: #B3261E; color: #FFFFFF; }
QPushButton#danger:disabled { border-color: #3A4050; color: #6A7285; }
QWidget#tabPage { background: #23262E; }
QTabWidget::pane { border: none; border-top: 1px solid #3A4150; }
QTabBar { background: transparent; qproperty-drawBase: 0; }
QTabBar::tab { background: transparent; color: #9AA3B2; font-weight: 600; padding: 8px 18px; border: none; border-bottom: 3px solid transparent; }
QTabBar::tab:hover { color: #FFFFFF; }
QTabBar::tab:selected { color: #FFFFFF; border-bottom-color: #8B6CFF; }
QListWidget { background: transparent; border: none; outline: 0; }
QListWidget::item { padding: 9px 10px; border-radius: 6px; margin-bottom: 2px; color: #C9D1DD; }
QListWidget::item:hover { background: #2A2E37; }
QListWidget::item:selected { background: #3A2F6B; color: #FFFFFF; border-left: 3px solid #8B6CFF; }
QTableWidget { background: #1F2229; alternate-background-color: #282C36; border: 1px solid #3A4150; border-radius: 8px; outline: 0;
	gridline-color: transparent; selection-background-color: #4A3C8C; selection-color: #FFFFFF; }
QTableWidget::item { padding: 0 12px; border: none; }
QTableWidget::item:hover { background: #343A47; }
QTableWidget::item:selected { background: #4A3C8C; color: #FFFFFF; }
QTableWidget QLineEdit { background: #15171C; border: 2px solid #8B6CFF; border-radius: 0; padding: 0 10px; min-height: 0; }
QHeaderView { background: #1B1D23; border-top-left-radius: 8px; border-top-right-radius: 8px; }
QHeaderView::section { background: #1B1D23; color: #9AA3B2; font-size: 8pt; font-weight: 700; padding: 8px 12px; border: none;
	border-bottom: 2px solid #8B6CFF; }
)";

QLabel *label(const QString &text, const char *kind, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QLatin1String(kind));
	return l;
}

QPushButton *button(const QString &text, const char *kind, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setObjectName(QLatin1String(kind));
	b->setAutoDefault(false);
	return b;
}

// A card: its title on the left of the first row, and room for more on the right.
QVBoxLayout *card(QFrame *frame, const QString &title, QHBoxLayout **head = nullptr)
{
	frame->setObjectName(QStringLiteral("card"));
	auto *box = new QVBoxLayout(frame);
	box->setContentsMargins(16, 12, 16, 14);
	box->setSpacing(10);
	auto *row = new QHBoxLayout;
	row->setSpacing(8);
	row->addWidget(label(title, "title", frame));
	box->addLayout(row);
	if (head)
		*head = row;
	else
		row->addStretch(1);
	return box;
}

// A small caption over its field.
QVBoxLayout *captioned(const QString &caption, QWidget *field, QWidget *parent)
{
	auto *box = new QVBoxLayout;
	box->setSpacing(4);
	box->addWidget(label(caption, "caption", parent));
	box->addWidget(field);
	return box;
}

// Cancel and OK, on the right.
void footer(QHBoxLayout *row, QDialog *dialog, std::function<void()> ok)
{
	auto *cancel = button(QObject::tr("Cancel"), "cancel", dialog);
	auto *accept = button(QObject::tr("OK"), "primary", dialog);
	row->addWidget(cancel);
	row->addWidget(accept);
	QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
	QObject::connect(accept, &QPushButton::clicked, dialog, [ok] { ok(); });
}

// The auctions window: auctions on the left, the chosen one's details and lots on the right.
class AuctionsDialog : public QDialog {
public:
	AuctionsDialog(obsmix::Host *host, const Gado::Data &start, QWidget *parent) : QDialog(parent), host(host), data(start)
	{
		setWindowTitle(tr("Cattle auction — Auctions"));
		setStyleSheet(QLatin1String(Look));
		resize(1080, 760);
		auto *root = new QHBoxLayout(this);
		root->setContentsMargins(0, 0, 0, 0);
		root->setSpacing(0);

		auto *side = new QFrame(this);
		side->setObjectName(QStringLiteral("side"));
		side->setFixedWidth(240);
		auto *left = new QVBoxLayout(side);
		left->setContentsMargins(14, 16, 14, 16);
		left->setSpacing(8);
		left->addWidget(label(tr("Auctions"), "title", side));
		list = new QListWidget(side);
		left->addWidget(list, 1);
		auto *add = button(tr("New auction"), "add", side);
		auto *remove = button(tr("Remove auction"), "danger", side);
		left->addWidget(add);
		left->addWidget(remove);
		root->addWidget(side);

		auto *right = new QVBoxLayout;
		right->setContentsMargins(16, 16, 16, 16);
		right->setSpacing(12);
		auto *details = new QFrame(this);
		auto *form = card(details, tr("Auction"));
		name = new QLineEdit(details);
		place = new QLineEdit(details);
		auto *fields = new QHBoxLayout;
		fields->setSpacing(12);
		fields->addLayout(captioned(tr("NAME"), name, details), 1);
		fields->addLayout(captioned(tr("PLACE"), place, details), 1);
		form->addLayout(fields);
		right->addWidget(details);

		// Phones for bids (as the GC shows them): description and number, in order.
		phonesBox = new QFrame(this);
		QHBoxLayout *phonesHead = nullptr;
		auto *pb = card(phonesBox, tr("Phones for bids"), &phonesHead);
		phonesHead->addWidget(label(tr("the numbers shown on the auction's screen"), "hint", phonesBox), 1);
		auto *newPhone = button(tr("New phone"), "add", phonesBox);
		phonesHead->addWidget(newPhone);
		phoneRows = new QVBoxLayout;
		phoneRows->setSpacing(6);
		pb->addLayout(phoneRows);
		right->addWidget(phonesBox);
		connect(newPhone, &QPushButton::clicked, this, [this] {
			phones.push_back({});
			showPhones();
			if (!phoneEdits.isEmpty())
				phoneEdits.last()->setFocus();
		});

		auto *lotsBox = new QFrame(this);
		QHBoxLayout *lotsHead = nullptr;
		auto *lb = card(lotsBox, tr("Lots"), &lotsHead);
		lotCount = label(QStringLiteral("0"), "count", lotsBox);
		lotsHead->addWidget(lotCount);
		lotsHead->addStretch(1);
		removeLot = button(tr("Remove lot"), "danger", lotsBox);
		addLot = button(tr("Add lot"), "add", lotsBox);
		importButton = button(tr("Import Excel / CSV / TXT..."), "add", lotsBox);
		lotsHead->addWidget(removeLot);
		lotsHead->addWidget(addLot);
		lotsHead->addWidget(importButton);
		lots = new QTableWidget(0, 3, lotsBox);
		lots->setHorizontalHeaderLabels({tr("LOT"), tr("ANIMALS / QUANTITY"), tr("WEIGHT (KG)")});
		lots->horizontalHeaderItem(0)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
		lots->horizontalHeaderItem(1)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
		lots->horizontalHeaderItem(2)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
		lots->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
		lots->horizontalHeader()->setStretchLastSection(false);
		lots->horizontalHeader()->setHighlightSections(false);
		lots->setColumnWidth(0, 110);
		lots->setColumnWidth(1, 330);
		lots->setColumnWidth(2, 150);
		lots->horizontalHeader()->restoreState(QSettings().value("gado/lotTableColumns").toByteArray());
		connect(lots->horizontalHeader(), &QHeaderView::sectionResized, this, [this] {
			QSettings().setValue("gado/lotTableColumns", lots->horizontalHeader()->saveState());
		});
		lots->verticalHeader()->setVisible(false);
		lots->verticalHeader()->setDefaultSectionSize(34);
		lots->setAlternatingRowColors(true); // easier to follow a lot across
		lots->setShowGrid(false);
		lots->setSelectionBehavior(QAbstractItemView::SelectRows);
		lots->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
		lb->addWidget(lots, 1);
		right->addWidget(lotsBox, 1);

		auto *bottom = new QHBoxLayout;
		bottom->setSpacing(8);
		message = label(QString(), "hint", this);
		message->setWordWrap(true);
		bottom->addWidget(message, 1);
		footer(bottom, this, [this] {
			store();
			accept();
		});
		right->addLayout(bottom);
		root->addLayout(right, 1);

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
			addRow({});
			lots->setCurrentCell(row, 0);
			lots->editItem(lots->item(row, 0));
		});
		connect(removeLot, &QPushButton::clicked, this, [this] {
			if (lots->currentRow() >= 0)
				lots->removeRow(lots->currentRow());
			countLots();
		});
		connect(importButton, &QPushButton::clicked, this, [this] { importLots(); });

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
		for (QWidget *w : std::initializer_list<QWidget *>{name, place, phonesBox, lots, importButton, addLot, removeLot})
			w->setEnabled(has);
		const Gado::Auction a = has ? data.auctions[row] : Gado::Auction();
		name->setText(a.name);
		place->setText(a.place);
		phones = a.phones;
		showPhones();
		lots->setRowCount(0);
		countLots();
		for (const Gado::Lot &l : a.lots)
			addRow(l);
		message->clear();
	}

	void addRow(const Gado::Lot &l)
	{
		const int r = lots->rowCount();
		lots->insertRow(r);
		auto *number = new QTableWidgetItem(l.number);
		QFont bold = lots->font();
		bold.setBold(true);
		number->setFont(bold);
		lots->setItem(r, 0, number);
		lots->setItem(r, 1, new QTableWidgetItem(l.animals));
		auto *weight = new QTableWidgetItem(l.weight > 0 ? Gado::weight(l.weight) : QString());
		weight->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
		lots->setItem(r, 2, weight);
		countLots();
	}

	void countLots() { lotCount->setText(QString::number(lots->rowCount())); }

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
			phoneRows->addWidget(label(tr("No phone yet."), "hint", phonesBox));
		}
		for (int i = 0; i < phones.size(); i++) {
			auto *row = new QHBoxLayout;
			row->setSpacing(6);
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
			auto phoneButton = [this, row](const QString &text, const char *kind, const QString &icon, bool enabled, std::function<void()> act) {
				auto *b = button(text, kind, phonesBox);
				if (!icon.isEmpty())
					b->setIcon(QIcon(icon));
				b->setEnabled(enabled);
				connect(b, &QPushButton::clicked, this, [this, act] {
					act();
					QMetaObject::invokeMethod(this, [this] { showPhones(); }, Qt::QueuedConnection); // not while in its own click
				});
				row->addWidget(b);
			};
			phoneButton(QString(), "small", QStringLiteral(":/obsmix/chevron-up.svg"), i > 0, [this, i] { phones.swapItemsAt(i, i - 1); });
			phoneButton(QString(), "small", QStringLiteral(":/obsmix/chevron.svg"), i + 1 < phones.size(), [this, i] { phones.swapItemsAt(i, i + 1); });
			phoneButton(tr("Remove"), "danger", QString(), true, [this, i] { phones.removeAt(i); });
			phoneRows->addLayout(row);
			phoneEdits << description;
		}
	}

	void importLots()
	{
		QSettings settings;
		const QString path = QFileDialog::getOpenFileName(this, tr("Import lots"),
								  settings.value("gado/importDir").toString(),
								  tr("Excel, CSV or TXT (*.xlsx *.csv *.txt)"));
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
		for (const Gado::Lot &l : read)
			addRow(l);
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
	QPushButton *importButton, *addLot, *removeLot;
	QLabel *message, *lotCount;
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
	dialog.setStyleSheet(QLatin1String(Look));
	dialog.resize(800, 700);
	auto *outer = new QVBoxLayout(&dialog);
	outer->setContentsMargins(16, 14, 16, 16);
	outer->setSpacing(12);
	auto *tabs = new QTabWidget(&dialog);
	tabs->setDocumentMode(true);
	outer->addWidget(tabs, 1);
	auto *general = new QWidget(tabs);
	general->setObjectName(QStringLiteral("tabPage"));
	tabs->addTab(general, QObject::tr("GC and recording"));
	// The plugin's shortcuts, kept by obsMix apart from its own (saved as they are given, not with OK).
	auto *shortcutsTab = new QWidget(tabs);
	shortcutsTab->setObjectName(QStringLiteral("tabPage"));
	auto *shortcutsBox = new QVBoxLayout(shortcutsTab);
	shortcutsBox->setContentsMargins(0, 12, 0, 0);
	if (QWidget *page = host->shortcutsPage(shortcutsTab))
		shortcutsBox->addWidget(page);
	tabs->addTab(shortcutsTab, QObject::tr("Shortcuts"));
	auto *root = new QVBoxLayout(general);
	root->setContentsMargins(0, 12, 0, 0);
	root->setSpacing(12);

	auto *gcCard = new QFrame(&dialog);
	auto *gcBox = card(gcCard, QObject::tr("GC"));
	auto *recordCard = new QFrame(&dialog);
	auto *recordBox = card(recordCard, QObject::tr("Recording of each lot"));
	auto *linksCard = new QFrame(&dialog);
	auto *linksBox = card(linksCard, QObject::tr("Addresses for the GC (JSON)"));
	for (QFrame *c : {gcCard, recordCard, linksCard})
		root->addWidget(c);

	auto *folderRow = new QHBoxLayout;
	folderRow->setSpacing(6);
	auto *folder = new QLineEdit(QDir::toNativeSeparators(recording->folder), &dialog);
	auto *browse = button(QObject::tr("Browse..."), "add", &dialog);
	folderRow->addWidget(folder, 1);
	folderRow->addWidget(browse);
	auto *folderBox = new QVBoxLayout;
	folderBox->setSpacing(4);
	folderBox->addWidget(label(QObject::tr("RECORDING FOLDER"), "caption", &dialog));
	folderBox->addLayout(folderRow);
	recordBox->addLayout(folderBox);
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
	gcBox->addLayout(captioned(QObject::tr("GC INPUT"), gc, &dialog));

	auto *output = new QComboBox(&dialog);
	for (int i = 1; i <= 4; i++)
		output->addItem(QStringLiteral("Output %1").arg(i), i);
	output->setCurrentIndex(std::clamp(recording->output, 1, 4) - 1);

	auto *size = new QComboBox(&dialog);
	size->addItem(QObject::tr("The output's size"), QSize());
	size->addItem(QStringLiteral("1920x1080"), QSize(1920, 1080));
	size->addItem(QStringLiteral("1280x720"), QSize(1280, 720));
	size->addItem(QStringLiteral("854x480"), QSize(854, 480));
	const int sizeAt = size->findData(QSize(recording->width, recording->height));
	size->setCurrentIndex(recording->width > 0 && sizeAt >= 0 ? sizeAt : 0);

	auto *video = new QSpinBox(&dialog);
	video->setRange(1000, 60000);
	video->setSingleStep(1000);
	video->setSuffix(QStringLiteral(" kbps"));
	video->setValue(recording->videoKbps);

	auto *audio = new QComboBox(&dialog);
	for (int kbps : {128, 160, 192, 256, 320})
		audio->addItem(QStringLiteral("%1 kbps").arg(kbps), kbps);
	const int audioAt = audio->findData(recording->audioKbps);
	audio->setCurrentIndex(audioAt < 0 ? 1 : audioAt);
	for (QWidget *w : std::initializer_list<QWidget *>{output, size, video, audio})
		w->setFixedHeight(32);
	auto *quality = new QHBoxLayout;
	quality->setSpacing(12);
	quality->addLayout(captioned(QObject::tr("RECORD"), output, &dialog), 1);
	quality->addLayout(captioned(QObject::tr("SIZE"), size, &dialog), 1);
	quality->addLayout(captioned(QObject::tr("VIDEO BITRATE"), video, &dialog), 1);
	quality->addLayout(captioned(QObject::tr("AUDIO BITRATE"), audio, &dialog), 1);
	recordBox->addLayout(quality);

	auto hint = [&dialog](const QString &text) {
		auto *l = label(text, "hint", &dialog);
		l->setWordWrap(true);
		return l;
	};
	gcBox->addWidget(hint(QObject::tr("ENTER GC puts this input on Overlay 1 and records; TAKE GC OUT takes it off and saves the video.")));
	recordBox->addWidget(hint(QObject::tr("Each video is saved as LOT-ANIMALS-WEIGHT.mp4. The folder comes into the project as a List that gets "
					      "each video by itself.")));

	// The addresses the GC reads, each with Copy.
	auto link = [&](const QString &title, const QString &name) {
		const QString address = host->jsonUrl(name);
		auto *row = new QHBoxLayout;
		row->setSpacing(6);
		auto *url = new QLineEdit(address.isEmpty() ? QObject::tr("turn the Web Controller / API on in Settings") : address,
					  &dialog);
		url->setReadOnly(true);
		row->addWidget(url, 1);
		auto *copy = button(QObject::tr("Copy"), "add", &dialog);
		copy->setEnabled(!address.isEmpty());
		QObject::connect(copy, &QPushButton::clicked, copy, [address, copy] {
			QApplication::clipboard()->setText(address);
			copy->setText(QObject::tr("Copied"));
			QTimer::singleShot(1200, copy, [copy] { copy->setText(QObject::tr("Copy")); });
		});
		row->addWidget(copy);
		linksBox->addWidget(label(title, "caption", &dialog));
		linksBox->addLayout(row);
	};
	link(QObject::tr("OPERATION"), QStringLiteral("gado"));
	link(QObject::tr("PHONES (one at a time)"), QStringLiteral("gado-telefones"));
	link(QObject::tr("CHOSEN NAME (NAME / PROFESSION)"), QStringLiteral("gado-nomes"));
	link(QObject::tr("ALL NAMES (a line per person)"), QStringLiteral("gado-nomes-lista"));
	link(QObject::tr("DESK: CHOSEN PHONES"), QStringLiteral("gado-mesa-telefones"));
	link(QObject::tr("DESK: CHOSEN DESCRIPTION"), QStringLiteral("gado-mesa-descricao"));
	link(QObject::tr("DESK: ALL PHONES"), QStringLiteral("gado-mesa-telefones-lista"));
	link(QObject::tr("DESK: ALL DESCRIPTIONS"), QStringLiteral("gado-mesa-descricao-lista"));
	auto *cyclePage = new QWidget(tabs);
	auto *cycleLayout = new QVBoxLayout(cyclePage);
	cycleLayout->addWidget(new QLabel(
		QObject::tr(
			"ENTER GC / TAKE GC OUT goes back and forth between these two. Besides the GC and the recording, it runs the actions below."),
		cyclePage));
	std::vector<std::function<void()>> saveCycle;
	auto actionTable = [&](const QString &title, QVector<Gado::GcAction> *actions) {
		cycleLayout->addWidget(new QLabel(title, cyclePage));
		auto *table = new QTableWidget(0, 4, cyclePage);
		table->setHorizontalHeaderLabels({QObject::tr("Function"), QObject::tr("Input"), QObject::tr("Value"),
						  QObject::tr("Duration (ms)")});
		table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
		table->setColumnWidth(0, 120);
		table->setColumnWidth(1, 260);
		auto addRow = [&, table](const Gado::GcAction &a) {
			int row = table->rowCount();
			table->insertRow(row);
			auto *function = new QComboBox(table);
			function->setEditable(true);
			function->addItems({"Cut", "Fade", "Merge", "Stinger1", "Stinger2", "Stinger3", "Stinger4",
					    "Play", "Pause", "Restart", "OverlayInput1In", "OverlayInput1Out"});
			function->setCurrentText(a.function);
			table->setCellWidget(row, 0, function);
			auto *input = new QComboBox(table);
			input->setEditable(true);
			input->addItem(QString(), QString());
			for (const auto &in : host->inputs()) {
				input->addItem(in.name, in.key);
			}
			int at = input->findData(a.input);
			if (at < 0) {
				at = input->findText(a.input);
			}
			if (at >= 0) {
				input->setCurrentIndex(at);
			} else {
				input->setEditText(a.input);
			}
			table->setCellWidget(row, 1, input);
			table->setItem(row, 2, new QTableWidgetItem(a.value));
			table->setItem(row, 3, new QTableWidgetItem(QString::number(a.durationMs)));
		};
		for (const auto &a : *actions) {
			addRow(a);
		}
		cycleLayout->addWidget(table, 1);
		auto *buttons = new QHBoxLayout;
		auto *add = new QPushButton(QObject::tr("Add action"), cyclePage),
		     *remove = new QPushButton(QObject::tr("Remove action"), cyclePage);
		buttons->addWidget(add);
		buttons->addWidget(remove);
		buttons->addStretch();
		cycleLayout->addLayout(buttons);
		QObject::connect(add, &QPushButton::clicked, &dialog,
				 [addRow] { addRow({QStringLiteral("Cut"), {}, {}, 0}); });
		QObject::connect(remove, &QPushButton::clicked, &dialog, [table] {
			if (table->currentRow() >= 0) {
				table->removeRow(table->currentRow());
			}
		});
		saveCycle.push_back([table, actions] {
			actions->clear();
			for (int row = 0; row < table->rowCount(); ++row) {
				const auto *function = static_cast<QComboBox *>(table->cellWidget(row, 0)),
					   *input = static_cast<QComboBox *>(table->cellWidget(row, 1));
				QString target = input->currentIndex() >= 0 &&
								 input->currentText() ==
									 input->itemText(input->currentIndex())
							 ? input->currentData().toString()
							 : input->currentText().trimmed();
				if (!function->currentText().trimmed().isEmpty()) {
					actions->push_back({function->currentText().trimmed(), target,
							    table->item(row, 2)->text(),
							    std::max(0, table->item(row, 3)->text().toInt())});
				}
			}
		});
	};
	actionTable(QObject::tr("ENTER GC"), &recording->inActions);
	actionTable(QObject::tr("TAKE GC OUT"), &recording->outActions);
	tabs->addTab(cyclePage, QObject::tr("GC actions"));
	root->addStretch(1);
	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(8);
	bottom->addStretch(1);
	footer(bottom, &dialog, [&dialog] { dialog.accept(); });
	outer->addLayout(bottom);
	if (dialog.exec() != QDialog::Accepted)
		return false;
	for (const auto &save : saveCycle) {
		save();
	}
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
