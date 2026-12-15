// Title Designer window (docs/14): the document, undo / redo, tools, layers, open / save. The
// canvas is TitleCanvas.cpp, the properties and animation panels TitleDesignerPanels.cpp.
#include "TitleDesigner.hpp"
#include "AppWindow.hpp"

#include "AddInputDialog.hpp"
#include "SafeAreas.hpp"

#include "TitleCanvas.hpp"
#include "TitleDesignerPanels.hpp"
#include "TitleOptionsBar.hpp"
#include "Icons.hpp"
#include "Theme.hpp"
#include "Toast.hpp"
#include "Widgets.hpp"

#include <QButtonGroup>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QMenu>
#include <QSettings>
#include <QSplitter>
#include <QDropEvent>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <thread>

namespace TitleModel {

Title::Element *at(Title::Document &doc, const ElementPath &path)
{
	QVector<Title::Element> *list = &doc.elements;
	Title::Element *e = nullptr;
	for (int i : path) {
		if (i < 0 || i >= list->size())
			return nullptr;
		e = &(*list)[i];
		list = &e->children;
	}
	return e;
}

const Title::Element *at(const Title::Document &doc, const ElementPath &path)
{
	return at(const_cast<Title::Document &>(doc), path);
}

QVector<Title::Element> *siblings(Title::Document &doc, const ElementPath &path)
{
	if (path.isEmpty())
		return nullptr;
	if (path.size() == 1)
		return &doc.elements;
	Title::Element *parent = at(doc, path.mid(0, path.size() - 1));
	return parent ? &parent->children : nullptr;
}

void move(Title::Element &e, double dx, double dy)
{
	e.rect.translate(dx, dy);
	for (Title::Element &c : e.children)
		move(c, dx, dy);
}

static bool findIn(const QVector<Title::Element> &list, const QString &name, ElementPath *path)
{
	for (int i = 0; i < list.size(); i++) {
		path->push_back(i);
		if (list[i].name == name || findIn(list[i].children, name, path))
			return true;
		path->pop_back();
	}
	return false;
}

ElementPath find(const Title::Document &doc, const QString &name)
{
	ElementPath path;
	return findIn(doc.elements, name, &path) ? path : ElementPath();
}

} // namespace TitleModel

namespace {

constexpr int PathRole = Qt::UserRole + 1;
constexpr int UndoLimit = 200;
constexpr int MoveTool = 100; // id of the Move tool's button

QVariantList pathToVariant(const ElementPath &path)
{
	QVariantList v;
	for (int i : path)
		v << i;
	return v;
}

ElementPath variantToPath(const QVariant &value)
{
	ElementPath path;
	for (const QVariant &v : value.toList())
		path << v.toInt();
	return path;
}

QString kindName(Title::Element::Kind kind)
{
	switch (kind) {
	case Title::Element::Group:
		return QStringLiteral("Group");
	case Title::Element::Rectangle:
		return QStringLiteral("Rectangle");
	case Title::Element::Ellipse:
		return QStringLiteral("Ellipse");
	case Title::Element::Triangle:
	case Title::Element::RightTriangle:
		return QStringLiteral("Triangle");
	case Title::Element::Text:
		return QStringLiteral("Text");
	case Title::Element::Image:
		return QStringLiteral("Image");
	case Title::Element::QRCode:
		return QStringLiteral("QR Code");
	}
	return QStringLiteral("Item");
}

Icons::Glyph kindGlyph(Title::Element::Kind kind)
{
	switch (kind) {
	case Title::Element::Text:
		return Icons::Glyph::TextTool;
	case Title::Element::Ellipse:
		return Icons::Glyph::Circle;
	case Title::Element::Triangle:
	case Title::Element::RightTriangle:
		return Icons::Glyph::TriangleShape;
	case Title::Element::Image:
		return Icons::Glyph::Image;
	case Title::Element::QRCode:
		return Icons::Glyph::QrCode;
	case Title::Element::Group:
		return Icons::Glyph::Folder;
	default:
		return Icons::Glyph::Square;
	}
}

// The tree shows the front-most element at the top (like any layer list); the document keeps
// the drawing order (last = front).
void fillTree(QTreeWidgetItem *parent, QTreeWidget *tree, const QVector<Title::Element> &list, const ElementPath &base)
{
	for (int i = int(list.size()) - 1; i >= 0; i--) {
		const Title::Element &e = list[i];
		ElementPath path = base;
		path << i;
		auto *item = new QTreeWidgetItem;
		item->setText(0, e.name);
		item->setIcon(0, Icons::icon(kindGlyph(e.kind), e.visible ? QColor(0xC8, 0xD0, 0xD8) : QColor(0x5F, 0x68, 0x73)));
		if (!e.visible)
			item->setForeground(0, QColor(0x6F, 0x7A, 0x85));
		item->setIcon(1, Icons::icon(e.visible ? Icons::Glyph::Eye : Icons::Glyph::EyeOff,
					     e.visible ? QColor(Qt::white) : QColor(0x6F, 0x7A, 0x85)));
		item->setIcon(2, Icons::icon(e.locked ? Icons::Glyph::Lock : Icons::Glyph::Unlock,
					     e.locked ? QColor(0xFF, 0x8C, 0x00) : QColor(0x4A, 0x54, 0x5E)));
		item->setData(0, PathRole, pathToVariant(path));
		Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
		if (e.kind == Title::Element::Group)
			flags |= Qt::ItemIsDropEnabled; // only groups take other layers inside
		item->setFlags(flags);
		if (parent)
			parent->addChild(item);
		else
			tree->addTopLevelItem(item);
		fillTree(item, tree, e.children, path);
		item->setExpanded(true);
	}
}

// After a drag in the tree: the new order and nesting, from the items (front-most first).
QVector<Title::Element> fromTree(const Title::Document &old, QTreeWidgetItem *parent, QTreeWidget *tree)
{
	QVector<Title::Element> list;
	const int count = parent ? parent->childCount() : tree->topLevelItemCount();
	for (int i = count - 1; i >= 0; i--) {
		QTreeWidgetItem *item = parent ? parent->child(i) : tree->topLevelItem(i);
		const Title::Element *e = TitleModel::at(old, variantToPath(item->data(0, PathRole)));
		if (!e)
			continue;
		Title::Element copy = *e;
		copy.children = fromTree(old, item, tree);
		list.push_back(copy);
	}
	return list;
}

QPointer<TitleDesigner> instance;

// Scrolls sideways only: the content always takes exactly the visible height (it never scrolls
// up and down, and never asks the window for more height).
class SidewaysScroll : public QScrollArea {
public:
	using QScrollArea::QScrollArea;

protected:
	void resizeEvent(QResizeEvent *event) override
	{
		if (QWidget *w = widget())
			w->setMaximumHeight(viewport()->height());
		QScrollArea::resizeEvent(event);
		if (QWidget *w = widget())
			w->setMaximumHeight(viewport()->height());
	}
};

// The layers list. A drag-and-drop runs its own event loop (on Windows, OLE's): rebuilding the
// tree from inside it (a timer firing there) deleted the items Qt was still moving and the
// program closed. So the document follows the new order only once the whole drag has finished.
class LayersTree : public QTreeWidget {
public:
	// `reordered` gets the dragged item's name (it stays selected after the move).
	explicit LayersTree(QWidget *parent, std::function<void(const QString &)> reordered)
		: QTreeWidget(parent), onReordered(std::move(reordered))
	{
	}

protected:
	void startDrag(Qt::DropActions actions) override
	{
		dropped = false;
		const QString dragged = currentItem() ? currentItem()->text(0) : QString();
		QTreeWidget::startDrag(actions); // returns when the drag is over (dropped or cancelled)
		if (dropped && onReordered)
			QTimer::singleShot(0, this, [this, dragged] { onReordered(dragged); }); // Qt is done with the items
	}
	void dropEvent(QDropEvent *event) override
	{
		QTreeWidget::dropEvent(event);
		dropped = true;
	}

private:
	std::function<void(const QString &)> onReordered;
	bool dropped = false;
};

} // namespace

void TitleDesigner::showWindow(QWidget *parent, const QString &file)
{
	if (!instance) {
		instance = new TitleDesigner(parent);
		instance->setAttribute(Qt::WA_DeleteOnClose);
		const QByteArray geometry = QSettings().value("titleDesigner/geometry").toByteArray();
		if (geometry.isEmpty() || !instance->restoreGeometry(geometry))
			instance->resize(1500, 900);
	}
	AppWindow::showBeside(instance);
	if (!file.isEmpty() && instance->confirmDiscard())
		instance->openFile(file);
}

bool TitleDesigner::closeWindow()
{
	return !instance || instance->close();
}

TitleDesigner::TitleDesigner(QWidget *parent) : QWidget(parent, Qt::Window)
{
	setStyleSheet(Theme::styleSheet() + QStringLiteral(
		"QWidget#top, QWidget#options, QWidget#status { background: #16181D; }"
		"QWidget#options { border-bottom: 1px solid #3A4050; }"
		"QWidget#tools { background: #1B1D23; }"
		"QToolButton { background: transparent; border: none; color: #C8D0D8; padding: 4px 2px; font-size: 7.5pt; }"
		"QToolButton:hover { background: #343945; }"
		"QToolButton:checked { background: #4B3A99; color: #FFFFFF; }"
		"QWidget#top QPushButton { background: transparent; padding: 4px 9px; }"
		"QWidget#top QPushButton:hover { background: #343945; }"
		"QWidget#top QPushButton:disabled { color: #5F6873; }"
		"QWidget#options QPushButton:checked { background: #4B3A99; }"
		"QLabel#panelHeader { background: #16181D; color: #9AA5B1; font-size: 8pt; font-weight: 700; padding: 5px 8px; }"
		"QTreeWidget, QListWidget, QPlainTextEdit, QDoubleSpinBox, QSpinBox, QFontComboBox { background: #16181D; border: 1px solid #565D6E; }"
		"QTreeWidget#layers { border: none; background: #23262E; }"
		"QTreeWidget#layers::item { height: 28px; }"
		"QTreeWidget#layers::item:selected { background: #4B3A99; }"
		"QLabel#section { color: #9AA5B1; font-weight: 600; padding-top: 6px; }"));
	setWindowIcon(parent ? parent->windowIcon() : QIcon());

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	// Top bar: file, undo, preview (icon and word: no hover hints in obsMix).
	auto *topBar = new QWidget(this);
	topBar->setObjectName("top");
	auto *top = new QHBoxLayout(topBar);
	top->setContentsMargins(6, 4, 8, 4);
	top->setSpacing(2);
	auto button = [this, topBar, top](Icons::Glyph glyph, const QString &text, auto slot) {
		auto *b = new QPushButton(Icons::icon(glyph), text, topBar);
		b->setIconSize(QSize(16, 16));
		b->setFocusPolicy(Qt::NoFocus);
		connect(b, &QPushButton::clicked, this, slot);
		top->addWidget(b);
		return b;
	};
	button(Icons::Glyph::FileNew, tr("New"), [this] { newTitle(); });
	button(Icons::Glyph::FolderOpen, tr("Open"), [this] { openTitle(); });
	button(Icons::Glyph::Save, tr("Save"), [this] { save(false); });
	button(Icons::Glyph::Save, tr("Save As"), [this] { save(true); });
	top->addSpacing(14);
	undoButton = button(Icons::Glyph::Undo, tr("Undo"), [this] { undo(); });
	redoButton = button(Icons::Glyph::Redo, tr("Redo"), [this] { redo(); });
	top->addSpacing(14);
	button(Icons::Glyph::Play, tr("Preview"), [this] { canvas->playPreview(TitleCanvas::PreviewAll); });
	top->addStretch();
	sizeLabel = new QLabel(topBar);
	sizeLabel->setStyleSheet(QStringLiteral("color: #9AA5B1;"));
	top->addWidget(sizeLabel);
	root->addWidget(topBar);

	canvas = new TitleCanvas(this);
	// Nothing in the window may ask for more width than the window has: when the window is wider
	// than what a part needs, fine; when it is narrower (a smaller screen, a wide side panel), a
	// part that insisted on its width pushed the whole window wider than itself and the right side
	// went off screen. So the options bar is clipped at its right end instead, and the animation
	// panel scrolls sideways.
	auto *optionsArea = new QScrollArea(this);
	optionsArea->setWidget(new TitleOptionsBar(this));
	optionsArea->setWidgetResizable(true);
	optionsArea->setFrameShape(QFrame::NoFrame);
	optionsArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	optionsArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	optionsArea->setFixedHeight(38);
	optionsArea->setMinimumWidth(0);
	root->addWidget(optionsArea);

	properties = new TitleProperties(this);
	animations = new TitleAnimationPanel(this, canvas);

	// Middle: tools | canvas over the timeline | properties over layers.
	auto *centre = new QWidget(this);
	auto *centreLayout = new QVBoxLayout(centre);
	centreLayout->setContentsMargins(0, 0, 0, 0);
	centreLayout->setSpacing(0);
	centreLayout->addWidget(canvas, 1);
	centreLayout->addWidget(buildStatus());

	auto *middle = new QSplitter(Qt::Vertical, this);
	middle->addWidget(centre);
	auto *animationsArea = new SidewaysScroll(this);
	animationsArea->setWidget(animations);
	animationsArea->setWidgetResizable(true);
	animationsArea->setFrameShape(QFrame::NoFrame);
	animationsArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	animationsArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	animationsArea->setMinimumHeight(animations->minimumSizeHint().height()); // the height it always had
	middle->addWidget(panel(tr("TIMELINE  ·  ANIMATION"), animationsArea));
	middle->setStretchFactor(0, 3);
	middle->setStretchFactor(1, 1);
	middle->setSizes({620, 300});

	auto *right = new QSplitter(Qt::Vertical, this);
	right->addWidget(panel(tr("PROPERTIES"), properties));
	right->addWidget(panel(tr("LAYERS"), buildLayers()));
	right->setSizes({520, 400});

	auto *main = new QSplitter(Qt::Horizontal, this);
	main->addWidget(buildTools());
	main->addWidget(middle);
	main->addWidget(right);
	main->setStretchFactor(1, 1);
	main->setCollapsible(0, false);
	main->setSizes({64, 1080, 380});
	root->addWidget(main, 1);

	connect(canvas, &TitleCanvas::editTextRequested, this, [this] { properties->focusText(); });
	connect(canvas, &TitleCanvas::drawRequested, this, [this](int kind, const QRectF &rect) {
		addElement(Title::Element::Kind(kind), rect);
		chooseTool(-1); // back to Move after drawing one item
	});
	connect(this, &TitleDesigner::documentChanged, this, [this] {
		refreshLayers();
		updateTitle();
	});
	// A new selection only marks its item: rebuilding the list from inside the list's own click
	// (or a drop) deleted the item being pressed or moved (no drag; a crash on drop).
	connect(this, &TitleDesigner::selectionChanged, this, &TitleDesigner::markCurrentLayer);
	doc = Title::Document();
	emit documentChanged();
	emit selectionChanged();
}

QWidget *TitleDesigner::panel(const QString &title, QWidget *content)
{
	auto *box = new QWidget(this);
	auto *l = new QVBoxLayout(box);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(0);
	auto *header = new QLabel(title, box);
	header->setObjectName("panelHeader");
	l->addWidget(header);
	l->addWidget(content, 1);
	return box;
}

QWidget *TitleDesigner::buildStatus()
{
	auto *bar = new QWidget(this);
	bar->setObjectName("status");
	auto *l = new QHBoxLayout(bar);
	l->setContentsMargins(8, 2, 8, 2);
	auto *zoom = new QLabel(bar);
	auto *fit = new QPushButton(Icons::icon(Icons::Glyph::Fit), tr("Fit"), bar);
	auto *actual = new QPushButton(tr("100%"), bar);
	for (QPushButton *b : {fit, actual}) {
		b->setFocusPolicy(Qt::NoFocus);
		b->setIconSize(QSize(14, 14));
	}
	auto *where = new QLabel(bar);
	auto *hint = new QLabel(tr("Ctrl + wheel: zoom   ·   Space + drag: move the view"), bar);
	for (QLabel *label : {zoom, where, hint})
		label->setStyleSheet(QStringLiteral("color: #9AA5B1;"));
	zoom->setMinimumWidth(44);
	l->addWidget(zoom);
	l->addWidget(fit);
	l->addWidget(actual);
	// Safe areas: the same choices as the monitors, several at once (remembered; docs/30).
	auto *safe = new QPushButton(tr("Safe area"), bar);
	safe->setCheckable(true);
	safe->setFocusPolicy(Qt::NoFocus);
	uint32_t flags = QSettings().value("titleDesigner/safeAreas", 0u).toUInt();
	if (!QSettings().contains("titleDesigner/safeAreas") && QSettings().value("titleDesigner/safeArea", false).toBool())
		flags = SafeAreas::Broadcast; // the old on / off switch
	auto safeFlags = std::make_shared<uint32_t>(flags);
	safe->setChecked(flags != 0);
	canvas->setSafeAreas(flags);
	connect(safe, &QPushButton::clicked, this, [this, safe, safeFlags] {
		safe->setChecked(*safeFlags != 0); // the menu decides, not the click
		QMenu menu(this);
		QAction *none = menu.addAction(tr("None"));
		none->setCheckable(true);
		none->setChecked(*safeFlags == 0);
		menu.addSeparator();
		for (SafeAreas::Flag f : SafeAreas::all()) {
			QAction *a = menu.addAction(SafeAreas::name(f));
			a->setCheckable(true);
			a->setChecked(*safeFlags & f);
			a->setData(uint(f));
		}
		QAction *chosen = menu.exec(safe->mapToGlobal(QPoint(0, safe->height())));
		if (!chosen)
			return;
		*safeFlags = chosen == none ? 0u : (*safeFlags ^ chosen->data().toUInt());
		QSettings().setValue("titleDesigner/safeAreas", *safeFlags);
		safe->setChecked(*safeFlags != 0);
		canvas->setSafeAreas(*safeFlags);
	});
	// Rulers (Ctrl + R) and guides (Ctrl + ;), like Photoshop.
	auto *rulers = new QPushButton(tr("Rulers"), bar);
	rulers->setCheckable(true);
	rulers->setFocusPolicy(Qt::NoFocus);
	rulers->setChecked(QSettings().value("titleDesigner/rulers", true).toBool());
	canvas->setRulers(rulers->isChecked());
	connect(rulers, &QPushButton::toggled, this, [this](bool on) {
		canvas->setRulers(on);
		QSettings().setValue("titleDesigner/rulers", on);
	});
	connect(canvas, &TitleCanvas::rulersChanged, rulers, [rulers](bool on) {
		rulers->setChecked(on);
	});
	auto *guides = new QPushButton(tr("Guides"), bar);
	guides->setFocusPolicy(Qt::NoFocus);
	auto locked = std::make_shared<bool>(QSettings().value("titleDesigner/guidesLocked", false).toBool());
	canvas->setGuidesShown(QSettings().value("titleDesigner/guides", true).toBool());
	canvas->setGuidesLocked(*locked);
	connect(canvas, &TitleCanvas::guidesShownChanged, this, [](bool on) { QSettings().setValue("titleDesigner/guides", on); });
	connect(guides, &QPushButton::clicked, this, [this, guides, locked] {
		QMenu menu(this);
		QAction *show = menu.addAction(tr("Show Guides	Ctrl+;"));
		show->setCheckable(true);
		show->setChecked(canvas->guidesShown());
		QAction *lock = menu.addAction(tr("Lock Guides"));
		lock->setCheckable(true);
		lock->setChecked(*locked);
		menu.addSeparator();
		QAction *clear = menu.addAction(tr("Clear Guides"));
		clear->setEnabled(!doc.guidesX.isEmpty() || !doc.guidesY.isEmpty());
		menu.addSeparator();
		QAction *how = menu.addAction(tr("Drag a guide out of a ruler; drag it back to remove it"));
		how->setEnabled(false);
		QAction *chosen = menu.exec(guides->mapToGlobal(QPoint(0, guides->height())));
		if (chosen == show) {
			canvas->setGuidesShown(show->isChecked());
			QSettings().setValue("titleDesigner/guides", show->isChecked());
		} else if (chosen == lock) {
			*locked = lock->isChecked();
			canvas->setGuidesLocked(*locked);
			QSettings().setValue("titleDesigner/guidesLocked", *locked);
		} else if (chosen == clear) {
			canvas->clearGuides();
		}
	});
	l->addSpacing(8);
	l->addWidget(safe);
	l->addWidget(rulers);
	l->addWidget(guides);
	l->addSpacing(16);
	l->addWidget(where);
	l->addStretch();
	l->addWidget(hint);
	connect(fit, &QPushButton::clicked, canvas, &TitleCanvas::fitToWindow);
	connect(actual, &QPushButton::clicked, this, [this] {
		canvas->zoomBy(100.0 / canvas->zoomPercent(), QPointF(canvas->width() / 2.0, canvas->height() / 2.0));
	});
	connect(canvas, &TitleCanvas::viewChanged, this,
		[this, zoom] { zoom->setText(QStringLiteral("%1%").arg(canvas->zoomPercent(), 0, 'f', 0)); });
	connect(canvas, &TitleCanvas::pointerMoved, this, [where](const QPointF &p) {
		where->setText(QStringLiteral("X %1   Y %2").arg(qRound(p.x())).arg(qRound(p.y())));
	});
	return bar;
}

QWidget *TitleDesigner::buildTools()
{
	auto *box = new QWidget(this);
	box->setObjectName("tools");
	box->setFixedWidth(64);
	auto *l = new QVBoxLayout(box);
	l->setContentsMargins(4, 6, 4, 6);
	l->setSpacing(2);
	toolGroup = new QButtonGroup(this);
	toolGroup->setExclusive(true);
	// Icon with its name under it (no hover hints in obsMix).
	auto tool = [box, l](Icons::Glyph glyph, const QString &text) {
		auto *b = new QToolButton(box);
		b->setIcon(Icons::icon(glyph));
		b->setIconSize(QSize(22, 22));
		b->setText(text);
		b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
		b->setFocusPolicy(Qt::NoFocus);
		b->setFixedWidth(56);
		l->addWidget(b, 0, Qt::AlignHCenter);
		return b;
	};
	// Button ids: the kind of item the tool draws; MoveTool for Move (-1 would mean "any id" to Qt).
	const std::pair<Icons::Glyph, int> modes[] = {{Icons::Glyph::Pointer, MoveTool},
						      {Icons::Glyph::TextTool, Title::Element::Text},
						      {Icons::Glyph::Square, Title::Element::Rectangle},
						      {Icons::Glyph::Circle, Title::Element::Ellipse},
						      {Icons::Glyph::TriangleShape, Title::Element::Triangle},
						      {Icons::Glyph::QrCode, Title::Element::QRCode}};
	const QString names[] = {tr("Move"), tr("Text"), tr("Rectangle"), tr("Ellipse"), tr("Triangle"), tr("QR Code")};
	for (int i = 0; i < 6; i++) {
		QToolButton *b = tool(modes[i].first, names[i]);
		b->setCheckable(true);
		toolGroup->addButton(b, modes[i].second);
	}
	toolGroup->button(MoveTool)->setChecked(true);
	connect(toolGroup, &QButtonGroup::idClicked, this, [this](int id) { chooseTool(id == MoveTool ? -1 : id); });
	connect(tool(Icons::Glyph::Image, tr("Image")), &QToolButton::clicked, this, [this] { addImage(); });
	connect(tool(Icons::Glyph::Folder, tr("Group")), &QToolButton::clicked, this,
		[this] { addElement(Title::Element::Group, QRectF()); });
	auto *line = new QFrame(box);
	line->setFrameShape(QFrame::HLine);
	line->setStyleSheet(QStringLiteral("color: #3A4050;"));
	l->addWidget(line);
	connect(tool(Icons::Glyph::Copy, tr("Duplicate")), &QToolButton::clicked, this, [this] { duplicateSelected(); });
	connect(tool(Icons::Glyph::Trash, tr("Delete")), &QToolButton::clicked, this, [this] { deleteSelected(); });
	l->addStretch();
	return box;
}

void TitleDesigner::chooseTool(int kind)
{
	if (QAbstractButton *b = toolGroup->button(kind < 0 ? MoveTool : kind))
		b->setChecked(true);
	canvas->setTool(kind);
}

QWidget *TitleDesigner::buildLayers()
{
	auto *box = new QWidget(this);
	auto *l = new QVBoxLayout(box);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(0);
	layers = new LayersTree(box, [this](const QString &dragged) { layersDropped(dragged); });
	layers->setObjectName("layers");
	layers->setColumnCount(3);
	layers->setHeaderHidden(true);
	layers->setIconSize(QSize(16, 16));
	layers->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	layers->header()->setSectionResizeMode(1, QHeaderView::Fixed);
	layers->header()->setSectionResizeMode(2, QHeaderView::Fixed);
	layers->header()->resizeSection(1, 30);
	layers->header()->resizeSection(2, 30);
	layers->header()->setStretchLastSection(false);
	layers->setDragDropMode(QAbstractItemView::InternalMove);
	layers->setDefaultDropAction(Qt::MoveAction);
	layers->setSelectionMode(QAbstractItemView::ExtendedSelection); // Shift / Ctrl: several items
	layers->invisibleRootItem()->setFlags(layers->invisibleRootItem()->flags() | Qt::ItemIsDropEnabled);
	l->addWidget(layers, 1);
	auto *hint = new QLabel(tr("Front at the top  ·  drag to reorder or into a group  ·  eye: show  ·  lock: can't be moved"), box);
	hint->setWordWrap(true);
	hint->setStyleSheet(QStringLiteral("color: #6F7A85; font-size: 8pt; padding: 3px 8px;"));
	l->addWidget(hint);

	// Bottom row, like Photoshop's layers panel: new group, duplicate, delete.
	auto *buttons = new QHBoxLayout;
	buttons->setContentsMargins(6, 4, 6, 6);
	auto icon = [box, buttons](Icons::Glyph glyph, const QString &text) {
		auto *b = new QPushButton(Icons::icon(glyph), text, box);
		b->setIconSize(QSize(15, 15));
		b->setFocusPolicy(Qt::NoFocus);
		buttons->addWidget(b);
		return b;
	};
	connect(icon(Icons::Glyph::Folder, tr("Group")), &QPushButton::clicked, this,
		[this] { addElement(Title::Element::Group, QRectF()); });
	connect(icon(Icons::Glyph::Copy, tr("Duplicate")), &QPushButton::clicked, this, [this] { duplicateSelected(); });
	connect(icon(Icons::Glyph::Trash, tr("Delete")), &QPushButton::clicked, this, [this] { deleteSelected(); });
	buttons->addStretch();
	l->addLayout(buttons);

	// Picking in the list (Shift / Ctrl for several): the list's selection becomes the title's.
	connect(layers, &QTreeWidget::itemSelectionChanged, this, [this] {
		if (rebuilding)
			return;
		QVector<ElementPath> all;
		for (QTreeWidgetItem *item : layers->selectedItems())
			all << variantToPath(item->data(0, PathRole));
		QTreeWidgetItem *main = layers->currentItem();
		setSelection(main && main->isSelected() ? variantToPath(main->data(0, PathRole)) : ElementPath(), all);
	});
	// The eye and the lock columns: a click switches them.
	connect(layers, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int column) {
		if (rebuilding || (column != 1 && column != 2))
			return;
		const ElementPath path = variantToPath(item->data(0, PathRole));
		change([path, column](Title::Document &d) {
			if (Title::Element *e = TitleModel::at(d, path)) {
				if (column == 1)
					e->visible = !e->visible;
				else
					e->locked = !e->locked;
			}
		});
	});
	return box;
}

void TitleDesigner::refreshLayers()
{
	rebuilding = true;
	layers->clear();
	fillTree(nullptr, layers, doc.elements, {});
	rebuilding = false;
	markCurrentLayer();
}

void TitleDesigner::markCurrentLayer()
{
	// Every selected item marked; the main one is the list's current item.
	rebuilding = true;
	QTreeWidgetItem *main = nullptr;
	for (QTreeWidgetItemIterator it(layers); *it; ++it) {
		const ElementPath path = variantToPath((*it)->data(0, PathRole));
		const bool on = isSelected(path);
		if ((*it)->isSelected() != on)
			(*it)->setSelected(on);
		if (path == current)
			main = *it;
	}
	if (main && layers->currentItem() != main)
		layers->setCurrentItem(main, 0, QItemSelectionModel::NoUpdate);
	rebuilding = false;
}

void TitleDesigner::layersDropped(const QString &dragged)
{
	const QString name = dragged;
	const QVector<Title::Element> order = fromTree(doc, nullptr, layers);
	change([order](Title::Document &d) { d.elements = order; });
	select(TitleModel::find(doc, name));
}

void TitleDesigner::select(const ElementPath &path)
{
	if (path == current && TitleModel::at(doc, path) && others.isEmpty())
		return;
	current = TitleModel::at(doc, path) ? path : ElementPath();
	others.clear();
	emit selectionChanged();
}

void TitleDesigner::change(const std::function<void(Title::Document &)> &edit, const QString &key)
{
	if (key.isEmpty() || key != mergeKey) {
		undoStack.push_back(doc);
		if (undoStack.size() > UndoLimit)
			undoStack.removeFirst();
	}
	mergeKey = key;
	redoStack.clear();
	edit(doc);
	dirty = true;
	if (!TitleModel::at(doc, current))
		current.clear();
	dropStaleSelection();
	emit documentChanged();
}

void TitleDesigner::changeSelected(const std::function<void(Title::Element &)> &edit, const QString &key)
{
	const ElementPath path = current;
	if (!TitleModel::at(doc, path))
		return;
	change(
		[path, edit](Title::Document &d) {
			if (Title::Element *e = TitleModel::at(d, path))
				edit(*e);
		},
		key);
}

QString TitleDesigner::uniqueName(const QString &base) const
{
	for (int n = 1;; n++) {
		const QString name = QStringLiteral("%1 %2").arg(base).arg(n);
		if (TitleModel::find(doc, name).isEmpty())
			return name;
	}
}

void TitleDesigner::addElement(Title::Element::Kind kind, const QRectF &drawn)
{
	Title::Element e;
	e.kind = kind;
	e.name = uniqueName(kindName(kind));
	const QSizeF size = doc.size;
	switch (kind) {
	case Title::Element::Text:
		e.rect = QRectF(size.width() * 0.25, size.height() * 0.42, size.width() * 0.5, size.height() * 0.12);
		e.text = tr("New text");
		e.fontSize = 72;
		e.fill.kind = Title::Brush::Solid;
		e.fill.color = Qt::white;
		e.align = Qt::AlignHCenter | Qt::AlignVCenter;
		e.wrap = false;
		e.shrink = true;
		break;
	case Title::Element::QRCode:
		e.rect = QRectF(size.width() / 2 - 150, size.height() / 2 - 150, 300, 300);
		e.text = QStringLiteral("https://");
		break;
	case Title::Element::Group:
		e.rect = QRectF(QPointF(0, 0), size);
		break;
	default:
		e.rect = QRectF(size.width() * 0.3, size.height() * 0.35, size.width() * 0.4, size.height() * 0.3);
		e.fill.kind = Title::Brush::Solid;
		e.fill.color = QColor(0x4B, 0x3A, 0x99);
		break;
	}
	// Drawn with a tool: the box dragged out, or the usual size centred on the click.
	if (!drawn.isNull() && kind != Title::Element::Group) {
		if (drawn.width() >= 8 && drawn.height() >= 8)
			e.rect = drawn;
		else
			e.rect.moveCenter(drawn.topLeft());
	}
	ElementPath at;
	change([e, &at](Title::Document &d) {
		d.elements.push_back(e);
		at = {int(d.elements.size()) - 1};
	});
	select(at);
}

void TitleDesigner::addImage()
{
	const QString file = QFileDialog::getOpenFileName(this, tr("Image"), QSettings().value("titleDesigner/imageDir").toString(),
							  tr("Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp)"));
	if (file.isEmpty())
		return;
	QSettings().setValue("titleDesigner/imageDir", QFileInfo(file).absolutePath());
	// Read off the interface thread; the picture is kept inside the title (saved with it).
	QPointer<TitleDesigner> self(this);
	std::thread([self, file] {
		QFile f(file);
		QByteArray bytes = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
		const QImage image = QImage::fromData(bytes);
		const QSize size = image.size();
		QMetaObject::invokeMethod(
			qApp,
			[self, file, bytes, size] {
				if (!self)
					return;
				if (bytes.isEmpty() || size.isEmpty()) {
					showMessage(self, tr("Image"), tr("Could not read %1.").arg(QFileInfo(file).fileName()));
					return;
				}
				const QString resource = QUuid::createUuid().toString(QUuid::WithoutBraces) + QLatin1Char('.') +
							 QFileInfo(file).suffix().toLower();
				Title::Element e;
				e.kind = Title::Element::Image;
				e.name = self->uniqueName(QFileInfo(file).completeBaseName());
				e.source = resource;
				// Its own size, made smaller to fit the picture if it is larger.
				QSizeF s = size;
				const QSizeF canvas = self->doc.size;
				if (s.width() > canvas.width() * 0.8 || s.height() > canvas.height() * 0.8)
					s.scale(canvas * 0.8, Qt::KeepAspectRatio);
				e.rect = QRectF(QPointF((canvas.width() - s.width()) / 2, (canvas.height() - s.height()) / 2), s);
				ElementPath at;
				self->change([e, resource, bytes, &at](Title::Document &d) {
					d.resources.insert(resource, bytes);
					d.elements.push_back(e);
					at = {int(d.elements.size()) - 1};
				});
				self->select(at);
			},
			Qt::QueuedConnection);
	}).detach();
}

void TitleDesigner::deleteSelected()
{
	// Every selected item; the deepest / last first, so the other paths stay right.
	QVector<ElementPath> paths = selectedPaths();
	if (paths.isEmpty())
		return;
	std::sort(paths.begin(), paths.end(), [](const ElementPath &a, const ElementPath &b) { return b < a; });
	change([paths](Title::Document &d) {
		for (const ElementPath &path : paths)
			if (QVector<Title::Element> *list = TitleModel::siblings(d, path))
				list->removeAt(path.last());
	});
	select({});
}

void TitleDesigner::duplicateSelected()
{
	const Title::Element *e = selected();
	if (!e)
		return;
	Title::Element copy = *e;
	// Every name in the copy must be new (animations and fields find elements by name).
	std::function<void(Title::Element &)> rename = [this, &rename](Title::Element &x) {
		x.name = uniqueName(x.name);
		for (Title::Element &c : x.children)
			rename(c);
	};
	rename(copy);
	TitleModel::move(copy, 20, 20);
	const ElementPath path = current;
	ElementPath at = path;
	at.last()++;
	change([path, copy](Title::Document &d) {
		if (QVector<Title::Element> *list = TitleModel::siblings(d, path))
			list->insert(path.last() + 1, copy);
	});
	select(at);
}

void TitleDesigner::undo()
{
	if (undoStack.isEmpty())
		return;
	redoStack.push_back(doc);
	doc = undoStack.takeLast();
	mergeKey.clear();
	dirty = true;
	if (!TitleModel::at(doc, current))
		current.clear();
	emit documentChanged();
	emit selectionChanged();
}

void TitleDesigner::redo()
{
	if (redoStack.isEmpty())
		return;
	undoStack.push_back(doc);
	doc = redoStack.takeLast();
	mergeKey.clear();
	dirty = true;
	if (!TitleModel::at(doc, current))
		current.clear();
	emit documentChanged();
	emit selectionChanged();
}

void TitleDesigner::updateTitle()
{
	const QString name = path.isEmpty() ? tr("New title") : QFileInfo(path).fileName();
	setWindowTitle(tr("obsMix — Title Designer — %1%2").arg(name, dirty ? QStringLiteral(" *") : QString()));
	sizeLabel->setText(QStringLiteral("%1 x %2").arg(doc.size.width()).arg(doc.size.height()));
	undoButton->setEnabled(!undoStack.isEmpty());
	redoButton->setEnabled(!redoStack.isEmpty());
}

bool TitleDesigner::confirmDiscard()
{
	if (!dirty)
		return true;
	return confirmDestructive(this, tr("Title Designer"), tr("Discard the changes to this title?"), tr("Discard"));
}

void TitleDesigner::newTitle()
{
	if (!confirmDiscard())
		return;
	doc = Title::Document();
	path.clear();
	undoStack.clear();
	redoStack.clear();
	current.clear();
	dirty = false;
	emit documentChanged();
	emit selectionChanged();
}

void TitleDesigner::openTitle()
{
	if (!confirmDiscard())
		return;
	const QString file = QFileDialog::getOpenFileName(this, tr("Open title"), QSettings().value("titleDesigner/dir").toString(),
							  tr("Titles (*.obstitle *.gtzip *.psd *.psb)"));
	if (!file.isEmpty())
		openFile(file);
}

void TitleDesigner::openFile(const QString &file)
{
	QSettings().setValue("titleDesigner/dir", QFileInfo(file).absolutePath());
	QPointer<TitleDesigner> self(this);
	std::thread([self, file] {
		auto loaded = std::make_shared<Title::Document>();
		QString error;
		const bool ok = Title::load(file, loaded.get(), &error);
		QMetaObject::invokeMethod(
			qApp,
			[self, file, loaded, ok, error] {
				if (!self)
					return;
				if (!ok) {
					showMessage(self, tr("Open title"), tr("Could not open %1: %2").arg(QFileInfo(file).fileName(), error));
					return;
				}
				self->doc = *loaded;
				// A .gtzip or a Photoshop file is opened to be saved as an obsMix title.
				self->path = file.endsWith(QLatin1String(".obstitle"), Qt::CaseInsensitive) ? file : QString();
				self->undoStack.clear();
				self->redoStack.clear();
				self->current.clear();
				self->dirty = self->path.isEmpty();
				emit self->documentChanged();
				emit self->selectionChanged();
				if (!loaded->missingFonts.isEmpty())
					showMessage(self, tr("Fonts"),
						    tr("These fonts are not installed on this computer:\n\n%1\n\nThe texts are editable and "
						       "use another font until you install them; then they look as in the file.")
							    .arg(loaded->missingFonts.join(QLatin1Char('\n'))));
			},
			Qt::QueuedConnection);
	}).detach();
}

void TitleDesigner::save(bool askName)
{
	QString target = path;
	if (askName || target.isEmpty()) {
		target = QFileDialog::getSaveFileName(this, tr("Save title"), QSettings().value("titleDesigner/dir").toString(),
						      tr("obsMix title (*.obstitle)"));
		if (target.isEmpty())
			return;
		if (!target.endsWith(QLatin1String(".obstitle"), Qt::CaseInsensitive))
			target += QStringLiteral(".obstitle");
		QSettings().setValue("titleDesigner/dir", QFileInfo(target).absolutePath());
	}
	// Written on a worker thread; the window keeps working meanwhile.
	Toast::show(this, tr("Saving title..."), Toast::Kind::Busy);
	QPointer<TitleDesigner> self(this);
	auto copy = std::make_shared<Title::Document>(doc);
	std::thread([self, copy, target] {
		QString error;
		const bool ok = Title::save(*copy, target, &error);
		QMetaObject::invokeMethod(
			qApp,
			[self, target, ok, error] {
				if (!self)
					return;
				if (!ok) {
					Toast::show(self, tr("Not saved"), Toast::Kind::Error);
					showMessage(self, tr("Save title"), tr("Could not save %1: %2").arg(QFileInfo(target).fileName(), error));
					return;
				}
				Toast::show(self, tr("Saved  ·  %1").arg(QFileInfo(target).fileName()));
				AddInputDialog::rememberTitle(target); // first in Add Input > Title > Recent
				self->path = target;
				self->dirty = false;
				self->updateTitle();
			},
			Qt::QueuedConnection);
	}).detach();
}

void TitleDesigner::closeEvent(QCloseEvent *event)
{
	canvas->stopPreview();
	if (!confirmDiscard()) {
		event->ignore();
		return;
	}
	QSettings().setValue("titleDesigner/geometry", saveGeometry());
	event->accept();
}

void TitleDesigner::keyPressEvent(QKeyEvent *event)
{
	const bool ctrl = event->modifiers() & Qt::ControlModifier;
	const bool shift = event->modifiers() & Qt::ShiftModifier;
	if (ctrl && (event->key() == Qt::Key_Y || (event->key() == Qt::Key_Z && shift)))
		redo();
	else if (ctrl && event->key() == Qt::Key_Z)
		undo();
	else if (ctrl && event->key() == Qt::Key_S)
		save(false);
	else if (ctrl && event->key() == Qt::Key_D)
		duplicateSelected();
	else
		QWidget::keyPressEvent(event);
}
