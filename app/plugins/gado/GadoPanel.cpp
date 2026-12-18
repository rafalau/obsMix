#include "GadoPanel.hpp"

#include "GadoDialogs.hpp"
#include "PluginApi.hpp"

#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QComboBox>
#include <QEvent>
#include <QCompleter>
#include <QFile>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <thread>

namespace {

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
	root->addLayout(top);

	root->addWidget(caption(tr("CHOOSE THE LOT (type its number)"), this));
	lotBox = new QComboBox(this);
	lotBox->setEditable(true); // type to find the lot
	lotBox->setInsertPolicy(QComboBox::NoInsert);
	lotBox->completer()->setFilterMode(Qt::MatchContains);
	lotBox->completer()->setCompletionMode(QCompleter::PopupCompletion);
	lotBox->setStyleSheet(QStringLiteral("font-size: 14pt;"));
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

	root->addWidget(caption(tr("CURRENT BID  (type it and press Enter)"), this));
	bidEdit = new QLineEdit(this);
	bidEdit->setStyleSheet(QStringLiteral("font-size: 20pt; font-weight: 600;"));
	bidEdit->installEventFilter(this); // a click selects it all: what is typed replaces the bid
	root->addWidget(bidEdit);

	auto *quick = new QGridLayout;
	quick->setSpacing(6);
	const int steps[] = {5, 10, 20, 50, 100, -10, -20};
	int i = 0;
	for (int step : steps) {
		auto *b = new QPushButton(step > 0 ? QStringLiteral("+%1").arg(step) : QString::number(step), this);
		b->setMinimumHeight(34);
		b->setFocusPolicy(Qt::NoFocus);
		b->setStyleSheet(step > 0 ? QStringLiteral("QPushButton { background: #7A1F1F; color: white; font-weight: 600; }")
					  : QStringLiteral("QPushButton { background: #5A2A2A; color: white; font-weight: 600; }"));
		connect(b, &QPushButton::clicked, this, [this, step] { setBid(std::max(0.0, bid + step)); });
		quick->addWidget(b, i / 5, i % 5);
		i++;
	}
	auto *zero = new QPushButton(tr("Zero"), this);
	zero->setMinimumHeight(34);
	zero->setFocusPolicy(Qt::NoFocus);
	zero->setStyleSheet(QStringLiteral("QPushButton { background: #7A2E6E; color: white; font-weight: 600; }"));
	connect(zero, &QPushButton::clicked, this, [this] { setBid(0); });
	quick->addWidget(zero, 1, 2, 1, 3);
	root->addLayout(quick);

	// The addresses the GC reads, each with Copy.
	root->addSpacing(6);
	auto link = [this, root](const QString &title) {
		root->addWidget(caption(title, this));
		auto *row = new QHBoxLayout;
		auto *url = new QLabel(this);
		url->setTextInteractionFlags(Qt::TextSelectableByMouse);
		url->setStyleSheet(QStringLiteral("color: #C9D1DD;"));
		row->addWidget(url, 1);
		auto *copy = new QPushButton(tr("Copy"), this);
		copy->setFocusPolicy(Qt::NoFocus);
		connect(copy, &QPushButton::clicked, this, [url, copy] {
			QGuiApplication::clipboard()->setText(url->text());
			copy->setText(tr("Copied"));
			QTimer::singleShot(1200, copy, [copy] { copy->setText(tr("Copy")); });
		});
		row->addWidget(copy);
		root->addLayout(row);
		return url;
	};
	operationUrl = link(tr("JSON FOR THE GC (operation)"));
	phonesUrl = link(tr("JSON OF THE PHONES (table, one at a time)"));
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
	connect(lotBox, &QComboBox::activated, this, &GadoPanel::chooseLot);
	// Its number and Enter: that lot (else the first that starts with what was typed).
	connect(lotBox->lineEdit(), &QLineEdit::returnPressed, this, [this] {
		const Gado::Auction *a = data.current();
		const QString typed = lotBox->currentText().trimmed();
		if (!a || typed.isEmpty())
			return;
		int found = -1;
		for (int i = 0; i < a->lots.size() && found < 0; i++)
			if (a->lots[i].number.compare(typed, Qt::CaseInsensitive) == 0)
				found = i;
		for (int i = 0; i < a->lots.size() && found < 0; i++)
			if (lotBox->itemText(i).startsWith(typed, Qt::CaseInsensitive))
				found = i;
		if (found < 0)
			return;
		lotBox->setCurrentIndex(found);
		chooseLot(found);
		bidEdit->setFocus(); // next: the bid
		bidEdit->selectAll();
	});

	// Typed values: taken when the field is left or Enter is pressed.
	auto onEdit = [this](QLineEdit *edit, std::function<void(double, const QString &)> apply) {
		connect(edit, &QLineEdit::editingFinished, this, [this, edit, apply] {
			if (!edit->isModified())
				return;
			edit->setModified(false);
			bool ok = false;
			const double v = Gado::parse(edit->text(), &ok);
			if (ok)
				apply(v, edit->text().trimmed());
			showValues();
			send();
		});
	};
	onEdit(number, [this](double, const QString &t) {
		if (Gado::Lot *l = lot()) {
			l->number = t;
			changed();
			fillLots();
		}
	});
	connect(animals, &QLineEdit::editingFinished, this, [this] {
		if (!animals->isModified())
			return;
		animals->setModified(false);
		if (Gado::Lot *l = lot()) {
			l->animals = animals->text().trimmed();
			changed();
			fillLots();
		}
		send();
	});
	auto setWeight = [this](double w) {
		if (Gado::Lot *l = lot()) {
			l->weight = w;
			changed();
			fillLots();
		}
	};
	onEdit(kg, [setWeight](double v, const QString &) { setWeight(v); });
	onEdit(arroba, [setWeight](double v, const QString &) { setWeight(v * 30); }); // @ = 30 kg
	onEdit(perKg, [this](double v, const QString &) {
		if (Gado::Lot *l = lot())
			bid = v * l->weight;
	});
	onEdit(perArroba, [this](double v, const QString &) {
		if (Gado::Lot *l = lot())
			bid = v * l->weight / 30;
	});
	connect(bidEdit, &QLineEdit::returnPressed, this, [this] {
		bool ok = false;
		const double v = Gado::parse(bidEdit->text(), &ok);
		bidEdit->setModified(false); // shown again as the GC shows it (50.000,00)
		if (ok)
			setBid(v);
		bidEdit->selectAll();
	});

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

bool GadoPanel::eventFilter(QObject *watched, QEvent *event)
{
	// After the click's own handling (which would place the cursor and drop the selection).
	if (watched == bidEdit && (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonRelease))
		QTimer::singleShot(0, bidEdit, [this] { bidEdit->selectAll(); });
	return QWidget::eventFilter(watched, event);
}

void GadoPanel::loaded(const Gado::Data &d)
{
	data = d;
	ready = true;
	setEnabled(true);
	fillAuctions();
	fillLots();
	send();
}

void GadoPanel::saveNow()
{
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
	lotBox->clear();
	Gado::Auction *a = data.current();
	if (a)
		for (const Gado::Lot &l : a->lots)
			lotBox->addItem(QStringLiteral("%1   %2").arg(l.number, l.animals));
	lotIndex = a && keep >= 0 && keep < a->lots.size() ? keep : -1;
	lotBox->setCurrentIndex(lotIndex);
	if (lotIndex < 0)
		lotBox->setEditText(QString());
	showValues();
}

void GadoPanel::chooseLot(int index)
{
	Gado::Auction *a = data.current();
	if (!a || index < 0 || index >= a->lots.size())
		return;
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
		return Gado::money(bid);
	if (id == QLatin1String("perKg"))
		return Gado::money(w > 0 ? bid / w : 0);
	if (id == QLatin1String("perArroba"))
		return Gado::money(ar > 0 ? bid / ar : 0);
	return {};
}

void GadoPanel::showValues()
{
	const bool has = lot() != nullptr;
	for (QLineEdit *e : {number, animals, kg, arroba, perKg, perArroba})
		e->setEnabled(has);
	auto put = [](QLineEdit *e, const QString &text) {
		if (!e->hasFocus() || !e->isModified())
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
	operationUrl->setText(jsonAddress(QStringLiteral("gado")));
	phonesUrl->setText(jsonAddress(QStringLiteral("gado-telefones")));
}

QString GadoPanel::jsonAddress(const QString &name) const
{
	const QString url = host->jsonUrl(name);
	return url.isEmpty() ? tr("turn the Web Controller / API on in Settings") : url;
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
