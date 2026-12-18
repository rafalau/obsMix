// MainWindow: adding inputs (menu, files, drag & drop) and the input bar.

#include "MainWindow.hpp"
#include "AppWindow.hpp"
#include "Shortcuts.hpp"
#include "TitleSource.hpp"

#include "BigPreview.hpp"
#include "VideoCall.hpp"

#include "AudioMixer.hpp"
#include "Engine.hpp"
#include "Scripts.hpp"
#include "Ndi.hpp"
#include "FlowLayout.hpp"
#include "Icons.hpp"
#include "InputTile.hpp"
#include "ListPanel.hpp"
#include "ObsDisplay.hpp"
#include "Theme.hpp"
#include "AddInputDialog.hpp"
#include "AudioDialogs.hpp"
#include "InputSettingsDialog.hpp"
#include "PtzManager.hpp"
#include "Toast.hpp"
#include "PtzPositions.hpp"
#include "TitleEditor.hpp"
#include "PhotosWindow.hpp"
#include "WipeDeckWindow.hpp"
#include "RaffleWindow.hpp"
#include "SlidesWeb.hpp"
#include "BrowserInteract.hpp"
#include "Widgets.hpp"

#include <QCloseEvent>
#include <QClipboard>
#include <QPointer>
#include <QCollator>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QCheckBox>
#include <QListWidget>
#include <QTreeWidget>
#include <QPushButton>
#include <QScreen>
#include <QJsonArray>
#include <QSettings>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QSpinBox>
#include <QStandardPaths>
#include <QWindow>
#include <QScrollArea>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <thread>
#include <cmath>
#include <memory>
#include <utility>

// ---------------------------------------------------------------------------
// Adding inputs

void MainWindow::showAddInput(int page)
{
	if (inputsLocked)
		return;
	if (QDialog *open = AppWindow::find(this, QStringLiteral("addInput"))) {
		if (page >= 0)
			static_cast<AddInputDialog *>(open)->setPage(page);
		AppWindow::show(open);
		return;
	}
	auto *dialog = new AddInputDialog(engine, page, this);
	dialog->setObjectName(QStringLiteral("addInput"));
	AppWindow::showDialog(dialog, [this, dialog](bool accepted) {
		Input *made = accepted ? dialog->created() : nullptr;
		if (!made)
			return;
		putInShownCategory(made);
		// Opens a new List's items for editing.
		if (made->type == InputType::List)
			editListItems(made);
		// A new Raffle opens its window, where it is set up and drawn.
		if (made->type == InputType::Raffle)
			RaffleWindow::showFor(engine, made, this);
	});
}

// "Change": Add Input on the input's own type; what is made there replaces the input, which
// keeps its number and settings (Engine::replaceInput).
void MainWindow::changeInput(Input *input)
{
	if (inputsLocked)
		return;
	const int id = input->id;
	const QString name = QStringLiteral("changeInput%1").arg(id);
	if (QDialog *open = AppWindow::find(this, name)) {
		AppWindow::show(open);
		return;
	}
	// A capture keeps its device open: let it go first (OFFLINE) so its new resolution / frame rate can
	// be read and opened; Cancel opens it again as it was.
	const bool capture = input->type == InputType::Camera;
	if (capture && !confirmDestructive(this, tr("Change Input %1").arg(engine->numberText(input)),
					   tr("While you change it, %1 goes OFFLINE.").arg(input->name),
					   tr("Change"),
					   tr("The device is let go so its resolution and frame rate can be read and set again. "
					      "Cancel opens it again as it was.")))
		return;
	auto *dialog = new AddInputDialog(
		engine, input->audioFile ? int(AddInputDialog::AudioFile) : AddInputDialog::pageFor(int(input->type)), this);
	dialog->setObjectName(name);
	dialog->setChangeMode(engine->numberOf(input));
	if (capture) {
		dialog->preferCamera(engine->cameraDeviceOf(input));
		engine->releaseDevice(input, true);
	}
	AppWindow::showDialog(dialog, [this, dialog, id](bool accepted) {
		Input *old = engine->findInput(id);
		if (!accepted || !dialog->created()) {
			if (old)
				engine->releaseDevice(old, false);
			return;
		}
		if (!old)
			return; // removed meanwhile: the new input simply stays
		Input *in = engine->replaceInput(old, dialog->created());
		showNotice(tr("Changed: input %1").arg(engine->numberText(in)));
		showInputSettings(in); // back where the operator was
	});
}

void MainWindow::showInputAudio(Input *input)
{
	const QString name = QStringLiteral("inputAudio%1").arg(input->id);
	if (QDialog *open = AppWindow::find(this, name)) {
		AppWindow::show(open);
		return;
	}
	auto *dialog = new InputAudioDialog(engine, input, this);
	dialog->setObjectName(name);
	AppWindow::showDialog(dialog, [this](bool) { mixer->refresh(); });
}

// Its buttons that open another window close it first.
void MainWindow::showInputSettings(Input *input)
{
	if (!input)
		return;
	const bool ptzPage = std::exchange(settingsOnPtz, false);
	const int id = input->id;
	const QString name = QStringLiteral("inputSettings%1").arg(id);
	if (QDialog *open = AppWindow::find(this, name)) {
		if (ptzPage)
			static_cast<InputSettingsDialog *>(open)->showPtzPage();
		AppWindow::show(open);
		return;
	}
	auto *dialog = new InputSettingsDialog(engine, input, categoryNames, this);
	dialog->setObjectName(name);
	connect(dialog, &InputSettingsDialog::categoryChanged, this, &MainWindow::applyFilter);
	auto next = [this, dialog, id](auto signal, std::function<void(Input *)> action) {
		connect(dialog, signal, this, [this, dialog, id, action] {
			dialog->accept();
			// After the click is over: the action may ask something or close the input.
			QTimer::singleShot(0, this, [this, id, action] {
				if (Input *in = engine->findInput(id))
					action(in);
			});
		});
	};
	next(&InputSettingsDialog::audioSettingsRequested, [this](Input *in) { showInputAudio(in); });
	next(&InputSettingsDialog::editListRequested, [this](Input *in) { editListItems(in); });
	next(&InputSettingsDialog::interactRequested,
	     [this](Input *in) { AppWindow::show(new BrowserInteract(engine, in, this)); });
	next(&InputSettingsDialog::titleEditorRequested, [this](Input *in) { showTitleEditor(in); });
	next(&InputSettingsDialog::slideShowRequested, [this](Input *in) { PhotosWindow::showFor(engine, in, this); });
	next(&InputSettingsDialog::raffleRequested, [this](Input *in) { RaffleWindow::showFor(engine, in, this); });
	next(&InputSettingsDialog::changeRequested, [this](Input *in) { changeInput(in); });
	next(&InputSettingsDialog::cloneRequested, [this](Input *in) {
		if (inputsLocked)
			return;
		// The copy is the target from here on: its settings open, so its layers are the ones edited.
		if (Input *copy = engine->cloneInput(in)) {
			showNotice(tr("Cloned: input %1").arg(engine->numberText(copy)));
			showInputSettings(copy);
		}
	});
	if (ptzPage)
		dialog->showPtzPage();
	AppWindow::showDialog(dialog);
}

void MainWindow::addPtzMenu(QMenu *menu, Input *input)
{
	PtzManager *ptz = engine->ptz();
	QMenu *sub = menu->addMenu(tr("PTZ"));
	const int id = input->id;
	auto open = [this, id] {
		if (Input *in = engine->findInput(id)) {
			settingsOnPtz = true;
			showInputSettings(in);
		}
	};
	const bool connected = ptz->camera(input) && ptz->camera(input)->state() == Ptz::Camera::State::Connected;
	if (ptz->camera(input)) {
		QAction *save = sub->addAction(tr("Save Position"), this, [this, ptz, id] {
			if (Input *c = engine->findInput(id))
				ptz->savePosition(c, [this](const QString &saved, const QString &error) {
					if (!saved.isEmpty())
						Toast::show(this, tr("Position saved"));
					else if (!error.isEmpty())
						Toast::show(this, error, Toast::Kind::Error, 3000);
				});
		});
		save->setEnabled(connected);
		sub->addAction(tr("Positions..."), this, [this, id] {
			if (Input *c = engine->findInput(id))
				showPtzPositions(c);
		});
		// Each saved position: a click sends the camera there (the on-air rule decides).
		const QList<PtzManager::SavedPosition> list = ptz->positions(input);
		if (!list.isEmpty())
			sub->addSeparator();
		for (const PtzManager::SavedPosition &p : list) {
			const QString pid = p.id;
			QAction *go = sub->addAction(tr("Go to %1").arg(p.name), this, [this, ptz, id, pid] {
				QString why;
				if (Input *c = engine->findInput(id); c && !ptz->goToPosition(c, pid, &why))
					Toast::show(this, why, Toast::Kind::Error, 3000);
			});
			go->setEnabled(connected);
		}
		sub->addSeparator();
	}
	sub->addAction(ptz->camera(input) ? tr("PTZ Controls...") : tr("Set up PTZ..."), this, open);
}

void MainWindow::showTitleEditor(Input *input)
{
	// One editor per title: bring it forward if it is already open.
	for (TitleEditor *open : findChildren<TitleEditor *>())
		if (open->property("inputId").toInt() == input->id) {
			AppWindow::show(open);
			return;
		}
	auto *editor = new TitleEditor(engine, input, this);
	editor->setProperty("inputId", input->id);
	AppWindow::show(editor);
}

void MainWindow::editListItems(Input *input)
{
	listPanel->setInput(input);
	showSidePage(SideList);
}

void MainWindow::showSidePage(SidePage page)
{
	// A floating panel just comes to the front; a docked one shows in the panel right of the inputs.
	if (floating(page)) {
		AppWindow::showBeside(floatWindows[size_t(page)]);
		return;
	}
	sidePage = page;
	sideVisible = true;
	syncSidePanel();
}

void MainWindow::toggleSidePage(SidePage page)
{
	if (!floating(page) && sideVisible && sidePage == page) {
		sideVisible = false;
		syncSidePanel();
		return;
	}
	showSidePage(page);
}

void MainWindow::updateSideTabs()
{
	// Tabs only for the docked panels: a floating one is reached through its own window.
	listToggle->setVisible(!floating(SideList));
	mixerToggle->setVisible(!floating(SideMixer));
	ptzToggle->setVisible(ptzOpen && !floating(SidePtz));
	listToggle->setChecked(sideVisible && sidePage == SideList);
	mixerToggle->setChecked(sideVisible && sidePage == SideMixer);
	ptzToggle->setChecked(sideVisible && sidePage == SidePtz);
	for (size_t i = 0; i < pluginPanels.size(); i++) {
		const auto page = SidePage(SidePluginFirst + int(i));
		pluginPanels[i].tab->setVisible(!floating(page));
		pluginPanels[i].tab->setChecked(sideVisible && sidePage == page);
	}
}

void MainWindow::addPluginPanel(const QString &title, QWidget *panel)
{
	const auto page = SidePage(SidePluginFirst + int(pluginPanels.size()));
	auto *tab = new QPushButton(title, listToggle->parentWidget());
	tab->setFocusPolicy(Qt::NoFocus);
	tab->setCheckable(true);
	connect(tab, &QPushButton::clicked, this, [this, page] { toggleSidePage(page); });
	sideTabs->addWidget(tab);
	pluginPanels.push_back({title, panel, tab});
	floatWindows.resize(size_t(page) + 1);
	panel->setParent(sideStack);
	sideStack->addWidget(panel);
	// Where it was last time: floating in its window, or a tab here.
	if (QSettings().value(QStringLiteral("%1/floating").arg(panelKey(page)), false).toBool())
		QTimer::singleShot(0, this, [this, page] { detachPanel(page); });
	syncSidePanel();
}

std::vector<MainWindow::SidePage> MainWindow::sidePages() const
{
	std::vector<SidePage> pages{SideMixer, SideList, SidePtz};
	for (size_t i = 0; i < pluginPanels.size(); i++)
		pages.push_back(SidePage(SidePluginFirst + int(i)));
	return pages;
}

// A new input lands in the coloured tab that is open (TODAS: no category), not only under TODAS.
void MainWindow::putInShownCategory(Input *input)
{
	if (!input || activeCategory == -1)
		return;
	if (activeCategory == HiddenCategory) // added while Hidden Inputs is open: it goes there
		setInputHidden(input, true);
	else
		input->category = activeCategory;
	applyFilter();
}

bool MainWindow::addFile(const QString &path)
{
	Input *in = engine->addFileInput(path);
	putInShownCategory(in);
	return in != nullptr;
}

// Media dragged from Explorer / Finder, an alternative to Add Input: a video comes in as Video, a
// picture as Image, a sound file as Audio; a folder as a List of its videos, pictures and sounds (in
// name order, numbers counted as numbers). Folders are read on a worker thread: a big or network
// folder never freezes the window.
static QList<QUrl> droppedUrls(const QMimeData *mime)
{
	QList<QUrl> urls;
	if (mime && mime->hasUrls())
		for (const QUrl &url : mime->urls())
			if (url.isLocalFile())
				urls << url;
	return urls;
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
	if (!droppedUrls(event->mimeData()).isEmpty())
		event->acceptProposedAction();
}

void MainWindow::dragMoveEvent(QDragMoveEvent *event)
{
	event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
	if (inputsLocked)
		return;
	const QList<QUrl> urls = droppedUrls(event->mimeData());
	event->acceptProposedAction();
	struct Dropped {
		QString path;       // a file, or the folder of a List
		QStringList files;  // a folder's List items (empty for a file)
	};
	QPointer<MainWindow> self(this);
	std::thread([self, urls] {
		QCollator order;
		order.setNumericMode(true);
		order.setCaseSensitivity(Qt::CaseInsensitive);
		auto dropped = std::make_shared<std::vector<Dropped>>();
		int ignored = 0;
		for (const QUrl &url : urls) {
			const QFileInfo info(url.toLocalFile());
			blog(LOG_INFO, "[obsMix] dropped: %s (%s)", info.absoluteFilePath().toUtf8().constData(),
			     info.isDir() ? "folder" : info.isFile() ? "file" : "not found");
			if (info.isDir()) {
				QStringList files;
				for (const QFileInfo &entry : QDir(info.absoluteFilePath()).entryInfoList(QDir::Files))
					if (Engine::isListFile(entry.fileName()))
						files << entry.absoluteFilePath();
				std::sort(files.begin(), files.end(), [&order](const QString &x, const QString &y) {
					return order.compare(QFileInfo(x).fileName(), QFileInfo(y).fileName()) < 0;
				});
				if (files.isEmpty())
					ignored++;
				else
					dropped->push_back({info.absoluteFilePath(), files});
			} else if (info.isFile() && Engine::isMediaFile(info.fileName())) {
				dropped->push_back({info.absoluteFilePath(), {}});
			} else {
				ignored++;
			}
		}
		QMetaObject::invokeMethod(
			qApp,
			[self, dropped, ignored] {
				if (!self)
					return;
				for (const Dropped &d : *dropped) {
					if (d.files.isEmpty())
						self->addFile(d.path);
					else { // a folder comes in as a List that follows the folder, in the open tab too
						Input *list = self->engine->addListInput(QFileInfo(d.path).fileName(), d.files);
						self->engine->setListFolder(list, d.path, true);
						self->putInShownCategory(list);
					}
				}
				if (ignored)
					self->showNotice(tr("%n dropped item(s) skipped: no video, picture or sound in them", nullptr, ignored));
			},
			Qt::QueuedConnection);
	}).detach();
}

// ---------------------------------------------------------------------------
// Input bar

void MainWindow::onInputsChanged()
{
	for (const auto &input : engine->inputs()) {
		Input *in = input.get();
		if (tiles.count(in))
			continue;
		auto *tile = new InputTile(engine, in, inputContainer);
		connect(tile, &InputTile::contextMenuRequested, this, &MainWindow::showInputMenu);
		connect(tile, &InputTile::closeRequested, this, &MainWindow::confirmCloseInput);
		connect(tile, &InputTile::bigPreviewRequested, this, &MainWindow::showBigPreview);
		connect(tile, &InputTile::settingsRequested, this, &MainWindow::showInputSettings);
		tile->setLocked(inputsLocked);
		flow->addWidget(tile);
		tiles[in] = tile;
		// The mixer only lists inputs that carry audio (not a capture with Audio "None").
		if (engine->audio()->hasAudio(in->source))
			mixer->addInput(in);
	}
	// Keep the tiles in input-number order (an input can be added at, or moved to, any number).
	const auto &all = engine->inputs();
	bool inOrder = flow->count() == int(all.size());
	for (int i = 0; inOrder && i < flow->count(); i++)
		inOrder = flow->itemAt(i)->widget() == tiles[all[size_t(i)].get()];
	if (!inOrder) {
		for (const auto &input : all)
			flow->removeWidget(tiles[input.get()]);
		for (const auto &input : all)
			flow->addWidget(tiles[input.get()]);
	}
	applyFilter();
	refreshState();
}

void MainWindow::onInputRemoved(Input *input)
{
	if (bigPreview->input() == input)
		bigPreview->close();
	auto it = tiles.find(input);
	if (it != tiles.end()) {
		// deleteLater: the removal can be triggered from inside the tile's own signal handlers.
		it->second->hide();
		for (QTimer *timer : it->second->findChildren<QTimer *>())
			timer->stop(); // nothing of it may use the input after this
		flow->removeWidget(it->second);
		it->second->deleteLater();
		tiles.erase(it);
	}
	mixer->removeInput(input);
}

void MainWindow::applyFilter()
{
	for (size_t i = 0; i < categoryButtons.size(); i++)
		categoryButtons[i]->setChecked(int(i) - 1 == activeCategory);
	if (hiddenTab) {
		hiddenTab->setChecked(activeCategory == HiddenCategory);
		const int hidden = engine->hiddenCount();
		hiddenTab->setText(hidden ? tr("Hidden Inputs (%1)").arg(hidden) : tr("Hidden Inputs"));
	}

	const QString text = search ? search->text().trimmed() : QString();
	// Every word must be in the name, or the text is the input's number.
	const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
	int shown = 0, inTab = 0;
	// One repaint and one layout for the whole change, not one per tile; the ones leaving go first.
	if (inputContainer)
		inputContainer->setUpdatesEnabled(false);
	std::vector<std::pair<InputTile *, bool>> changes;
	for (auto &[input, tile] : tiles) {
		// The Hidden Inputs tab shows only those; every other tab, none of them.
		bool visible = activeCategory == HiddenCategory ? input->hidden
							       : !input->hidden && (activeCategory < 0 || input->category == activeCategory);
		inTab += visible;
		if (visible && !words.isEmpty()) {
			const bool byName = std::all_of(words.begin(), words.end(),
							[&](const QString &w) { return input->name.contains(w, Qt::CaseInsensitive); });
			visible = byName || engine->numberText(input).compare(text, Qt::CaseInsensitive) == 0;
		}
		shown += visible;
		if (tile->isHidden() == visible) // shown / hidden by hand, whatever its parent is
			changes.emplace_back(tile, visible);
	}
	std::stable_partition(changes.begin(), changes.end(), [](const auto &c) { return !c.second; });
	for (const auto &[tile, visible] : changes)
		tile->setVisible(visible);
	if (searchCount) {
		searchCount->setText(words.isEmpty() ? QString() : shown ? tr("%1 of %2").arg(shown).arg(inTab) : tr("No input found"));
		searchCount->setStyleSheet(shown ? QStringLiteral("background: transparent; color: #B9A8FF; font-weight: 600; padding-left: 8px;")
						 : QStringLiteral("background: transparent; color: #F87171; font-weight: 600; padding-left: 8px;"));
	}
	flow->invalidate();
	if (inputContainer)
		inputContainer->setUpdatesEnabled(true);
}

void MainWindow::showInputMenu(Input *input, const QPoint &globalPos)
{
	QMenu menu(this);
	// A Video / List starts with Show/Hide PlayBack Speed (a speed strip next to the tile).
	QAction *speed = nullptr;
	if (Engine::supportsSpeed(input)) {
		speed = menu.addAction(tr("Show/Hide PlayBack Speed"));
		menu.addSeparator();
	}
	// The items of a List / the photos of a Photos input at the top of the menu (click one to jump
	// to it) - in a box that scrolls past 12 rows, so a long playlist never fills the screen. Typing
	// filters it (the box above it takes the keys at once); Enter takes the first item left.
	int picked = -1;
	// Drawn as the List window draws them: the one playing in green, bold, with the play arrow; items
	// switched off in grey; the time on the right (a List).
	auto addItems = [&menu, &picked](const QStringList &labels, int current, const std::vector<bool> &enabled,
					 const QStringList &times = {}) {
		if (labels.isEmpty())
			return;
		auto *holder = new QWidget;
		auto *column = new QVBoxLayout(holder);
		column->setContentsMargins(8, 4, 8, 0);
		column->setSpacing(4);
		auto *filter = new QLineEdit(holder);
		filter->setPlaceholderText(tr("Type to filter"));
		filter->setClearButtonEnabled(true);
		filter->setStyleSheet(QStringLiteral("QLineEdit { background: #1A2027; color: #E7EAF0; border: 1px solid #4A5163; "
						     "padding: 3px 6px; }"));
		column->addWidget(filter);
		auto *box = new QTreeWidget(holder);
		column->addWidget(box);
		box->setObjectName("menuItems");
		box->setColumnCount(times.isEmpty() ? 1 : 2);
		box->setHeaderHidden(true);
		box->setRootIsDecorated(false);
		box->setIndentation(0);
		box->setUniformRowHeights(true);
		box->setFrameShape(QFrame::NoFrame);
		box->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		box->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
		box->setStyleSheet(QStringLiteral(
			"QTreeWidget#menuItems { background: transparent; outline: none; }"
			"QTreeWidget#menuItems::item { padding: 4px 4px; }"
			"QTreeWidget#menuItems::item:hover { background: #3A4652; }"
			"QTreeWidget#menuItems::item:selected { background: #34404C; }"));
		const QColor playing(0x3C, 0xE0, 0x6E), on(Qt::white), off(0x6E, 0x7A, 0x86);
		const QIcon arrow = Icons::icon(Icons::Glyph::Play, playing);
		QFont bold = box->font();
		bold.setBold(true);
		int widest = 0, timeWidth = 0;
		for (int i = 0; i < labels.size(); i++) {
			auto *item = new QTreeWidgetItem(box, {labels[i]});
			const bool isCurrent = i == current;
			const bool isOn = i >= int(enabled.size()) || enabled[size_t(i)];
			item->setData(0, Qt::UserRole, i);
			// The arrow only on the one playing (as in the List window).
			item->setIcon(0, isCurrent ? arrow : QIcon());
			if (i < times.size()) {
				item->setText(1, times[i]);
				item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
				timeWidth = std::max(timeWidth, QFontMetrics(bold).horizontalAdvance(times[i]));
			}
			for (int c = 0; c < box->columnCount(); c++) {
				item->setForeground(c, isCurrent ? playing : isOn ? on : off);
				if (isCurrent)
					item->setFont(c, bold);
			}
			if (!isOn)
				item->setFlags(Qt::NoItemFlags);
			widest = std::max(widest, QFontMetrics(bold).horizontalAdvance(labels[i]));
		}
		const int row = std::max(24, box->sizeHintForRow(0));
		const int rows = std::min<int>(int(labels.size()), 12);
		const int scroll = labels.size() > rows ? 14 : 0;
		box->setFixedHeight(rows * row + 4);
		const int width = std::clamp(widest + 40 + (timeWidth ? timeWidth + 24 : 0) + scroll, 260, 680);
		box->setFixedWidth(width);
		if (timeWidth) {
			box->setColumnWidth(1, timeWidth + 16);
			box->setColumnWidth(0, width - scroll - timeWidth - 20);
		}
		if (current >= 0 && current < labels.size())
			box->scrollToItem(box->topLevelItem(current), QAbstractItemView::PositionAtCenter);
		QObject::connect(box, &QTreeWidget::itemClicked, &menu, [&menu, &picked](QTreeWidgetItem *item) {
			picked = item->data(0, Qt::UserRole).toInt();
			menu.close();
		});
		QObject::connect(filter, &QLineEdit::textChanged, box, [box, labels](const QString &typed) {
			const QString text = typed.trimmed();
			for (int i = 0; i < box->topLevelItemCount(); i++)
				box->topLevelItem(i)->setHidden(!text.isEmpty() && !labels[i].contains(text, Qt::CaseInsensitive));
		});
		QObject::connect(filter, &QLineEdit::returnPressed, &menu, [&menu, &picked, box] {
			for (int i = 0; i < box->topLevelItemCount(); i++)
				if (!box->topLevelItem(i)->isHidden() && (box->topLevelItem(i)->flags() & Qt::ItemIsEnabled)) {
					picked = i;
					menu.close();
					return;
				}
		});
		auto *action = new QWidgetAction(&menu);
		action->setDefaultWidget(holder);
		menu.addAction(action);
		menu.addSeparator();
		// The menu would take letters as shortcuts: the filter has the keyboard from the start.
		QObject::connect(&menu, &QMenu::aboutToShow, filter, [filter] {
			QTimer::singleShot(0, filter, [filter] { filter->setFocus(Qt::PopupFocusReason); });
		});
	};
	// A List shows its items first, then Edit Items.
	QAction *editList = nullptr, *syncFolder = nullptr;
	if (input->type == InputType::List) {
		QStringList titles;
		std::vector<bool> enabled;
		QStringList times;
		for (const ListItem &item : input->list) {
			titles << item.title;
			enabled.push_back(item.enabled);
			// As the List window shows it: an image stays its seconds, a video its length.
			const qint64 ms = Engine::isImageFile(item.path) ? qint64(input->imageSeconds) * 1000 : item.durationMs;
			const qint64 sec = ms / 1000;
			times << (ms < 0 ? QString()
					 : QStringLiteral("%1:%2:%3")
						   .arg(sec / 3600, 2, 10, QChar('0'))
						   .arg((sec / 60) % 60, 2, 10, QChar('0'))
						   .arg(sec % 60, 2, 10, QChar('0')));
		}
		addItems(titles, input->listIndex, enabled, times);
		editList = menu.addAction(tr("Edit Items"));
		if (!input->listFolder.isEmpty()) {
			// Made from a folder: new files in it come in by themselves (docs/07).
			syncFolder = menu.addAction(tr("Sync with Folder"));
			syncFolder->setCheckable(true);
			syncFolder->setChecked(input->listSync);
		}
		menu.addSeparator();
	}
	// A Photos input lists its photos, then its own actions.
	QAction *slideShow = nullptr, *refreshPhotos = nullptr, *openFolder = nullptr, *phoneLink = nullptr;
	if (input->photos) {
		const bool slides = input->type == InputType::Slides;
		QStringList names;
		for (int i = 0; i < input->photos->files.size(); i++)
			names << (slides ? tr("Slide %1").arg(i + 1) : QFileInfo(input->photos->files[i]).fileName());
		addItems(names, input->photos->index, {});
		slideShow = menu.addAction(tr("SlideShow Settings"));
		refreshPhotos = menu.addAction(slides ? tr("Reload Presentation") : tr("Refresh Photos"));
		openFolder = menu.addAction(slides ? tr("Open Presentation") : tr("Open Source Folder"));
		if (slides)
			phoneLink = menu.addAction(tr("Copy Phone Control Link"));
		menu.addSeparator();
	}
	// A Raffle: its window, and Draw / Reset right here.
	QAction *raffleWindow = nullptr, *raffleDraw = nullptr, *raffleReset = nullptr;
	if (input->type == InputType::Raffle) {
		raffleWindow = menu.addAction(tr("Raffle Window"));
		raffleDraw = menu.addAction(tr("Draw"));
		raffleDraw->setEnabled(!engine->raffleDrawing(input));
		raffleReset = menu.addAction(tr("Reset Raffle"));
		menu.addSeparator();
	}
	// A wipe of the Wipe Deck: its videos can be changed (docs/45).
	QAction *editWipe = nullptr;
	if (engine->isWipe(input)) {
		editWipe = menu.addAction(tr("Edit Wipe"));
		menu.addSeparator();
	}
	QAction *titleEditor = nullptr, *titleReload = nullptr;
	QList<QHash<QString, QString>> titlePresets;
	if (input->type == InputType::Title) {
		// The entries saved in the Title Editor, like a List's items: click one to show it.
		titlePresets = engine->titlePresets(input);
		if (!titlePresets.isEmpty()) {
			const QVector<Title::Field> fields = TitleSource::fields(input->source);
			const QHash<QString, QString> now = engine->titleValues(input);
			QStringList labels;
			int current = -1;
			for (int i = 0; i < titlePresets.size(); i++) {
				QStringList parts;
				for (const Title::Field &f : fields)
					if (!f.image)
						parts << titlePresets[i].value(f.name).simplified();
				parts.removeAll(QString());
				labels << parts.join(QStringLiteral(", "));
				bool same = true;
				for (auto it = titlePresets[i].begin(); it != titlePresets[i].end() && same; ++it)
					same = now.value(it.key()) == it.value();
				if (same && current < 0)
					current = i;
			}
			addItems(labels, current, {});
		}
		titleEditor = menu.addAction(tr("Title Editor"));
		titleReload = menu.addAction(tr("Reload"));
		menu.addSeparator();
	}
	QAction *interact = nullptr;
	if (input->type == InputType::Browser) {
		interact = menu.addAction(tr("Interact with the page..."));
		menu.addSeparator();
	}
	// Video Call: its call menu (MainWindowCall.cpp).
	if (input->type == InputType::Call) {
		addCallMenu(&menu, input);
		menu.addSeparator();
	}
	// PTZ camera (or one of its positions): its actions.
	if (InputSettingsDialog::hasPtzPage(input)) {
		addPtzMenu(&menu, input);
		menu.addSeparator();
	}
	// Reset opens the device / connection again (a camera or USB audio that froze or came out).
	QAction *reset = nullptr;
	if (Engine::canReset(input)) {
		reset = menu.addAction(tr("Reset"));
		menu.addSeparator();
	}
	// Only what belongs to the input itself (user, 2026-11-19): Preview is a click on the picture,
	// Quick Play and close have their buttons, rename is in Input Settings. Clone stays, except where
	// a copy can't work (canClone: Video Call, camera).
	QAction *settings = menu.addAction(tr("Input Settings..."));
	QAction *clone = canClone(input->type) && !inputsLocked ? menu.addAction(tr("Clone Input")) : nullptr;
	QAction *caption = nullptr; // Show Caption: the input's name at the bottom of its picture
	if (input->scene && (obs_source_get_output_flags(input->source) & OBS_SOURCE_VIDEO)) {
		caption = menu.addAction(tr("Show Caption"));
		caption->setCheckable(true);
		caption->setChecked(input->caption);
	}
	// Hidden Inputs: out of the main inputs (numbered H1, H2...), still usable as a layer (docs/38).
	QAction *hide = menu.addAction(input->hidden ? tr("Unhide Input") : tr("Hide Input"));
	QMenu *category = menu.addMenu(tr("Category"));
	QAction *none = category->addAction(tr("None"));
	none->setData(-1);
	for (int i = 0; i < 6; i++) {
		QPixmap swatch(14, 14);
		swatch.fill(Theme::CategoryColors[i]);
		QString label = categoryNames[i].isEmpty() ? tr("Category %1").arg(i + 1) : categoryNames[i];
		category->addAction(QIcon(swatch), label)->setData(i);
	}

	QAction *chosen = menu.exec(globalPos);
	if (picked >= 0) {
		if (input->type == InputType::Title && picked < titlePresets.size()) {
			engine->setTitleValues(input, titlePresets[picked]);
		} else if (input->photos) {
			engine->photosGoTo(input, picked);
		} else if (input->type == InputType::List && picked < int(input->list.size())) {
			// Keep playing if it was playing (or on air); otherwise just cue the item.
			const bool play = engine->isPlaying(input) || engine->program() == input;
			previewMonitor.position->clearPendingSeek();
			programMonitor.position->clearPendingSeek();
			engine->listGoTo(input, picked, play);
		}
		return;
	}
	if (!chosen)
		return;

	if (speed && chosen == speed) {
		engine->setShowSpeed(input, !input->showSpeed);
	} else if (slideShow && chosen == slideShow) {
		PhotosWindow::showFor(engine, input, this);
	} else if (syncFolder && chosen == syncFolder) {
		engine->setListSync(input, syncFolder->isChecked());
	} else if (editWipe && chosen == editWipe) {
		WipeDeckWindow::editWipe(engine, input, this);
	} else if (raffleWindow && chosen == raffleWindow) {
		RaffleWindow::showFor(engine, input, this);
	} else if (raffleDraw && chosen == raffleDraw) {
		QString problem;
		if (!engine->raffleDraw(input, &problem))
			showNotice(problem);
	} else if (raffleReset && chosen == raffleReset) {
		engine->raffleReset(input);
	} else if (refreshPhotos && chosen == refreshPhotos) {
		engine->refreshPhotos(input);
	} else if (openFolder && chosen == openFolder) {
		QDesktopServices::openUrl(QUrl::fromLocalFile(input->type == InputType::Slides ? input->photos->deck : input->photos->folder));
	} else if (phoneLink && chosen == phoneLink) {
		const QString link = SlidesWeb::phoneLink(input->key);
		QGuiApplication::clipboard()->setText(link);
		showNotice(tr("Phone control link copied: %1").arg(link));
	} else if (reset && chosen == reset) {
		engine->resetInput(input);
		showNotice(tr("Reset: %1").arg(input->name));
	} else if (caption && chosen == caption) {
		engine->setCaption(input, caption->isChecked());
	} else if (chosen == settings) {
		showInputSettings(input);
	} else if (clone && chosen == clone) {
		engine->cloneInput(input);
	} else if (titleReload && chosen == titleReload) {
		TitleSource::reload(input->source); // the file is read again on the title's own thread
		showNotice(tr("%1: reloaded").arg(input->name));
	} else if (titleEditor && chosen == titleEditor) {
		showTitleEditor(input);
	} else if (interact && chosen == interact) {
		(new BrowserInteract(engine, input, this))->show();
	} else if (editList && chosen == editList) {
		editListItems(input);
	} else if (chosen == hide) {
		setInputHidden(input, !input->hidden);
	} else if (chosen->parent() == category) {
		input->category = chosen->data().toInt();
		applyFilter();
	}
}

void MainWindow::setInputHidden(Input *input, bool hidden)
{
	engine->setHidden(input, hidden);
	applyFilter();
	showNotice(hidden ? tr("%1 hidden: it is %2 in Hidden Inputs").arg(input->name, engine->numberText(input))
			  : tr("%1 back in the inputs as %2").arg(input->name, engine->numberText(input)));
}

void MainWindow::confirmCloseInput(Input *input)
{
	if (!input || inputsLocked)
		return;
	const int id = input->id;
	QString text = tr("Close input %1 \"%2\"?").arg(engine->numberText(input)).arg(input->name);
	if (engine->program() == input)
		text += QStringLiteral("\n\n") + tr("Warning: it is ON AIR (Output).");
	if (!confirmDestructive(this, tr("Close input"), text, tr("Close")))
		return;
	// The input may have gone meanwhile (the dialog runs its own event loop).
	if (Input *still = engine->findInput(id))
		engine->removeInput(still);
}

void MainWindow::renameCategory(int index)
{
	bool ok = false;
	QString name = QInputDialog::getText(this, tr("Rename category"), tr("Name:"), QLineEdit::Normal,
					     categoryNames[index], &ok);
	if (!ok)
		return;
	categoryNames[index] = name.trimmed().toUpper();
	categoryButtons[index + 1]->setText(categoryNames[index]);
}

QJsonObject MainWindow::uiState() const
{
	return QJsonObject{{"categories", QJsonArray::fromStringList(categoryNames)}, {"shortcuts", shortcuts->toJson()},
			   {"scripts", scripts->toJson()}};
}

void MainWindow::applyUiState(const QJsonObject &state)
{
	shortcuts->fromJson(state["shortcuts"].toArray()); // per preset (none in a new one)
	scripts->fromJson(state["scripts"].toArray());
	const QJsonArray names = state["categories"].toArray();
	for (int i = 0; i < int(categoryNames.size()) && i < names.size(); i++) {
		categoryNames[i] = names[i].toString();
		categoryButtons[size_t(i) + 1]->setText(categoryNames[i]);
	}
	applyFilter();
}
