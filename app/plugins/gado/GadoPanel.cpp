#include "GadoPanel.hpp"

#include "GadoDialogs.hpp"
#include "PluginApi.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QTableWidget>
#include <QFileDialog>
#include <QTextStream>
#include <QTreeView>
#include <QHeaderView>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QSettings>
#include <QRegularExpression>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QEvent>
#include <QFocusEvent>
#include <QCompleter>
#include <QFile>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QAbstractItemView>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <thread>

namespace {

// Keep the selected text LOT|ANIMALS|WEIGHT, with three resizable columns in the popup.
class LotDelegate : public QStyledItemDelegate {
public:
	using QStyledItemDelegate::QStyledItemDelegate;
	void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
	{
		QStyledItemDelegate::initStyleOption(option, index);
		if (index.column() == 0) {
			option->text = index.data(Qt::UserRole).toString();
		}
	}
};

const int BidSteps[] = {5, 10, 20, 50, 100, -10, -20};

QString stepText(int step)
{
	return step > 0 ? QStringLiteral("+%1").arg(step) : QString::number(step);
}

QString file(obsmix::Host *host)
{
	return host->dataFolder() + QStringLiteral("/gado.json");
}

QLabel *caption(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setStyleSheet(QStringLiteral("color: #9AA3B2; font-size: 8pt; font-weight: 600;"));
	return l;
}

} // namespace

GadoPanel::GadoPanel(obsmix::Host *host, QWidget *parent) : QWidget(parent), host(host)
{
	// Everything in a scroll area: a short panel scrolls instead of squeezing the fields.
	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(0, 0, 0, 0);
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *content = new QWidget(scroll);
	scroll->setWidget(content);
	outer->addWidget(scroll);
	auto *root = new QVBoxLayout(content);
	root->setContentsMargins(8, 6, 8, 6);
	root->setSpacing(6);

	auto *top = new QHBoxLayout;
	auctionBox = new QComboBox(this);
	top->addWidget(auctionBox, 1);
	auto *auctions = new QPushButton(tr("Auctions..."), this);
	top->addWidget(auctions);
	auto *settingsButton = new QPushButton(tr("Settings..."), this);
	top->addWidget(settingsButton);
	auto *pinButton = new QPushButton(tr("Always on Top"), this);
	pinButton->setObjectName(QStringLiteral("gadoAlwaysOnTop"));
	pinButton->setCheckable(true);
	pinButton->setFocusPolicy(Qt::NoFocus);

	connect(pinButton, &QPushButton::toggled, this, [this](bool on) { this->host->setPanelAlwaysOnTop(this, on); });
	connect(settingsButton, &QPushButton::clicked, this, [this] { showSettings(this); });
	root->addLayout(top);

	auto *chooseHead = new QHBoxLayout;
	chooseHead->addWidget(caption(tr("CHOOSE THE LOT (type its number)"), this), 1);
	chooseHead->addWidget(pinButton);
	root->addLayout(chooseHead);
	lotBox = new QComboBox(this);
	lotBox->setEditable(true); // type to find the lot
	lotBox->setInsertPolicy(QComboBox::NoInsert);
	auto *lotView = new QTreeView(lotBox);
	lotView->setObjectName(QStringLiteral("gadoLotColumns"));
	lotView->setRootIsDecorated(false);
	lotView->setItemsExpandable(false);
	lotView->setAllColumnsShowFocus(true);
	lotView->setItemDelegate(new LotDelegate(lotView));
	lotView->setMinimumWidth(520);
	lotBox->setModel(new QStandardItemModel(lotBox));
	lotBox->setView(lotView);
	auto *header = lotView->header();
	header->setSectionResizeMode(QHeaderView::Interactive);
	header->setStretchLastSection(false);
	header->setMinimumSectionSize(45);
	connect(header, &QHeaderView::sectionResized, this,
		[header] { QSettings().setValue("gado/lotPopupColumns", header->saveState()); });
	lotBox->setCompleter(nullptr); // prefix completion below also loads the remaining auction fields
	lotBox->setStyleSheet(QStringLiteral("QComboBox, QComboBox QLineEdit { font-size: 14pt; }"));
	root->addWidget(lotBox);

	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(6);
	grid->setVerticalSpacing(2);
	auto field = [this, grid](const QString &label, int row, int column, int span = 1) {
		grid->addWidget(caption(label, this), row * 2, column, 1, span);
		auto *edit = new QLineEdit(this);
		grid->addWidget(edit, row * 2 + 1, column, 1, span);
		return edit;
	};
	number = field(tr("LOT"), 0, 0);
	animals = field(tr("ANIMALS"), 0, 1);
	kg = field(tr("WEIGHT"), 0, 2);
	arroba = field(tr("WEIGHT @"), 1, 0);
	perKg = field(tr("R$ KG"), 1, 1);
	perArroba = field(tr("R$ @"), 1, 2);
	for (int c = 0; c < 3; c++)
		grid->setColumnStretch(c, 1);
	root->addLayout(grid);

	auto *bidHead = new QHBoxLayout;
	bidHead->addWidget(caption(tr("CURRENT BID  (type it and press Enter)"), this), 1);
	auto *currency = new QCheckBox(tr("Show R$ on the GC"), this);
	currency->setObjectName(QStringLiteral("gadoCurrency"));
	currency->setFocusPolicy(Qt::NoFocus);
	bidHead->addWidget(currency);
	root->addLayout(bidHead);
	connect(currency, &QCheckBox::toggled, this, [this](bool on) {
		data.showCurrency = on;
		changed();
		showValues();
		send();
	});
	bidEdit = new QLineEdit(this);
	bidEdit->setStyleSheet(QStringLiteral("font-size: 20pt; font-weight: 600;"));
	// The application event filter below handles focus and clicks for this field.
	root->addWidget(bidEdit);

	// The operator's entry cycle; calculated values remain reachable with a click.
	setFocusPolicy(Qt::ClickFocus);
	// Keep a neutral focus target: Enter must not redirect focus back to LOT.
	for (QWidget *w :
	     std::initializer_list<QWidget *>{auctionBox, auctions, settingsButton, lotBox, arroba, perKg, perArroba}) {
		w->setFocusPolicy(Qt::ClickFocus);
	}
	QWidget::setTabOrder(number, animals);
	QWidget::setTabOrder(animals, kg);
	QWidget::setTabOrder(kg, bidEdit);
	QWidget::setTabOrder(bidEdit, number);
	for (QLineEdit *e : {number, animals, kg, bidEdit, lotBox->lineEdit()}) {
		e->setObjectName(e == number    ? QStringLiteral("gadoLot")
				 : e == animals ? QStringLiteral("gadoAnimals")
				 : e == kg      ? QStringLiteral("gadoWeight")
				 : e == bidEdit ? QStringLiteral("gadoBid")
						: QStringLiteral("gadoChooseLot"));
	}
	// Also sees clicks on labels and other widgets which do not take focus themselves.

	auto *quick = new QGridLayout;
	quick->setSpacing(6);
	int i = 0;
	for (int step : BidSteps) {
		auto *b = new QPushButton(stepText(step), this);
		b->setFixedHeight(27);
		b->setFocusPolicy(Qt::NoFocus);
		b->setStyleSheet(step > 0 ? QStringLiteral("QPushButton { background: #7A1F1F; color: white; font-weight: 600; padding: 0 4px; }")
					  : QStringLiteral("QPushButton { background: #5A2A2A; color: white; font-weight: 600; padding: 0 4px; }"));
		connect(b, &QPushButton::clicked, this, [this, step] { setBid(std::max(0.0, bid + step)); });
		quick->addWidget(b, i / 5, i % 5);
		i++;
	}
	auto *zero = new QPushButton(tr("Zero"), this);
	zero->setFixedHeight(27);
	zero->setFocusPolicy(Qt::NoFocus);
	zero->setStyleSheet(QStringLiteral("QPushButton { background: #7A2E6E; color: white; font-weight: 600; padding: 0 4px; }"));
	connect(zero, &QPushButton::clicked, this, [this] { setBid(0); });
	quick->addWidget(zero, 1, 2, 1, 3);
	root->addLayout(quick);

	// The GC on air and the lot's recording (docs/48).
	root->addSpacing(8);
	auto *gcRow = new QHBoxLayout;
	gcButton = new QPushButton(this);
	gcButton->setFixedHeight(36);
	gcButton->setFocusPolicy(Qt::NoFocus);
	connect(gcButton, &QPushButton::clicked, this, [this] { onAir ? takeGcOut() : enterGc(); });
	gcRow->addWidget(gcButton, 3);
	discardButton = new QPushButton(tr("DISCARD"), this);
	discardButton->setStyleSheet(QStringLiteral("QPushButton { background: #B3261E; color: white; font-weight: 700; padding: 0 4px; }"
						    "QPushButton:disabled { background: #4A2320; color: #9A7F7D; }"));
	discardButton->setFixedHeight(36);
	discardButton->setFocusPolicy(Qt::NoFocus);
	connect(discardButton, &QPushButton::clicked, this, &GadoPanel::discardRecording);
	gcRow->addWidget(discardButton, 2);
	root->addLayout(gcRow);
	recLabel = new QLabel(this);
	recLabel->setWordWrap(true);
	root->addWidget(recLabel);
	cleanButton = new QPushButton(tr("RECORD PGM WITHOUT OVERLAYS"), this);
	cleanButton->setObjectName(QStringLiteral("gadoCleanRecord"));
	cleanButton->setMinimumHeight(32);
	cleanButton->setFocusPolicy(Qt::NoFocus);
	connect(cleanButton, &QPushButton::clicked, this, &GadoPanel::toggleCleanRecording);
	root->addWidget(cleanButton);
	cleanLabel = new QLabel(this);
	cleanLabel->setWordWrap(true);
	root->addWidget(cleanLabel);
	recTimer = new QTimer(this);
	recTimer->setInterval(500);
	connect(recTimer, &QTimer::timeout, this, &GadoPanel::showGcState);
	showGcState();
	recTimer->start();

	root->addWidget(caption(tr("NAMES GC  (NAME | PROFESSION)"), this));
	auto *nameRow = new QHBoxLayout;
	nameBox = new QComboBox(this);
	nameBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	nameBox->setMinimumContentsLength(16);
	nameBox->setEditable(true);
	nameBox->setInsertPolicy(QComboBox::NoInsert);
	nameBox->setObjectName(QStringLiteral("gadoNames"));
	nameBox->setCompleter(nullptr);
	nameBox->lineEdit()->setPlaceholderText(tr("Type NAME | PROFESSION or choose from the list..."));
	nameRow->addWidget(nameBox, 1);
	auto *manageNames = new QPushButton(tr("Names..."), this);
	nameRow->addWidget(manageNames);
	root->addLayout(nameRow);
	connect(manageNames, &QPushButton::clicked, this, &GadoPanel::editNames);
	connect(nameBox, &QComboBox::activated, this, &GadoPanel::sendName);
	connect(nameBox->lineEdit(), &QLineEdit::textEdited, this, [this] { editNameLive(); });
	connect(nameBox->lineEdit(), &QLineEdit::editingFinished, this, &GadoPanel::finishNameEdit);
	root->addWidget(caption(tr("DESK GC"), this));
	auto mesaRow = [this, root](bool phones) {
		auto *row = new QHBoxLayout;
		auto *box = new QComboBox(this);
		box->setEditable(true);
		box->setInsertPolicy(QComboBox::NoInsert);
		box->setCompleter(nullptr);
		box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		box->setMinimumContentsLength(16);
		box->setObjectName(phones ? QStringLiteral("gadoMesaPhones") : QStringLiteral("gadoMesaDescription"));
		box->lineEdit()->setPlaceholderText(phones ? tr("Desk phones (the whole line)...")
							   : tr("Desk description..."));
		if (phones) {
			mesaPhoneBox = box;
		} else {
			mesaDescriptionBox = box;
		}
		auto *manage = new QPushButton(phones ? tr("Phones...") : tr("Descriptions..."), this);
		row->addWidget(box, 1);
		row->addWidget(manage);
		root->addLayout(row);
		connect(manage, &QPushButton::clicked, this, [this, phones] { editMesaList(phones); });
		connect(box, &QComboBox::activated, this, [this, phones](int index) {
			(phones ? data.selectedMesaPhone : data.selectedMesaDescription) = index;
			changed();
			publishMesa();
		});
		connect(box->lineEdit(), &QLineEdit::textEdited, this, [this, phones] { editMesaLive(phones); });
		connect(box->lineEdit(), &QLineEdit::editingFinished, this, [this, phones] { finishMesaEdit(phones); });
	};
	mesaRow(true);
	mesaRow(false);
	root->addStretch(1);

	saveTimer = new QTimer(this);
	saveTimer->setSingleShot(true);
	saveTimer->setInterval(400);
	connect(saveTimer, &QTimer::timeout, this, [this] {
		const QByteArray json = QJsonDocument(data.toJson()).toJson();
		std::thread([path = file(this->host), json] {
			QSaveFile f(path);
			if (f.open(QIODevice::WriteOnly) && f.write(json) == json.size())
				f.commit();
		}).detach();
	});

	connect(auctions, &QPushButton::clicked, this, &GadoPanel::editAuctions);
	connect(auctionBox, &QComboBox::activated, this, [this](int index) {
		if (index < 0 || index >= data.auctions.size())
			return;
		data.currentId = data.auctions[index].id;
		changed();
		fillLots();
		send();
	});
	connect(lotBox, &QComboBox::activated, this, [this](int index) {
		lotPrefix.clear();
		lotMatch = -1;
		chooseLot(index);
	});
	connect(lotBox->lineEdit(), &QLineEdit::textEdited, this, [this](const QString &text) {
		const bool deleting = lotBox->lineEdit()->property("gadoDeletingLot").toBool();
		lotBox->lineEdit()->setProperty("gadoDeletingLot", false);
		if (deleting || text.isEmpty()) {
			lotPrefix = text.section(QLatin1Char('|'), 0, 0).trimmed();
			lotMatch = -1;
			if (text.isEmpty()) {
				const QSignalBlocker block(lotBox);
				lotBox->setCurrentIndex(-1);
				lotBox->setEditText(QString());
				draftActive = false;
				number->setModified(false);
				showValues();
				send();
			}
			return; // deleting must never reinsert an autocomplete suggestion
		}
		completeLotSearch(text.section(QLatin1Char('|'), 0, 0).trimmed());
	});
	connect(lotBox->lineEdit(), &QLineEdit::returnPressed, this, [this] {
		finishLotSearch();
		lotBox->lineEdit()->deselect();
		resumeAtLot = true;
		lotBox->clearFocus();
	});
	connect(lotBox->lineEdit(), &QLineEdit::editingFinished, this, &GadoPanel::finishLotSearch);

	// Publish each valid edit immediately; normalize its display when editing finishes.
	auto onEdit = [this](QLineEdit *edit, std::function<void(double)> apply) {
		auto live = [this, edit, apply] {
			bool ok = false;
			const double value = edit->text().trimmed().isEmpty() ? (ok = true, 0.0)
									      : Gado::parse(edit->text(), &ok);
			if (ok) {
				apply(value);
				showValues();
				send();
			}
		};
		connect(edit, &QLineEdit::textEdited, this, [live](const QString &) { live(); });
		connect(edit, &QLineEdit::editingFinished, this, [this, edit, live] {
			if (edit->isModified()) {
				live();
			}
			edit->setModified(false);
			showValues();
		});
	};
	connect(number, &QLineEdit::textEdited, this, [this] { previewLotNumber(); });
	connect(number, &QLineEdit::editingFinished, this, &GadoPanel::finishLotNumber);
	connect(animals, &QLineEdit::textEdited, this, [this](const QString &text) {
		if (Gado::Lot *l = lot()) {
			l->animals = text.trimmed();
			changed();
			refreshLotRow();
			send();
		}
	});
	connect(animals, &QLineEdit::editingFinished, this, [this] {
		if (Gado::Lot *l = lot()) {
			l->animals = animals->text().trimmed();
			changed();
			refreshLotRow();
			send();
		}
		animals->setModified(false);
		showValues();
	});
	auto setWeight = [this](double value) {
		if (Gado::Lot *l = lot()) {
			l->weight = value;
			changed();
			refreshLotRow();
		}
	};
	onEdit(kg, setWeight);
	onEdit(arroba, [setWeight](double value) { setWeight(value * 30); });
	onEdit(perKg, [this](double value) {
		if (Gado::Lot *l = lot()) {
			bid = value * l->weight;
		}
	});
	onEdit(perArroba, [this](double value) {
		if (Gado::Lot *l = lot()) {
			bid = value * l->weight / 30;
		}
	});
	onEdit(bidEdit, [this](double value) { bid = std::max(0.0, value); });

	qApp->installEventFilter(this); // every operating field, including names, now exists
	// What was saved, read on a worker thread.
	QPointer<GadoPanel> self(this);
	std::thread([self, path = file(host)] {
		QFile f(path);
		const QByteArray json = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
		const Gado::Data d = Gado::Data::fromJson(QJsonDocument::fromJson(json).object());
		QMetaObject::invokeMethod(qApp, [self, d] {
			if (self)
				self->loaded(d);
		}, Qt::QueuedConnection);
	}).detach();
	setEnabled(false);
}

GadoPanel::~GadoPanel()
{
	if (qApp) {
		qApp->removeEventFilter(this);
	}
	// Child editors can emit editingFinished from QWidget's destructor, after data's destruction.
	for (QObject *child : findChildren<QObject *>()) {
		QObject::disconnect(child, nullptr, this, nullptr);
	}
}

bool GadoPanel::eventFilter(QObject *watched, QEvent *event)
{
	auto field = [this](QObject *object) -> QLineEdit * {
		if (object == lotBox) {
			return lotBox->lineEdit();
		}
		if (object == nameBox) {
			return nameBox->lineEdit();
		}
		if (object == mesaPhoneBox) {
			return mesaPhoneBox->lineEdit();
		}
		if (object == mesaDescriptionBox) {
			return mesaDescriptionBox->lineEdit();
		}
		for (QLineEdit *edit :
		     {number, animals, kg, arroba, perKg, perArroba, bidEdit, lotBox->lineEdit(), nameBox->lineEdit(),
		      mesaPhoneBox->lineEdit(), mesaDescriptionBox->lineEdit()}) {
			if (object == edit) {
				return edit;
			}
		}
		return nullptr;
	};
	auto finish = [this](QLineEdit *edit) {
		if (edit == lotBox->lineEdit()) {
			finishLotSearch();
			lotBox->hidePopup();
		} else if (edit == nameBox->lineEdit()) {
			finishNameEdit();
			nameBox->hidePopup();
			if (nameBox->completer()) {
				nameBox->completer()->popup()->hide();
			}
		} else if (edit == mesaPhoneBox->lineEdit() || edit == mesaDescriptionBox->lineEdit()) {
			const bool phones = edit == mesaPhoneBox->lineEdit();
			finishMesaEdit(phones);
			auto *box = phones ? mesaPhoneBox : mesaDescriptionBox;
			box->hidePopup();
			box->clearFocus();
		} else {
			QMetaObject::invokeMethod(edit, "editingFinished", Qt::DirectConnection);
		}
		edit->deselect();
		edit->clearFocus();
		if (edit == lotBox->lineEdit()) {
			lotBox->clearFocus();
		}
		if (edit == nameBox->lineEdit()) {
			nameBox->clearFocus();
		}
		resumeAtLot = true;
	};
	if (event->type() == QEvent::ShortcutOverride && field(watched)) {
		const int key = static_cast<QKeyEvent *>(event)->key();
		if (key == Qt::Key_Return || key == Qt::Key_Enter) {
			event->accept();
			return true;
		}
	}
	if (event->type() == QEvent::KeyPress) {
		auto *key = static_cast<QKeyEvent *>(event);
		// Native Windows keys can target QComboBox, which forwards them straight to
		// its editor without a second application event-filter pass on QLineEdit.
		const bool lotKey = watched == lotBox || watched == lotBox->lineEdit();
		if (lotKey && key->key() != Qt::Key_Backspace && key->key() != Qt::Key_Delete) {
			lotBox->lineEdit()->setProperty("gadoDeletingLot", false);
		}
		if ((watched == lotBox || watched == lotBox->lineEdit()) &&
		    (key->text() == QLatin1String("|") || key->key() == Qt::Key_Bar)) {
			// The separator is an explicit number terminator: 9| means lot 9,
			// even when the automatic suggestion currently shows 90 or 900.
			const QString exact = lotPrefix.trimmed();
			if (exact.isEmpty()) {
				return true;
			}
			lotBox->setEditText(exact);
			number->setText(exact);
			number->setModified(true);
			finishLotNumber();
			if (const auto *current = lot()) {
				const QString display =
					QStringLiteral("%1|%2|%3")
						.arg(current->number, current->animals, Gado::weight(current->weight));
				lotBox->setEditText(display);
				lotBox->lineEdit()->setSelection(exact.size() + 1, display.size() - exact.size() - 1);
			}
			return true;
		}
		if (lotKey && (key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Delete)) {
			auto *edit = lotBox->lineEdit();
			if (key->key() == Qt::Key_Backspace && key->modifiers() == Qt::NoModifier &&
			    !lotPrefix.isEmpty() && edit->hasSelectedText() &&
			    edit->selectionStart() == lotPrefix.size() &&
			    edit->selectedText().size() + lotPrefix.size() == edit->text().size()) {
				lotPrefix.chop(1);
				lotMatch = -1;
				const QSignalBlocker block(lotBox);
				lotBox->setCurrentIndex(-1);
				lotBox->setEditText(lotPrefix);
				edit->setCursorPosition(lotPrefix.size());
				if (lotPrefix.isEmpty()) {
					draftActive = false;
					number->setModified(false);
					showValues();
					send();
				}
				return true;
			}
			edit->setProperty("gadoDeletingLot", true);
			QTimer::singleShot(0, edit, [edit] { edit->setProperty("gadoDeletingLot", false); });
		}
		if (QLineEdit *edit = field(watched)) {
			if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
				finish(edit);
				return true;
			}
		}
		if (key->key() == Qt::Key_Tab && key->modifiers() == Qt::NoModifier &&
		    QApplication::activeWindow() == window() && isVisible() && !QApplication::activeModalWidget()) {
			QWidget *focus = QApplication::focusWidget();
			if (!focus || focus == this ||
			    (isAncestorOf(focus) && focus != animals && focus != kg && focus != bidEdit)) {
				if (focus == number) {
					finishLotNumber();
					animals->setFocus(Qt::TabFocusReason);
				} else {
					number->setFocus(Qt::TabFocusReason);
				}
				resumeAtLot = false;
				return true;
			}
		}
	}
	if (event->type() == QEvent::MouseButtonPress) {
		QLineEdit *focus = field(QApplication::focusWidget());
		QWidget *target = qobject_cast<QWidget *>(watched);
		if (focus && target && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
			const bool inLots = focus == lotBox->lineEdit() &&
					    (target == lotBox || lotBox->isAncestorOf(target) ||
					     target == lotBox->view() || lotBox->view()->isAncestorOf(target));
			const bool inNames =
				focus == nameBox->lineEdit() &&
				(target == nameBox || nameBox->isAncestorOf(target) ||
				 (nameBox->completer() && (target == nameBox->completer()->popup() ||
							   nameBox->completer()->popup()->isAncestorOf(target))));
			const bool inMesa =
				(focus == mesaPhoneBox->lineEdit() &&
				 (target == mesaPhoneBox || mesaPhoneBox->isAncestorOf(target))) ||
				(focus == mesaDescriptionBox->lineEdit() &&
				 (target == mesaDescriptionBox || mesaDescriptionBox->isAncestorOf(target)));
			const bool inPopup = inLots || inNames || inMesa;
			if (target != focus && !focus->isAncestorOf(target) && !inPopup) {
				finish(focus);
			}
		}
	}
	if (QLineEdit *edit = field(watched)) {
		if (event->type() == QEvent::MouseButtonRelease &&
		    static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
			if (edit == nameBox->lineEdit() || edit == mesaPhoneBox->lineEdit() ||
			    edit == mesaDescriptionBox->lineEdit()) {
				const bool first = edit->property("gadoSelectOnRelease").toBool();
				edit->setProperty("gadoSelectOnRelease", false);
				if (!first) {
					return QWidget::eventFilter(
						watched, event); // subsequent clicks place the caret or select a word
				}
			}
			edit->selectAll();
			return true;
		}
		if (event->type() == QEvent::FocusIn) {
			if (edit == nameBox->lineEdit() || edit == mesaPhoneBox->lineEdit() ||
			    edit == mesaDescriptionBox->lineEdit()) {
				edit->setProperty("gadoSelectOnRelease",
						  static_cast<QFocusEvent *>(event)->reason() == Qt::MouseFocusReason);
			}
			QTimer::singleShot(0, edit, [edit] {
				if (edit->hasFocus()) {
					edit->selectAll();
				}
			});
		}
		if (event->type() == QEvent::FocusOut) {
			edit->deselect();
		}
	}
	return QWidget::eventFilter(watched, event);
}

void GadoPanel::completeLotSearch(const QString &prefix, bool next)
{
	const auto *auction = data.current();
	if (!auction) {
		return;
	}
	if (!next) {
		lotPrefix = prefix;
		lotMatch = -1;
	}
	if (lotPrefix.isEmpty()) {
		return;
	}
	QVector<int> matches;
	for (int i = 0; i < auction->lots.size(); ++i) {
		if (auction->lots[i].number.startsWith(lotPrefix, Qt::CaseInsensitive)) {
			matches.push_back(i);
		}
	}
	if (matches.isEmpty()) {
		// A number outside the imported list becomes a draft immediately. Keep the
		// search text intact while the remaining fields are enabled for manual entry.
		lotMatch = -1;
		number->setText(lotPrefix);
		number->setModified(true);
		previewLotNumber();
		return;
	}
	int position = next ? (matches.indexOf(lotMatch) + 1) % matches.size() : 0;
	lotMatch = matches[position];
	lotBox->setCurrentIndex(lotMatch);
	chooseLot(lotMatch);
	const QString display = lotBox->itemText(lotMatch);
	lotBox->setEditText(display);
	lotBox->lineEdit()->setSelection(lotPrefix.size(), display.size() - lotPrefix.size());
}

void GadoPanel::finishLotSearch()
{
	const Gado::Auction *a = data.current();
	const QString typed = lotBox->currentText().trimmed();
	if (!a || typed.isEmpty()) {
		return;
	}
	int found = -1;
	for (int i = 0; i < a->lots.size() && found < 0; i++) {
		if (a->lots[i].number.compare(typed, Qt::CaseInsensitive) == 0 || lotBox->itemText(i) == typed) {
			found = i;
		}
	}
	for (int i = 0; i < a->lots.size() && found < 0; i++) {
		if (lotBox->itemText(i).startsWith(typed, Qt::CaseInsensitive)) {
			found = i;
		}
	}
	if (found >= 0) {
		lotBox->setCurrentIndex(found);
		if (lotIndex != found) {
			chooseLot(found);
		}
	}
	if (found < 0) {
		number->setText(typed.section(QLatin1Char('|'), 0, 0).trimmed());
		number->setModified(true);
		finishLotNumber();
	}
	lotBox->lineEdit()->deselect();
}

void GadoPanel::previewLotNumber()
{
	Gado::Auction *a = data.current();
	if (!a) {
		return;
	}
	const QString typed = number->text().trimmed();
	for (int i = 0; i < a->lots.size(); ++i) {
		if (a->lots[i].number.compare(typed, Qt::CaseInsensitive) != 0) {
			continue;
		}
		if (draftActive || lotIndex != i) {
			draftActive = false;
			lotIndex = i;
			bid = 0;
		}
		lotBox->setCurrentIndex(i);
		showValues();
		send();
		return;
	}
	if (!draftActive) {
		draft = {};
		bid = 0;
	}
	draftActive = true;
	draft.number = typed;
	showValues();
	send();
}

void GadoPanel::finishLotNumber()
{
	if (!number->isModified()) {
		return;
	}
	previewLotNumber();
	number->setModified(false);
	if (draftActive && !draft.number.isEmpty()) {
		if (Gado::Auction *a = data.current()) {
			a->lots.push_back(draft);
			lotIndex = int(a->lots.size()) - 1;
			draftActive = false;
			changed();
			fillLots();
		}
	}
	showValues();
	send();
}

void GadoPanel::loaded(const Gado::Data &d)
{
	data = d;
	ready = true;
	setEnabled(true);
	fillAuctions();
	fillLots();
	fillNames();
	publishNames();
	fillMesa();
	publishMesa();
	findChild<QCheckBox *>(QStringLiteral("gadoCurrency"))->setChecked(data.showCurrency);
	send();
	recLabel->clear();
	showGcState();
}

void GadoPanel::saveNow()
{
	if (ready) {
		finishLotNumber(); // commit a draft before the editors are destroyed
	}
	if (!ready || !saveTimer->isActive())
		return;
	saveTimer->stop();
	QSaveFile f(file(host));
	const QByteArray json = QJsonDocument(data.toJson()).toJson();
	if (f.open(QIODevice::WriteOnly) && f.write(json) == json.size())
		f.commit();
}

void GadoPanel::changed()
{
	saveTimer->start();
}

Gado::Lot *GadoPanel::lot()
{
	if (draftActive) {
		return &draft;
	}
	Gado::Auction *a = data.current();
	return a && lotIndex >= 0 && lotIndex < a->lots.size() ? &a->lots[lotIndex] : nullptr;
}

void GadoPanel::fillAuctions()
{
	auctionBox->clear();
	for (const Gado::Auction &a : data.auctions)
		auctionBox->addItem(a.name.isEmpty() ? tr("(no name)") : a.name);
	if (Gado::Auction *a = data.current())
		auctionBox->setCurrentIndex(int(a - data.auctions.data()));
	if (data.auctions.isEmpty())
		auctionBox->addItem(tr("No auction yet: Auctions... to add one"));
}

void GadoPanel::fillLots()
{
	const int keep = lotIndex;
	auto *view = static_cast<QTreeView *>(lotBox->view());
	auto *model = static_cast<QStandardItemModel *>(lotBox->model());
	const QByteArray columns = QSettings().value("gado/lotPopupColumns").toByteArray();
	model->clear();
	model->setColumnCount(3);
	model->setHorizontalHeaderLabels({tr("LOT"), tr("ANIMALS / QUANTITY"), tr("WEIGHT")});
	Gado::Auction *a = data.current();
	if (a) {
		for (const Gado::Lot &l : a->lots) {
			auto *first = new QStandardItem(
				QStringLiteral("%1|%2|%3").arg(l.number, l.animals, Gado::weight(l.weight)));
			first->setData(l.number, Qt::UserRole);
			model->appendRow(
				{first, new QStandardItem(l.animals), new QStandardItem(Gado::weight(l.weight))});
		}
	}
	view->header()->setStretchLastSection(false);
	if (columns.isEmpty() || !view->header()->restoreState(columns)) {
		view->setColumnWidth(0, 100);
		view->setColumnWidth(1, 260);
		view->setColumnWidth(2, 130);
	}
	lotIndex = a && keep >= 0 && keep < a->lots.size() ? keep : -1;
	lotBox->setCurrentIndex(lotIndex);
	if (lotIndex < 0) {
		lotBox->setEditText(QString());
	}
	showValues();
}

void GadoPanel::refreshLotRow()
{
	if (draftActive) {
		return;
	}
	const Gado::Lot *l = lot();
	if (!l || lotIndex >= lotBox->count()) {
		return;
	}
	auto *model = static_cast<QStandardItemModel *>(lotBox->model());
	const QString display = QStringLiteral("%1|%2|%3").arg(l->number, l->animals, Gado::weight(l->weight));
	model->item(lotIndex, 0)->setText(display);
	model->item(lotIndex, 0)->setData(l->number, Qt::UserRole);
	model->item(lotIndex, 1)->setText(l->animals);
	model->item(lotIndex, 2)->setText(Gado::weight(l->weight));
	if (!lotBox->lineEdit()->hasFocus()) {
		lotBox->setEditText(display);
	}
}

void GadoPanel::chooseLot(int index)
{
	Gado::Auction *a = data.current();
	if (!a || index < 0 || index >= a->lots.size())
		return;
	draftActive = false;
	lotIndex = index;
	bid = 0; // a new animal starts from zero
	showValues();
	send();
}

void GadoPanel::setBid(double value)
{
	bid = value;
	showValues();
	send();
}

QString GadoPanel::valueText(const QString &id) const
{
	const Gado::Auction *a = const_cast<Gado::Data &>(data).current();
	const Gado::Lot *l = const_cast<GadoPanel *>(this)->lot();
	const double w = l ? l->weight : 0, ar = w / 30;
	if (id == QLatin1String("auction"))
		return a ? a->name : QString();
	if (id == QLatin1String("place"))
		return a ? a->place : QString();
	if (id == QLatin1String("lot"))
		return l ? l->number : QString();
	if (id == QLatin1String("animals"))
		return l ? l->animals : QString();
	if (id == QLatin1String("weight"))
		return l ? Gado::weight(w) : QString();
	if (id == QLatin1String("arroba"))
		return l ? Gado::money(ar) : QString();
	if (id == QLatin1String("bid"))
		return (data.showCurrency ? QStringLiteral("R$ ") : QString()) + Gado::money(bid);
	if (id == QLatin1String("perKg"))
		return Gado::money(w > 0 ? bid / w : 0);
	if (id == QLatin1String("perArroba"))
		return Gado::money(ar > 0 ? bid / ar : 0);
	return {};
}

void GadoPanel::showValues()
{
	const bool has = lot() != nullptr;
	number->setEnabled(data.current() != nullptr);
	for (QLineEdit *e : {animals, kg, arroba, perKg, perArroba}) {
		e->setEnabled(has);
	}
	auto put = [](QLineEdit *e, const QString &text) {
		if (e->hasFocus() && e->isModified()) {
			return;
		}
		e->setText(text);
		e->setModified(false);
	};
	put(number, valueText(QStringLiteral("lot")));
	put(animals, valueText(QStringLiteral("animals")));
	put(kg, valueText(QStringLiteral("weight")));
	put(arroba, valueText(QStringLiteral("arroba")));
	put(perKg, valueText(QStringLiteral("perKg")));
	put(perArroba, valueText(QStringLiteral("perArroba")));
	put(bidEdit, valueText(QStringLiteral("bid")));
}

// What the GC reads (as from the Title Operator): the operation, one object in a list, every value as text...
void GadoPanel::send()
{
	if (!ready)
		return;
	const Gado::Auction *a = data.current();
	const Gado::Lot *l = lot();
	QString next;
	if (a && lotIndex >= 0 && lotIndex + 1 < a->lots.size())
		next = a->lots[lotIndex + 1].number;
	QStringList numbers;
	if (a)
		for (const Gado::Phone &p : a->phones)
			if (!p.number.isEmpty())
				numbers << p.number;
	QJsonObject o{
		{"LEILAO", valueText(QStringLiteral("auction"))},
		{"LOCAL", valueText(QStringLiteral("place"))},
		{"LOTE", valueText(QStringLiteral("lot"))},
		{"ANIMAIS", valueText(QStringLiteral("animals"))},
		{"PESO", valueText(QStringLiteral("weight"))},
		{"PESO_ARROBA", valueText(QStringLiteral("arroba"))},
		{"LANCE", valueText(QStringLiteral("bid"))},
		{"RS_KG", valueText(QStringLiteral("perKg"))},
		{"RS_ARROBA", valueText(QStringLiteral("perArroba"))},
		{"PROXIMO", l ? next : QString()},
		// The phones side by side, one under the other, and each on its own (one at a time: /gado-telefones).
		{"TELEFONES_LINHA", numbers.join(QStringLiteral("   |   "))},
		{"TELEFONES_QUEBRA_LINHA", numbers.join(QLatin1Char('\n'))},
	};
	QJsonArray phones;
	if (a)
		for (qsizetype i = 0; i < a->phones.size(); i++) {
			const Gado::Phone &p = a->phones[i];
			o.insert(QStringLiteral("TELEFONE_%1_DESCRICAO").arg(i + 1), p.description);
			o.insert(QStringLiteral("TELEFONE_%1_NUMERO").arg(i + 1), p.number);
			if (!p.description.trimmed().isEmpty())
				phones.append(QJsonObject{{"DESCRICAO", p.description}, {"NUMERO", p.number}});
		}
	host->publishJson(QStringLiteral("gado"), QJsonDocument(QJsonArray{o}).toJson(QJsonDocument::Compact));
	// ...and the phones as a table, a row each.
	host->publishJson(QStringLiteral("gado-telefones"), QJsonDocument(phones).toJson(QJsonDocument::Compact));
}

void GadoPanel::showSettings(QWidget *parent)
{
	if (!ready)
		return;
	if (!GadoDialogs::editSettings(host, &data.recording, parent))
		return;
	changed();
	// The folder comes into the project as a List that follows it.
	if (!data.recording.folder.isEmpty())
		host->folderList(data.recording.folder);
	recLabel->clear();
	showGcState();
}

QList<obsmix::PluginAction> GadoPanel::actions()
{
	const QString gc = tr("GC and recording"), bids = tr("Bids"), lots = tr("Lots");
	QList<obsmix::PluginAction> list{
		{QStringLiteral("gc"), gc, tr("ENTER GC / TAKE GC OUT")},
		{QStringLiteral("discard"), gc, tr("DISCARD (press again to confirm)")},
		{QStringLiteral("bid"), bids, tr("Bid"), true},
		{QStringLiteral("zero"), bids, tr("Zero the bid")},
	};
	for (int step : BidSteps) {
		list.push_back({QStringLiteral("step%1").arg(step), bids, stepText(step)});
	}
	list.push_back({QStringLiteral("nextLot"), lots, tr("Next lot")});
	list.push_back({QStringLiteral("previousLot"), lots, tr("Previous lot")});
	return list;
}

void GadoPanel::runAction(const QString &id, int number)
{
	if (!ready || (confirmDiscard && id != QLatin1String("discard")))
		return; // while it asks about the recording, only its own key
	if (id == QLatin1String("gc"))
		onAir ? takeGcOut() : enterGc();
	else if (id == QLatin1String("discard"))
		discardRecording();
	else if (id == QLatin1String("zero"))
		setBid(0);
	else if (id == QLatin1String("bid"))
		setBid(std::max(0.0, bid + number));
	else if (id.startsWith(QLatin1String("step"))) {
		bool ok = false;
		const int step = id.mid(4).toInt(&ok);
		if (ok) {
			setBid(std::max(0.0, bid + step));
		}
	} else if (id == QLatin1String("nextLot") || id == QLatin1String("previousLot")) {
		const int to = id == QLatin1String("nextLot") ? lotIndex + 1 : lotIndex - 1;
		if (to >= 0 && to < lotBox->count() && data.current()) {
			lotBox->setCurrentIndex(to);
			chooseLot(to);
		}
	}
}

obsmix::KeyFace GadoPanel::keyFace(const QString &id, int number) const
{
	if (id == QLatin1String("gc"))
		return {onAir ? tr("TAKE\nGC OUT") : tr("ENTER\nGC"), onAir};
	if (id == QLatin1String("discard"))
		return {confirmDiscard ? tr("CONFIRM?") : tr("DISCARD"), confirmDiscard != nullptr};
	if (id == QLatin1String("zero"))
		return {tr("Zero")};
	if (id == QLatin1String("bid"))
		return {stepText(number)};
	if (id.startsWith(QLatin1String("step"))) {
		return {stepText(id.mid(4).toInt())};
	}
	return {id == QLatin1String("nextLot") ? tr("Next\nlot") : tr("Previous\nlot")};
}

void GadoPanel::showGcState()
{
	const bool clean = host->cleanRecordingNow();
	cleanButton->setEnabled(!cleanStopping);
	cleanButton->setText(cleanStopping ? tr("FINISHING THE RECORDING...")
			     : clean       ? tr("STOP CLEAN RECORDING")
					   : tr("RECORD PGM WITHOUT OVERLAYS"));
	if (clean && cleanClock.isValid()) {
		const qint64 seconds = cleanClock.elapsed() / 1000;
		cleanLabel->setText(tr("REC CLEAN PGM %1:%2")
					    .arg(seconds / 60, 2, 10, QLatin1Char('0'))
					    .arg(seconds % 60, 2, 10, QLatin1Char('0')));
	}
	const bool recording = host->recordingNow();
	gcButton->setText(onAir ? tr("TAKE GC OUT") : tr("ENTER GC"));
	gcButton->setStyleSheet(onAir ? QStringLiteral("QPushButton { background: #B3261E; color: white; font-size: 13pt; font-weight: 700; padding: 0 4px; }")
				      : QStringLiteral("QPushButton { background: #1E7A3A; color: white; font-size: 13pt; font-weight: 700; padding: 0 4px; }"));
	discardButton->setEnabled(recording);
	if (recording) {
		const qint64 s = recClock.elapsed() / 1000;
		recLabel->setStyleSheet(QStringLiteral("color: #FF5A4F; font-weight: 700;"));
		recLabel->setText(tr("REC %1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0')));
		if (!recTimer->isActive())
			recTimer->start();
	} else {
		recLabel->setStyleSheet(QStringLiteral("color: #9AA3B2;"));
		if (recLabel->text().startsWith(QLatin1String("REC")) || recLabel->text().isEmpty())
			recLabel->setText(ready && (data.recording.folder.isEmpty() || data.recording.gcInput.isEmpty())
						  ? tr("Choose the recording folder and the GC input in Settings...")
						  : QString());
	}
}

void GadoPanel::message(const QString &text)
{
	recLabel->setStyleSheet(QStringLiteral("color: #FFB020;"));
	recLabel->setText(text);
}

bool GadoPanel::startLotRecording()
{
	const QString path = QDir(data.recording.folder).filePath(
		QStringLiteral(".recording/%1.mp4").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
	const Gado::Recording &r = data.recording;
	QString error;
	if (!host->startRecording(path, {r.output, r.width, r.height, r.videoKbps, r.audioKbps}, &error)) {
		message(tr("Not recording: %1").arg(error));
		return false;
	}
	recClock.start();
	showGcState();
	return true;
}

void GadoPanel::enterGc()
{
	if (data.recording.folder.isEmpty() || data.recording.gcInput.isEmpty()) {
		showSettings(this);
		if (data.recording.folder.isEmpty() || data.recording.gcInput.isEmpty())
			return;
	}
	host->folderList(data.recording.folder); // a new project gets its List too
	QString error;
	if (!host->run(QStringLiteral("OverlayInput1In"), {{QStringLiteral("Input"), data.recording.gcInput}}, &error)) {
		message(tr("The GC did not come in: %1").arg(error));
		return;
	}
	onAir = true;
	runGcActions(data.recording.inActions);
	if (!host->recordingNow())
		startLotRecording();
	showGcState();
}

void GadoPanel::takeGcOut()
{
	QString error;
	if (!host->run(QStringLiteral("OverlayInput1Out"), {{QStringLiteral("Input"), data.recording.gcInput}}, &error))
		message(tr("The GC did not go out: %1").arg(error));
	onAir = false;
	runGcActions(data.recording.outActions);
	const Gado::Lot *l = lot();
	const QString name = l ? Gado::fileName(*l) : tr("no lot");
	const QString folder = data.recording.folder;
	QPointer<GadoPanel> self(this);
	host->stopRecording([self, name, folder](const QString &path) {
		if (path.isEmpty())
			return;
		// Renamed (same disk: at once) on a worker thread; a name in use gets " (2)", " (3)"...
		std::thread([self, path, name, folder] {
			QString target = QDir(folder).filePath(name + QStringLiteral(".mp4"));
			for (int n = 2; QFileInfo::exists(target); n++)
				target = QDir(folder).filePath(QStringLiteral("%1 (%2).mp4").arg(name).arg(n));
			const bool moved = QFile::rename(path, target);
			QMetaObject::invokeMethod(qApp, [self, moved, target] {
				if (!self)
					return;
				if (moved)
					self->recLabel->setText(tr("Saved: %1").arg(QFileInfo(target).fileName()));
				else
					self->message(tr("Could not rename the recording to %1").arg(QFileInfo(target).fileName()));
				self->showGcState();
			}, Qt::QueuedConnection);
		}).detach();
	});
	showGcState();
}

// The GC went in on the wrong animal: the GC goes out (Overlay 1 Out) and the recording stops and is thrown away.
void GadoPanel::discardRecording()
{
	if (confirmDiscard) { // a shortcut, while it asks
		confirmDiscard->click();
		return;
	}
	if (!host->recordingNow())
		return;
	QMessageBox ask(QMessageBox::NoIcon, tr("Discard recording"),
			tr("Discard this lot's recording? The GC goes out and the video recorded so far is deleted."), QMessageBox::NoButton, this);
	QPushButton *discard = ask.addButton(tr("Discard"), QMessageBox::DestructiveRole);
	ask.addButton(tr("Cancel"), QMessageBox::RejectRole);
	ask.setProperty("pluginShortcuts", true); // the discard key works here too
	confirmDiscard = discard;
	ask.exec();
	confirmDiscard = nullptr;
	if (ask.clickedButton() != discard)
		return;
	QString error;
	if (onAir && !host->run(QStringLiteral("OverlayInput1Out"), {{QStringLiteral("Input"), data.recording.gcInput}}, &error))
		message(tr("The GC did not go out: %1").arg(error));
	onAir = false;
	showGcState(); // ENTER GC again at once
	QPointer<GadoPanel> self(this);
	host->stopRecording([self](const QString &path) {
		if (!path.isEmpty())
			std::thread([path] { QFile::remove(path); }).detach();
		if (!self)
			return;
		self->message(tr("Recording discarded."));
		self->showGcState();
	});
}

void GadoPanel::editAuctions()
{
	if (!GadoDialogs::editAuctions(host, &data, this))
		return;
	changed();
	fillAuctions();
	fillLots();
	send();
}

void GadoPanel::toggleCleanRecording()
{
	if (!ready || cleanStopping) {
		return;
	}
	if (!host->cleanRecordingNow()) {
		if (data.recording.folder.isEmpty()) {
			showSettings(this);
			if (data.recording.folder.isEmpty()) {
				return;
			}
		}
		const QString path = QDir(data.recording.folder)
					     .filePath(QStringLiteral(".recording/pgm-%1.mp4")
							       .arg(QDateTime::currentDateTime().toString(
								       QStringLiteral("yyyyMMdd-HHmmss-zzz"))));
		const Gado::Recording &r = data.recording;
		QString error;
		if (!host->startCleanRecording(path, {1, r.width, r.height, r.videoKbps, r.audioKbps}, &error)) {
			cleanLabel->setText(tr("Could not record: %1").arg(error));
			return;
		}
		host->folderList(data.recording.folder);
		cleanClock.start();
		showGcState();
		return;
	}
	// Named after the lot at Stop (the one the GC shows).
	const Gado::Lot *current = lot();
	QString name = current ? current->number.trimmed() : QString();
	name.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*\x{0000}-\x{001f}])")), QStringLiteral("_"));
	while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) {
		name.chop(1);
	}
	if (name.isEmpty()) {
		name = tr("no lot") + QDateTime::currentDateTime().toString(QStringLiteral(" yyyy-MM-dd HH-mm-ss"));
	}
	if (QRegularExpression(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)"),
			       QRegularExpression::CaseInsensitiveOption)
		    .match(name)
		    .hasMatch()) {
		name.prepend(QLatin1Char('_'));
	}
	name = name.left(120);
	const QString folder = data.recording.folder;
	cleanStopping = true;
	showGcState();
	QPointer<GadoPanel> self(this);
	host->stopCleanRecording([self, name, folder](const QString &path) {
		if (!self) {
			return;
		}
		if (path.isEmpty()) {
			self->cleanStopping = false;
			self->cleanLabel->setText(tr("Nothing is recording."));
			self->showGcState();
			return;
		}
		std::thread([self, name, folder, path] {
			QString target = QDir(folder).filePath(name + QStringLiteral(".mp4"));
			for (int i = 2; QFileInfo::exists(target); ++i) {
				target = QDir(folder).filePath(QStringLiteral("%1 (%2).mp4").arg(name).arg(i));
			}
			const bool moved = QFile::rename(path, target);
			QMetaObject::invokeMethod(
				qApp,
				[self, moved, target, path] {
					if (!self) {
						return;
					}
					self->cleanStopping = false;
					self->cleanLabel->setText(
						moved ? tr("Saved: %1").arg(QFileInfo(target).fileName())
						      : tr("Kept as %1 (it could not be renamed).").arg(path));
					self->showGcState();
				},
				Qt::QueuedConnection);
		}).detach();
	});
}

void GadoPanel::fillNames()
{
	nameBox->clear();
	for (const auto &person : data.presenters) {
		nameBox->addItem(person.name + QStringLiteral(" | ") + person.profession);
	}
	nameBox->setCurrentIndex(data.selectedPresenter >= 0 && data.selectedPresenter < data.presenters.size()
					 ? data.selectedPresenter
					 : -1);
}

// A name chosen: the JSONs gado-nomes / gado-nomes-lista (a data source of the GC reads them, docs/48).
void GadoPanel::sendName(int index)
{
	if (index < 0 || index >= data.presenters.size()) {
		return;
	}
	data.selectedPresenter = index;
	changed();
	publishNames();
}

void GadoPanel::editNameLive()
{
	const QString typed = nameBox->lineEdit()->text();
	const Gado::Presenter person{typed.section(QLatin1Char('|'), 1).trimmed(),
				     typed.section(QLatin1Char('|'), 0, 0).trimmed()};
	int index = data.selectedPresenter;
	if (index < 0 || index >= data.presenters.size()) {
		index = data.presenters.size();
		data.presenters.push_back(person);
	} else {
		data.presenters[index] = person;
	}
	sendName(index); // JSON and the original GC fields change on every keystroke
}

void GadoPanel::finishNameEdit()
{
	if (!nameBox->lineEdit()->isModified()) {
		return;
	}
	nameBox->lineEdit()->setModified(false);
	const QSignalBlocker combo(nameBox), edit(nameBox->lineEdit());
	fillNames();
	nameBox->lineEdit()->setModified(false);
}

void GadoPanel::editNames()
{
	QDialog dialog(this);
	dialog.setWindowTitle(tr("Names for the GC"));
	dialog.resize(700, 480);
	auto *layout = new QVBoxLayout(&dialog);
	auto *table = new QTableWidget(0, 2, &dialog);
	table->setHorizontalHeaderLabels({tr("NAME"), tr("PROFESSION")});
	table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
	table->setColumnWidth(0, 300);
	table->setColumnWidth(1, 330);
	auto append = [table](const QString &name, const QString &profession) {
		int row = table->rowCount();
		table->insertRow(row);
		table->setItem(row, 0, new QTableWidgetItem(name));
		table->setItem(row, 1, new QTableWidgetItem(profession));
	};
	for (const auto &p : data.presenters) {
		append(p.name, p.profession);
	}
	layout->addWidget(table, 1);
	auto *row = new QHBoxLayout;
	auto *add = new QPushButton(tr("Add"), &dialog), *remove = new QPushButton(tr("Remove"), &dialog),
	     *import = new QPushButton(tr("Import TXT / CSV / Excel..."), &dialog);
	for (auto *b : {add, remove, import}) {
		row->addWidget(b);
	}
	layout->addLayout(row);
	connect(add, &QPushButton::clicked, &dialog, [table, append] {
		append({}, {});
		table->setCurrentCell(table->rowCount() - 1, 0);
		table->editItem(table->currentItem());
	});
	connect(remove, &QPushButton::clicked, &dialog, [table] {
		if (table->currentRow() >= 0) {
			table->removeRow(table->currentRow());
		}
	});
	connect(import, &QPushButton::clicked, &dialog, [this, &dialog, append, import] {
		const QString file = QFileDialog::getOpenFileName(&dialog, tr("Import names"), {},
								  tr("Names (*.txt *.csv *.xlsx);;All files (*)"));
		if (file.isEmpty()) {
			return;
		}
		import->setEnabled(false);
		if (auto *buttons = dialog.findChild<QDialogButtonBox *>()) {
			buttons->button(QDialogButtonBox::Save)->setEnabled(false);
		}
		QPointer<QDialog> target(&dialog);
		std::thread([api = host, target, append, file, import] {
			QString error;
			const auto rows = api->readTable(file, &error);
			QMetaObject::invokeMethod(
				qApp,
				[target, append, rows, error, import] {
					if (!target) {
						return;
					}
					import->setEnabled(true);
					if (auto *buttons = target->findChild<QDialogButtonBox *>()) {
						buttons->button(QDialogButtonBox::Save)->setEnabled(true);
					}
					if (!error.isEmpty()) {
						QMessageBox::warning(target, tr("Import names"), error);
						return;
					}
					for (const auto &row : rows) {
						if (row.isEmpty() || row[0].trimmed().isEmpty() ||
						    row[0].trimmed().compare(QStringLiteral("NOME"),
									     Qt::CaseInsensitive) == 0) {
							continue;
						}
						append(row[0].trimmed(), row.value(1).trimmed());
					}
				},
				Qt::QueuedConnection);
		}).detach();
	});
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
	layout->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (dialog.exec() != QDialog::Accepted) {
		return;
	}
	data.presenters.clear();
	for (int i = 0; i < table->rowCount(); ++i) {
		QString name = table->item(i, 0) ? table->item(i, 0)->text().trimmed() : QString();
		if (!name.isEmpty()) {
			data.presenters.push_back(
				{table->item(i, 1) ? table->item(i, 1)->text().trimmed() : QString(), name});
		}
	}
	if (data.selectedPresenter >= data.presenters.size()) {
		data.selectedPresenter = -1;
	}
	changed();
	fillNames();
	publishNames();
}

void GadoPanel::publishNames()
{
	QJsonArray all;
	QJsonObject selected{{"NOME", QString()}, {"PROFISSAO", QString()}, {QStringLiteral("PROFISSÃO"), QString()}};
	for (int i = 0; i < data.presenters.size(); ++i) {
		const auto &p = data.presenters[i];
		QJsonObject row{{"NOME", p.name},
				{"PROFISSAO", p.profession},
				{QStringLiteral("PROFISSÃO"), p.profession}};
		all.append(row);
		if (i == data.selectedPresenter) {
			selected = row;
		}
	}
	host->publishJson(QStringLiteral("gado-nomes"),
			  QJsonDocument(QJsonArray{selected}).toJson(QJsonDocument::Compact));
	host->publishJson(QStringLiteral("gado-nomes-lista"), QJsonDocument(all).toJson(QJsonDocument::Compact));
}

void GadoPanel::runGcActions(const QVector<Gado::GcAction> &actions)
{
	QStringList errors;
	for (const auto &action : actions) {
		if (action.function.trimmed().isEmpty()) {
			continue;
		}
		QMap<QString, QString> params;
		if (!action.input.isEmpty()) {
			params[QStringLiteral("Input")] = action.input;
		}
		if (!action.value.isEmpty()) {
			params[QStringLiteral("Value")] = action.value;
		}
		if (action.durationMs > 0) {
			params[QStringLiteral("Duration")] = QString::number(action.durationMs);
		}
		QString error;
		if (!host->run(action.function, params, &error)) {
			errors << error;
		}
	}
	if (!errors.isEmpty()) {
		message(errors.join(QLatin1Char('\n')));
	}
}

void GadoPanel::fillMesa()
{
	for (bool phones : {true, false}) {
		auto *box = phones ? mesaPhoneBox : mesaDescriptionBox;
		const auto &list = phones ? data.mesaPhones : data.mesaDescriptions;
		const int index = phones ? data.selectedMesaPhone : data.selectedMesaDescription;
		const QSignalBlocker combo(box), edit(box->lineEdit());
		box->clear();
		box->addItems(list);
		box->setCurrentIndex(index >= 0 && index < list.size() ? index : -1);
	}
}

void GadoPanel::publishMesa()
{
	for (bool phones : {true, false}) {
		const auto &list = phones ? data.mesaPhones : data.mesaDescriptions;
		const int index = phones ? data.selectedMesaPhone : data.selectedMesaDescription;
		auto row = [phones](const QString &text) {
			return phones ? QJsonObject{{"TELEFONES", text}, {"TEXTO", text}, {"TEXTO CIMA", text}}
				      : QJsonObject{{"DESCRICAO", text},
						    {QStringLiteral("DESCRIÇÃO"), text},
						    {"TEXTO", text},
						    {"TEXTO BAIXO", text}};
		};
		QJsonArray all;
		for (const QString &text : list) {
			all.append(row(text));
		}
		const QString endpoint = phones ? QStringLiteral("gado-mesa-telefones")
						: QStringLiteral("gado-mesa-descricao");
		host->publishJson(endpoint,
				  QJsonDocument(QJsonArray{row(list.value(index))}).toJson(QJsonDocument::Compact));
		host->publishJson(endpoint + QStringLiteral("-lista"),
				  QJsonDocument(all).toJson(QJsonDocument::Compact));
	}
}

void GadoPanel::editMesaLive(bool phones)
{
	auto *box = phones ? mesaPhoneBox : mesaDescriptionBox;
	auto &list = phones ? data.mesaPhones : data.mesaDescriptions;
	int &index = phones ? data.selectedMesaPhone : data.selectedMesaDescription;
	if (index < 0 || index >= list.size()) {
		index = list.size();
		list.append(box->lineEdit()->text());
	} else {
		list[index] = box->lineEdit()->text();
	}
	changed();
	publishMesa();
}

void GadoPanel::finishMesaEdit(bool phones)
{
	auto *box = phones ? mesaPhoneBox : mesaDescriptionBox;
	if (!box->lineEdit()->isModified()) {
		return;
	}
	box->lineEdit()->setModified(false);
	const QSignalBlocker combo(box), edit(box->lineEdit());
	const auto &list = phones ? data.mesaPhones : data.mesaDescriptions;
	const int index = phones ? data.selectedMesaPhone : data.selectedMesaDescription;
	box->clear();
	box->addItems(list);
	box->setCurrentIndex(index);
}

void GadoPanel::editMesaList(bool phones)
{
	QDialog dialog(this);
	dialog.setWindowTitle(phones ? tr("Desk phones") : tr("Desk descriptions"));
	dialog.resize(760, 480);
	auto *layout = new QVBoxLayout(&dialog);
	layout->addWidget(new QLabel(tr("One line per option: the whole line goes to the GC."), &dialog));
	auto *table = new QTableWidget(0, 1, &dialog);
	table->setHorizontalHeaderLabels({phones ? tr("PHONES (THE WHOLE LINE)") : tr("DESCRIPTION (THE LOWER LINE)")});
	table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	auto append = [table](const QString &text) {
		int row = table->rowCount();
		table->insertRow(row);
		table->setItem(row, 0, new QTableWidgetItem(text));
	};
	for (const QString &text : (phones ? data.mesaPhones : data.mesaDescriptions)) {
		append(text);
	}
	layout->addWidget(table, 1);
	auto *row = new QHBoxLayout;
	auto *add = new QPushButton(tr("Add"), &dialog), *remove = new QPushButton(tr("Remove"), &dialog),
	     *import = new QPushButton(tr("Import TXT / CSV / Excel..."), &dialog);
	for (auto *b : {add, remove, import}) {
		row->addWidget(b);
	}
	layout->addLayout(row);
	connect(add, &QPushButton::clicked, &dialog, [table, append] {
		append({});
		table->setCurrentCell(table->rowCount() - 1, 0);
		table->editItem(table->currentItem());
	});
	connect(remove, &QPushButton::clicked, &dialog, [table] {
		if (table->currentRow() >= 0) {
			table->removeRow(table->currentRow());
		}
	});
	connect(import, &QPushButton::clicked, &dialog, [this, &dialog, append, import, phones] {
		const QString path = QFileDialog::getOpenFileName(&dialog, tr("Import the desk list"), {},
								  tr("Lists (*.txt *.csv *.xlsx);;All files (*)"));
		if (path.isEmpty()) {
			return;
		}
		import->setEnabled(false);
		if (auto *buttons = dialog.findChild<QDialogButtonBox *>()) {
			buttons->button(QDialogButtonBox::Save)->setEnabled(false);
		}
		QPointer<QDialog> target(&dialog);
		std::thread([api = host, target, path, append, import, phones] {
			QString error;
			QList<QStringList> rows;
			if (QFileInfo(path).suffix().compare(QStringLiteral("txt"), Qt::CaseInsensitive) == 0) {
				QFile file(path);
				if (!file.open(QIODevice::ReadOnly)) {
					error = file.errorString();
				} else {
					QString text = QString::fromUtf8(file.readAll());
					text.remove(QChar(0xFEFF));
					for (const QString &line : text.split(QLatin1Char('\n'))) {
						rows.append(QStringList{line.trimmed()});
					}
				}
			} else {
				rows = api->readTable(path, &error);
			}
			QMetaObject::invokeMethod(
				qApp,
				[target, rows, error, append, import, phones] {
					if (!target) {
						return;
					}
					import->setEnabled(true);
					if (auto *buttons = target->findChild<QDialogButtonBox *>()) {
						buttons->button(QDialogButtonBox::Save)->setEnabled(true);
					}
					if (!error.isEmpty()) {
						QMessageBox::warning(target, tr("Import list"), error);
						return;
					}
					for (const auto &row : rows) {
						const QString text = row.value(0).trimmed();
						if (text.isEmpty() ||
						    text.compare(phones ? QStringLiteral("TELEFONES")
									: QStringLiteral("DESCRICAO"),
								 Qt::CaseInsensitive) == 0 ||
						    text.compare(QStringLiteral("DESCRIÇÃO"), Qt::CaseInsensitive) ==
							    0) {
							continue;
						}
						append(text);
					}
				},
				Qt::QueuedConnection);
		}).detach();
	});
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
	layout->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (dialog.exec() != QDialog::Accepted) {
		return;
	}
	auto &list = phones ? data.mesaPhones : data.mesaDescriptions;
	const int oldIndex = phones ? data.selectedMesaPhone : data.selectedMesaDescription;
	const QString selected = list.value(oldIndex);
	list.clear();
	for (int i = 0; i < table->rowCount(); ++i) {
		if (table->item(i, 0) && !table->item(i, 0)->text().trimmed().isEmpty()) {
			list.append(table->item(i, 0)->text().trimmed());
		}
	}
	(phones ? data.selectedMesaPhone : data.selectedMesaDescription) = oldIndex >= 0 ? list.indexOf(selected) : -1;
	changed();
	fillMesa();
	publishMesa();
}
