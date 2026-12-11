#include "ControlWidget.hpp"

#include "Connection.hpp"
#include "Icons.hpp"
#include "Controls.hpp"
#include "PageDialog.hpp"
#include "Theme.hpp"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QHBoxLayout>
#include <QJsonValue>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QTextEdit>
#include <QUuid>
#include <QVBoxLayout>

// ---- InputRef

QString InputRef::apiValue(const Connection *c) const
{
	if (const ControllerInput *in = resolve(c))
		return in->key;
	if (key.startsWith(QLatin1Char('#')))
		return key.mid(1); // the number: obsMix takes it as it is
	return !title.isEmpty() ? title : key;
}

const ControllerInput *InputRef::resolve(const Connection *c) const
{
	return isEmpty() ? nullptr : c->state().find(key, title);
}

QJsonObject InputRef::save() const
{
	return {{QStringLiteral("key"), key}, {QStringLiteral("title"), title}};
}

InputRef InputRef::load(const QJsonValue &v)
{
	return {v[QStringLiteral("key")].toString(), v[QStringLiteral("title")].toString()};
}

// ---- Edit cover: on top of the widget in edit mode, it takes every mouse event.

namespace {

constexpr int Grip = 14; // the resize corner

// Edit mode: small buttons in the top right corner of every widget (properties, duplicate, delete).
constexpr int ToolSize = 22, ToolGap = 3, ToolMargin = 2;
enum class Tool { None, Properties, Duplicate, Delete };
constexpr Tool Tools[] = {Tool::Properties, Tool::Duplicate, Tool::Delete};

class Cover : public QWidget {
public:
	explicit Cover(ControlWidget *owner) : QWidget(owner), w(owner)
	{
		setMouseTracking(true);
		setAttribute(Qt::WA_NoSystemBackground);
		setStyleSheet(QStringLiteral("background: transparent;")); // the app's style paints every widget
	}

protected:
	QRect toolRect(int i) const
	{
		const int x = width() - ToolMargin - (3 - i) * ToolSize - (2 - i) * ToolGap;
		return {x, ToolMargin, ToolSize, ToolSize};
	}
	Tool toolAt(const QPointF &pos) const
	{
		for (int i = 0; i < 3; i++)
			if (toolRect(i).contains(pos.toPoint()))
				return Tools[i];
		return Tool::None;
	}
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x8B, 0x6C, 0xFF));
		const QPointF c(width() - 2, height() - 2);
		p.drawPolygon(QPolygonF{c, c - QPointF(Grip - 2, 0), c - QPointF(0, Grip - 2)});
		for (int i = 0; i < 3; i++) {
			const Tool t = Tools[i];
			const QRect r = toolRect(i);
			const bool over = t == hover;
			p.setBrush(over ? (t == Tool::Delete ? QColor(0xD9, 0x30, 0x30) : QColor(0x8B, 0x6C, 0xFF)) : QColor(0x1B, 0x1E, 0x26, 230));
			p.drawRoundedRect(r, 4, 4);
			const Icons::Glyph g = t == Tool::Properties ? Icons::Glyph::Gear : t == Tool::Duplicate ? Icons::Glyph::Copy : Icons::Glyph::Close;
			const QPixmap pix = Icons::icon(g).pixmap(QSize(14, 14), devicePixelRatioF());
			p.drawPixmap(QRect(r.center() - QPoint(6, 6), QSize(14, 14)), pix);
		}
	}
	void leaveEvent(QEvent *) override
	{
		hover = Tool::None;
		update();
	}
	void mousePressEvent(QMouseEvent *e) override
	{
		const Tool t = e->button() == Qt::LeftButton ? toolAt(e->position()) : Tool::None;
		if (t == Tool::Properties) {
			emit w->propertiesRequested(w);
			return;
		}
		if (t == Tool::Duplicate) {
			emit w->duplicateRequested(w);
			return;
		}
		if (t == Tool::Delete) {
			emit w->removeRequested(w);
			return;
		}
		if (e->button() == Qt::LeftButton) {
			const bool corner = e->position().x() > width() - Grip && e->position().y() > height() - Grip;
			emit w->moveRequested(w, e->globalPosition().toPoint(), corner);
		}
		else if (e->button() == Qt::RightButton)
			emit w->menuRequested(w, e->globalPosition().toPoint());
	}
	void mouseMoveEvent(QMouseEvent *e) override
	{
		if (e->buttons() & Qt::LeftButton) {
			emit w->dragMoved(e->globalPosition().toPoint()); // held: the press keeps the mouse here
			return;
		}
		const Tool t = toolAt(e->position());
		if (t != hover) {
			hover = t;
			update();
		}
		const bool corner = e->position().x() > width() - Grip && e->position().y() > height() - Grip;
		setCursor(t != Tool::None ? Qt::PointingHandCursor : corner ? Qt::SizeFDiagCursor : Qt::SizeAllCursor);
	}
	void mouseReleaseEvent(QMouseEvent *e) override
	{
		if (e->button() == Qt::LeftButton)
			emit w->dragEnded();
	}
	void mouseDoubleClickEvent(QMouseEvent *e) override
	{
		if (e->button() == Qt::LeftButton && toolAt(e->position()) == Tool::None)
			emit w->propertiesRequested(w);
	}

private:
	ControlWidget *w;
	Tool hover = Tool::None;
};

} // namespace

// ---- ControlWidget

const std::vector<ControlWidget::Kind> &ControlWidget::kinds()
{
	static const std::vector<Kind> all{Kind::Inputs, Kind::MediaList, Kind::Return, Kind::Button, Kind::Text, Kind::Label,
					   Kind::Score,  Kind::Timer,     Kind::List,   Kind::Volume, Kind::TBar};
	return all;
}

QString ControlWidget::kindName(Kind kind)
{
	switch (kind) {
	case Kind::Button:
		return tr("Button");
	case Kind::Text:
		return tr("Text Field");
	case Kind::Label:
		return tr("Label");
	case Kind::Score:
		return tr("Score");
	case Kind::Timer:
		return tr("Timer / Clock");
	case Kind::Volume:
		return tr("Volume");
	case Kind::TBar:
		return tr("T-Bar");
	case Kind::List:
		return tr("Text List");
	case Kind::Inputs:
		return tr("Inputs");
	case Kind::MediaList:
		return tr("Video List");
	case Kind::Return:
		return tr("Return (NDI / SRT / RTSP)");
	}
	return {};
}

QString ControlWidget::kindId(Kind kind)
{
	switch (kind) {
	case Kind::Button:
		return QStringLiteral("button");
	case Kind::Text:
		return QStringLiteral("text");
	case Kind::Label:
		return QStringLiteral("label");
	case Kind::Score:
		return QStringLiteral("score");
	case Kind::Timer:
		return QStringLiteral("timer");
	case Kind::Volume:
		return QStringLiteral("volume");
	case Kind::TBar:
		return QStringLiteral("tbar");
	case Kind::List:
		return QStringLiteral("list");
	case Kind::Inputs:
		return QStringLiteral("inputs");
	case Kind::MediaList:
		return QStringLiteral("medialist");
	case Kind::Return:
		return QStringLiteral("return");
	}
	return {};
}

bool ControlWidget::kindFromId(const QString &id, Kind *kind)
{
	for (Kind k : kinds())
		if (kindId(k) == id) {
			*kind = k;
			return true;
		}
	return false;
}

ControlWidget::ControlWidget(Kind kind, Connection *connection_, QWidget *parent)
	: QFrame(parent), connection(connection_), widgetKind(kind), widgetId(QUuid::createUuid().toString(QUuid::WithoutBraces)), name(kindName(kind))
{
	setObjectName(QStringLiteral("controlWidget"));
	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(2, 2, 2, 2);
	outer->setSpacing(0);

	header = new QWidget(this);
	header->setFixedHeight(26);
	auto *hl = new QHBoxLayout(header);
	hl->setContentsMargins(8, 0, 8, 0);
	nameLabel = new QLabel(name, header);
	hl->addWidget(nameLabel, 1);
	outer->addWidget(header);

	auto *body = new QWidget(this);
	body->setObjectName(QStringLiteral("widgetBody"));
	content = new QVBoxLayout(body);
	content->setContentsMargins(6, 6, 6, 6);
	content->setSpacing(4);
	outer->addWidget(body, 1);

	cover = new Cover(this);
	cover->hide();

	connect(connection, &Connection::stateChanged, this, [this] {
		refresh();
		applyLook();
	});
	applyLook();
}

void ControlWidget::setCaption(const QString &text)
{
	name = text;
	nameLabel->setText(text);
}

void ControlWidget::setHeaderShown(bool on)
{
	showHeader = on;
	header->setVisible(on && !noBox);
}

void ControlWidget::setBoxless(bool on)
{
	if (noBox == on)
		return;
	noBox = on;
	header->setVisible(showHeader && !noBox);
	headerColourShown = QColor(); // the look is made again
	applyLook();
	boxlessChanged();
}

void ControlWidget::setEditing(bool on)
{
	editMode = on;
	cover->setVisible(on);
	if (on) {
		cover->setGeometry(rect());
		cover->raise();
	}
	if (!on)
		selected = false;
	applyLook();
}

void ControlWidget::setSelected(bool on)
{
	selected = on;
	applyLook();
}

void ControlWidget::resizeEvent(QResizeEvent *event)
{
	QFrame::resizeEvent(event);
	cover->setGeometry(rect());
}

// Like an input tile: slate header, green in Preview, red on air; the card's 2 px edge in the same colour,
// violet when picked in edit mode.
void ControlWidget::applyLook()
{
	const int tally = litTally(connection->state().tally(tallyInput().resolve(connection)));
	const QColor head = tally == 2 ? Theme::ProgramGreen : tally == 1 ? Theme::PreviewOrange : colour.isValid() ? colour : Theme::InputBlue;
	if (head == headerColourShown && tally == tallyShown && property("lookSelected").toBool() == selected)
		return;
	headerColourShown = head;
	tallyShown = tally;
	setProperty("lookSelected", selected);
	header->setStyleSheet(QStringLiteral("QWidget { background: %1; }").arg(head.name()));
	nameLabel->setStyleSheet(QStringLiteral("background: transparent; font-weight: 700; color: #FFFFFF;"));
	// Without the box: the page shows through; only the selection (edit mode) draws an edge.
	const QString edge = selected ? QStringLiteral("#8B6CFF") : noBox ? QStringLiteral("transparent") : tally ? head.name() : QStringLiteral("#23262E");
	const QString card = noBox ? QStringLiteral("transparent") : QStringLiteral("#343945");
	setStyleSheet(QStringLiteral("QFrame#controlWidget { background: %2; border: 2px solid %1; }"
				     "QWidget#widgetBody { background: %2; }"
				     "QWidget#widgetBody QLabel { background: transparent; }"
				     "QWidget#widgetBody QPushButton { background: #3F4553; color: #E9ECF2; border: none; border-radius: 4px;"
				     " font-weight: 600; padding: 4px 6px; }"
				     "QWidget#widgetBody QPushButton:hover { background: #4C5364; color: #FFFFFF; }"
				     "QWidget#widgetBody QPushButton:pressed { background: #8B6CFF; }"
				     "QWidget#widgetBody QPushButton:checked { background: #F59E0B; color: #23262E; }")
			      .arg(edge, card));
	tallyChanged();
}

QJsonObject ControlWidget::save() const
{
	QJsonObject o{{QStringLiteral("type"), kindId(widgetKind)},
		      {QStringLiteral("id"), widgetId},
		      {QStringLiteral("name"), name},
		      {QStringLiteral("x"), x()},
		      {QStringLiteral("y"), y()},
		      {QStringLiteral("w"), width()},
		      {QStringLiteral("h"), height()}};
	if (colour.isValid())
		o[QStringLiteral("colour")] = colour.name();
	o[QStringLiteral("header")] = showHeader;
	if (noBox)
		o[QStringLiteral("boxless")] = true;
	if (!keyboardKey().isEmpty())
		o[QStringLiteral("keyboard")] = keyboardKey().toString(QKeySequence::PortableText);
	if (!linkedKey.isEmpty())
		o[QStringLiteral("streamDeck")] = QJsonObject{{QStringLiteral("key"), linkedKey}, {QStringLiteral("label"), linkedLabel}};
	saveOwn(o);
	return o;
}

void ControlWidget::load(const QJsonObject &o)
{
	setCaption(o.value(QStringLiteral("name")).toString(kindName(widgetKind)));
	if (!o.value(QStringLiteral("id")).toString().isEmpty())
		widgetId = o.value(QStringLiteral("id")).toString();
	const QString c = o.value(QStringLiteral("colour")).toString();
	colour = c.isEmpty() ? QColor() : QColor(c);
	const QSize size = defaultSize();
	setGeometry(o.value(QStringLiteral("x")).toInt(), o.value(QStringLiteral("y")).toInt(),
		    std::max(80, o.value(QStringLiteral("w")).toInt(size.width())),
		    std::max(60, o.value(QStringLiteral("h")).toInt(size.height())));
	setKeyboardKey(QKeySequence(o.value(QStringLiteral("keyboard")).toString(), QKeySequence::PortableText));
	linkedKey = o.value(QStringLiteral("streamDeck")).toObject().value(QStringLiteral("key")).toString();
	linkedLabel = o.value(QStringLiteral("streamDeck")).toObject().value(QStringLiteral("label")).toString();
	if (o.contains(QStringLiteral("header")) && offersNameBar())
		setHeaderShown(o.value(QStringLiteral("header")).toBool(true));
	setBoxless(o.value(QStringLiteral("boxless")).toBool());
	loadOwn(o);
	tallyShown = -1;
	refresh();
	applyLook();
}

namespace {
ControlWidget::DeckFinder finding;
}

void ControlWidget::setDeckFinder(DeckFinder finder)
{
	finding = std::move(finder);
}

const ControlWidget::DeckFinder &ControlWidget::deckFinder()
{
	return finding;
}

QKeySequence ControlWidget::keyboardKey() const
{
	return keyShortcut ? keyShortcut->key() : QKeySequence();
}

void ControlWidget::setKeyboardKey(const QKeySequence &key)
{
	if (key.isEmpty()) {
		delete keyShortcut;
		keyShortcut = nullptr;
		return;
	}
	if (!keyShortcut) {
		keyShortcut = new QShortcut(this);
		keyShortcut->setContext(Qt::WindowShortcut);
		connect(keyShortcut, &QShortcut::activated, this, [this] {
			// Not while typing (a "1" in a text box is text) and not while the page is being edited.
			QWidget *focus = QApplication::focusWidget();
			if (editMode || qobject_cast<QLineEdit *>(focus) || qobject_cast<QAbstractSpinBox *>(focus) ||
			    qobject_cast<QTextEdit *>(focus) || qobject_cast<QPlainTextEdit *>(focus))
				return;
			const QVector<DeckAction> actions = deckActions();
			if (!actions.isEmpty())
				deckPress(actions.first().id);
		});
	}
	keyShortcut->setKey(key);
}

void ControlWidget::clearDeckKey()
{
	linkedKey.clear();
	linkedLabel.clear();
}

FormPage *ControlWidget::addPropertiesPage(const QString &title)
{
	auto *page = new FormPage;
	if (pagesBeingBuilt)
		pagesBeingBuilt->append({title, page});
	return page;
}

void ControlWidget::buildProperties(FormPage *page, ApplyList &apply, PageList &more)
{
	pagesBeingBuilt = &more;
	auto *nameEdit = new QLineEdit(name, page);
	page->addRow(tr("Name:"), nameEdit, true);

	// The header's colour (Preview / on air still win when it follows an input).
	auto *colourButton = new QPushButton(page);
	auto chosen = std::make_shared<QColor>(colour);
	auto paint = [colourButton, chosen] {
		const QColor shown = chosen->isValid() ? *chosen : Theme::InputBlue;
		colourButton->setText(chosen->isValid() ? chosen->name().toUpper() : tr("Default"));
		colourButton->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: #FFFFFF; font-weight: 600; }").arg(shown.name()));
	};
	paint();
	connect(colourButton, &QPushButton::clicked, page, [page, chosen, paint] {
		const QColor c = QColorDialog::getColor(chosen->isValid() ? *chosen : Theme::InputBlue, page, tr("Header colour"));
		if (c.isValid()) {
			*chosen = c;
			paint();
		}
	});
	auto *reset = new QPushButton(tr("Default"), page);
	connect(reset, &QPushButton::clicked, page, [chosen, paint] {
		*chosen = QColor();
		paint();
	});
	auto *row = new QHBoxLayout;
	row->addWidget(colourButton, 1);
	row->addWidget(reset);
	page->addRow(tr("Colour:"), row);
	QCheckBox *headerBox = nullptr;
	if (offersNameBar()) {
		headerBox = new QCheckBox(tr("Show the name bar"), page);
		headerBox->setChecked(showHeader);
		page->addField(headerBox);
	}
	auto *boxlessBox = new QCheckBox(tr("Without the box (only the control on the page)"), page);
	boxlessBox->setChecked(noBox);
	page->addField(boxlessBox);
	page->addSpacing();

	// Stream Deck key: put the plugin's "obsMix Controller" action on a key (Widget left on "Set in the
	// Controller"), then Find here and press it, as obsMix's Shortcuts do.
	auto deck = std::make_shared<QPair<QString, QString>>(linkedKey, linkedLabel);
	QKeySequenceEdit *keyEdit = nullptr;
	if (!deckActions().isEmpty()) {
		keyEdit = new QKeySequenceEdit(keyboardKey(), page);
		keyEdit->setMaximumSequenceLength(1);
		keyEdit->setClearButtonEnabled(true);
		page->addRow(tr("Keyboard key:"), keyEdit);
		page->addNote(tr("Click the box and press the key (F1-F12, a letter, Ctrl + a key...). It presses this widget while "
				 "the Controller's window is in front."));
		auto *deckText = new QLabel(page);
		deckText->setWordWrap(true);
		auto *find = new QPushButton(tr("Find"), page);
		auto *clear = new QPushButton(tr("Remove"), page);
		auto show = [deckText, deck, clear](bool waiting) {
			deckText->setText(waiting ? tr("Press the key on the Stream Deck now...")
					  : deck->first.isEmpty() ? tr("None") : deck->second);
			deckText->setStyleSheet(waiting ? QStringLiteral("color: #FFB547; font-weight: 600;")
					       : deck->first.isEmpty() ? QStringLiteral("color: #A3ABBA;")
								   : QStringLiteral("color: #FFFFFF; font-weight: 600;"));
			clear->setEnabled(!deck->first.isEmpty() && !waiting);
		};
		show(false);
		connect(find, &QPushButton::clicked, page, [find, deck, show] {
			show(true);
			find->setEnabled(false);
			ControlWidget::setDeckFinder([find, deck, show](const QString &key, const QString &label) {
				*deck = {key, label};
				ControlWidget::setDeckFinder(nullptr);
				find->setEnabled(true);
				show(false);
			});
		});
		connect(clear, &QPushButton::clicked, page, [deck, show] {
			*deck = {};
			show(false);
		});
		// The window closed while waiting: stop.
		connect(page, &QObject::destroyed, [] { ControlWidget::setDeckFinder(nullptr); });
		auto *row = new QHBoxLayout;
		row->addWidget(deckText, 1);
		row->addWidget(find);
		row->addWidget(clear);
		page->addRow(tr("Stream Deck key:"), row);
		page->addNote(tr("On the Stream Deck, put the obsMix Controller action on a key (Widget: \"Set in the "
				 "Controller\"). Then click Find and press that key."));
		page->addSpacing();
	}

	apply.push_back([this, keyEdit] {
		if (!keyEdit)
			return;
		const QKeySequence key = keyEdit->keySequence();
		// One widget per key: the one that had it lets it go.
		if (!key.isEmpty() && parentWidget())
			for (ControlWidget *other : parentWidget()->findChildren<ControlWidget *>(Qt::FindDirectChildrenOnly))
				if (other != this && other->keyboardKey() == key) {
					other->setKeyboardKey({});
					emit other->changed();
				}
		setKeyboardKey(key);
	});
	apply.push_back([this, nameEdit, chosen, headerBox, boxlessBox, deck] {
		linkedKey = deck->first;
		linkedLabel = deck->second;
		// One widget per key: the one that had it lets it go.
		if (!linkedKey.isEmpty() && parentWidget())
			for (ControlWidget *other : parentWidget()->findChildren<ControlWidget *>(Qt::FindDirectChildrenOnly))
				if (other != this && other->linkedKey == linkedKey) {
					other->clearDeckKey();
					emit other->changed();
				}
		if (headerBox)
			setHeaderShown(headerBox->isChecked());
		setBoxless(boxlessBox->isChecked());
		setCaption(nameEdit->text().trimmed().isEmpty() ? kindName(widgetKind) : nameEdit->text().trimmed());
		colour = *chosen;
		tallyShown = -1;
	});
	ownProperties(page, apply);
	pagesBeingBuilt = nullptr;
	apply.push_back([this] {
		refresh();
		tallyShown = -1;
		applyLook();
		emit changed();
	});
}
