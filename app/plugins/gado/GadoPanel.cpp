#include "GadoPanel.hpp"

#include "GadoDialogs.hpp"
#include "PluginApi.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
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
	connect(settingsButton, &QPushButton::clicked, this, [this] { showSettings(this); });
	root->addLayout(top);

	root->addWidget(caption(tr("CHOOSE THE LOT (type its number)"), this));
	lotBox = new QComboBox(this);
	lotBox->setEditable(true); // type to find the lot
	lotBox->setInsertPolicy(QComboBox::NoInsert);
	lotBox->completer()->setFilterMode(Qt::MatchContains);
	lotBox->completer()->setCompletionMode(QCompleter::PopupCompletion);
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

	root->addWidget(caption(tr("CURRENT BID  (type it and press Enter)"), this));
	bidEdit = new QLineEdit(this);
	bidEdit->setStyleSheet(QStringLiteral("font-size: 20pt; font-weight: 600;"));
	bidEdit->installEventFilter(this); // a click selects it all: what is typed replaces the bid
	root->addWidget(bidEdit);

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
	recTimer = new QTimer(this);
	recTimer->setInterval(500);
	connect(recTimer, &QTimer::timeout, this, &GadoPanel::showGcState);
	showGcState();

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
	recLabel->clear();
	showGcState();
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
	return {
		{QStringLiteral("gc"), gc, tr("ENTER GC / TAKE GC OUT")},
		{QStringLiteral("discard"), gc, tr("DISCARD (press again to confirm)")},
		{QStringLiteral("bid"), bids, tr("Bid"), true},
		{QStringLiteral("zero"), bids, tr("Zero the bid")},
		{QStringLiteral("nextLot"), lots, tr("Next lot")},
		{QStringLiteral("previousLot"), lots, tr("Previous lot")},
	};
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
	else if (id == QLatin1String("nextLot") || id == QLatin1String("previousLot")) {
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
	return {id == QLatin1String("nextLot") ? tr("Next\nlot") : tr("Previous\nlot")};
}

void GadoPanel::showGcState()
{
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
		recTimer->stop();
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
