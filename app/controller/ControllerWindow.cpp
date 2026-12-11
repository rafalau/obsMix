#include "ControllerWindow.hpp"

#include "Canvas.hpp"
#include "Connection.hpp"
#include "DeckServer.hpp"
#include "Icons.hpp"
#include "Controls.hpp"
#include "ExamplePage.hpp"
#include "NetFinder.hpp"
#include "PageDialog.hpp"
#include "Version.hpp"
#include "Widgets.hpp"

#include <QCloseEvent>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QScreen>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkInterface>
#include <QSignalBlocker>
#include <QHostAddress>
#include <QScrollBar>
#include <QFont>
#include <QMenu>
#include <QMutex>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QPushButton *barButton(const QString &text, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setObjectName(QStringLiteral("barButton"));
	b->setFocusPolicy(Qt::NoFocus);
	b->setMinimumWidth(70);
	return b;
}

// Saved off the UI thread, one at a time, through a temporary file (never half written).
void writeFile(const QString &path, const QByteArray &data)
{
	QThreadPool::globalInstance()->start([path, data] {
		static QMutex lock;
		QMutexLocker locker(&lock);
		QDir().mkpath(QFileInfo(path).absolutePath());
		QSaveFile f(path);
		if (f.open(QIODevice::WriteOnly)) {
			f.write(data);
			f.commit();
		}
	});
}

} // namespace

QString ControllerWindow::defaultPath()
{
	return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/last.obsmixctl");
}

ControllerWindow::ControllerWindow(QWidget *parent) : QMainWindow(parent)
{
	connection = new Connection(this);
	QSettings s;
	connection->setAddress(s.value(QStringLiteral("host"), QStringLiteral("127.0.0.1")).toString(),
			       s.value(QStringLiteral("port"), 8088).toInt());
	connection->setShowHidden(s.value(QStringLiteral("showHidden")).toBool());

	auto *central = new QWidget(this);
	auto *v = new QVBoxLayout(central);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(0);

	// Top bar, as in obsMix.
	auto *bar = new QWidget(central);
	bar->setObjectName(QStringLiteral("bar"));
	auto *bl = new QHBoxLayout(bar);
	bl->setContentsMargins(6, 4, 6, 4);
	bl->setSpacing(6);
	auto *brand = new QLabel(QStringLiteral("<span style='color:#8B6CFF'>obs</span><span style='color:#FFFFFF'>Mix</span>"
						"<span style='color:#A3ABBA; font-weight:600'> Controller</span>"),
				 bar);
	brand->setStyleSheet(QStringLiteral("background: transparent; padding: 0 6px 0 10px; font-size: 13pt; font-weight: 800;"));
	bl->addWidget(brand);
	auto *pageLabel = new QLabel(tr("PAGE"), bar);
	pageLabel->setStyleSheet(QStringLiteral("background: transparent; padding: 0 4px 0 10px; color: #7A8292; font-size: 8pt; font-weight: 700;"));
	bl->addWidget(pageLabel);
	auto *newButton = barButton(tr("New"), bar);
	auto *openButton = barButton(tr("Open"), bar);
	auto *saveButton = barButton(tr("Save"), bar);
	auto *saveAsButton = barButton(tr("Save As"), bar);
	for (QPushButton *b : {newButton, openButton, saveButton, saveAsButton})
		bl->addWidget(b);
	bl->addStretch();
	linkButton = barButton(QString(), bar);
	linkButton->setMinimumWidth(110);
	bl->addWidget(linkButton);
	addButton = barButton(tr("Add Widget"), bar);
	addButton->setIcon(Icons::icon(Icons::Glyph::Plus));
	bl->addWidget(addButton);
	editButton = barButton(tr("Edit"), bar);
	editButton->setCheckable(true);
	bl->addWidget(editButton);
	v->addWidget(bar);

	canvas = new Canvas(connection, central);
	deck = new DeckServer(canvas, this);
	auto *scroll = new QScrollArea(central);
	scroll->setWidget(canvas);
	scroll->setWidgetResizable(true);
	v->addWidget(scroll, 1);

	status = new QLabel(central);
	status->setObjectName(QStringLiteral("status"));
	status->setFixedHeight(24);
	v->addWidget(status);
	setCentralWidget(central);

	auto *addMenu = new QMenu(this);
	for (ControlWidget::Kind kind : ControlWidget::kinds())
		addMenu->addAction(ControlWidget::kindName(kind), this, [this, kind] {
			setEditing(true);
			canvas->add(kind);
		});
	connect(addButton, &QPushButton::clicked, this, [this, addMenu] { addMenu->exec(addButton->mapToGlobal(QPoint(0, addButton->height()))); });
	connect(editButton, &QPushButton::toggled, this, &ControllerWindow::setEditing);
	auto *newMenu = new QMenu(this);
	newMenu->addAction(tr("Empty page"), this, [this] { newPage(false); });
	newMenu->addAction(tr("Example: switcher panel"), this, [this] { newPage(true); });
	connect(newButton, &QPushButton::clicked, this, [this, newButton, newMenu] { newMenu->exec(newButton->mapToGlobal(QPoint(0, newButton->height()))); });
	connect(openButton, &QPushButton::clicked, this, &ControllerWindow::openDialog);
	connect(saveButton, &QPushButton::clicked, this, [this] {
		if (pagePath == defaultPath())
			saveAs();
		else
			savePage(pagePath);
	});
	connect(saveAsButton, &QPushButton::clicked, this, &ControllerWindow::saveAs);
	connect(linkButton, &QPushButton::clicked, this, &ControllerWindow::showConnection);
	connect(connection, &Connection::connectedChanged, this, &ControllerWindow::updateConnection);
	connect(NetFinder::instance(), &NetFinder::feedsChanged, this, &ControllerWindow::updateConnection); // its name, once heard

	saveTimer = new QTimer(this);
	saveTimer->setSingleShot(true);
	saveTimer->setInterval(500);
	connect(saveTimer, &QTimer::timeout, this, [this] { savePage(pagePath); });
	connect(canvas, &Canvas::changed, this, &ControllerWindow::scheduleSave);

	pagePath = s.value(QStringLiteral("page"), defaultPath()).toString();
	if (!openPage(pagePath))
		pagePath = defaultPath();
	setEditing(false);
	updateConnection();
	updateTitle();
	resize(1280, 800);
}

void ControllerWindow::setEditing(bool on)
{
	if (editButton->isChecked() != on)
		editButton->setChecked(on);
	editButton->setIcon(Icons::icon(on ? Icons::Glyph::Unlock : Icons::Glyph::Lock));
	editButton->setText(on ? tr("Editing") : tr("Edit"));
	canvas->setEditing(on);
	updateConnection();
}

void ControllerWindow::updateConnection()
{
	const bool on = connection->connected();
	// Which obsMix: its name when it announces itself, else its address.
	const QString name = NetFinder::instance()->nameOf(connection->host());
	const QString who = connection->host() == QLatin1String("127.0.0.1") || connection->host() == QLatin1String("localhost")
				    ? tr("this computer")
				    : name.isEmpty() ? connection->host() : name;
	linkButton->setText(on ? tr("CONNECTED  ·  %1").arg(who) : tr("OFFLINE  ·  %1").arg(who));
	linkButton->setStyleSheet(on ? QStringLiteral("QPushButton#barButton { color: #4ADE80; }") : QStringLiteral("QPushButton#barButton { color: #F87171; }"));
	const QString where = QStringLiteral("%1:%2").arg(connection->host()).arg(connection->port());
	QString text = on ? tr("obsMix at %1").arg(where) : tr("No obsMix at %1 (is it open? Settings > Web Controller / API)").arg(where);
	text += deck->listening() ? tr("   ·   Stream Deck: port %1").arg(deck->port())
				  : tr("   ·   Stream Deck off (another Controller is open)");
	if (canvas->editing())
		text += tr("   ·   Editing: drag to move, the corner to resize, double click for properties, right click for more");
	status->setText(text);
}

void ControllerWindow::updateTitle()
{
	const QString name = pagePath == defaultPath() ? tr("Untitled") : QFileInfo(pagePath).completeBaseName();
	setWindowTitle(QStringLiteral("obsMix Controller %1 - %2").arg(QStringLiteral(OBSMIX_VERSION), name));
	deck->setPageName(name);
}

void ControllerWindow::scheduleSave()
{
	saveTimer->start();
}

bool ControllerWindow::savePage(const QString &path)
{
	saveTimer->stop();
	const QJsonObject o{{QStringLiteral("app"), QStringLiteral("obsMix Controller")},
			    {QStringLiteral("version"), 1},
			    {QStringLiteral("widgets"), canvas->save()}};
	writeFile(path, QJsonDocument(o).toJson());
	pagePath = path;
	QSettings().setValue(QStringLiteral("page"), path);
	updateTitle();
	return true;
}

bool ControllerWindow::openPage(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return false;
	const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
	if (!o.contains(QStringLiteral("widgets")))
		return false;
	canvas->load(o.value(QStringLiteral("widgets")).toArray());
	pagePath = path;
	QSettings().setValue(QStringLiteral("page"), path);
	updateTitle();
	return true;
}

void ControllerWindow::newPage(bool example)
{
	// An untitled page has no file of its own (it is the default one the new page goes to): it is kept under a
	// name with the date, never written over.
	const bool untitled = pagePath == defaultPath() && !canvas->isEmpty();
	const QString keep = QFileInfo(defaultPath()).absolutePath() +
			     QStringLiteral("/Untitled %1.obsmixctl").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")));
	if (!confirmDestructive(this, tr("New page"), example ? tr("Start a page from the switcher example?") : tr("Start an empty page?"),
				tr("New Page"),
				untitled ? tr("The current page is kept as \"%1\" (Open finds it).").arg(QFileInfo(keep).fileName())
					 : tr("The current page stays saved in its file.")))
		return;
	savePage(untitled ? keep : pagePath);
	canvas->clear();
	if (example) {
		// The screens take obsMix's NDI Outputs: they carry its computer's name.
		const QString host = connection->host();
		const bool here = host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost");
		const QString name = here ? QSysInfo::machineHostName().toUpper() : NetFinder::instance()->nameOf(host);
		canvas->load(ExamplePage::switcher(name.isEmpty() ? host : name));
	}
	pagePath = defaultPath();
	savePage(pagePath);
	setEditing(!example);
}

void ControllerWindow::openDialog()
{
	const QString path = QFileDialog::getOpenFileName(this, tr("Open page"), QFileInfo(pagePath).absolutePath(),
							  tr("obsMix Controller pages (*.obsmixctl)"));
	if (path.isEmpty())
		return;
	savePage(pagePath);
	if (!openPage(path))
		showMessage(this, tr("Open page"), tr("This file is not an obsMix Controller page."));
}

void ControllerWindow::saveAs()
{
	QString path = QFileDialog::getSaveFileName(this, tr("Save page as"),
						    pagePath == defaultPath() ? QDir::homePath() : pagePath,
						    tr("obsMix Controller pages (*.obsmixctl)"));
	if (path.isEmpty())
		return;
	if (!path.endsWith(QLatin1String(".obsmixctl"), Qt::CaseInsensitive))
		path += QStringLiteral(".obsmixctl");
	savePage(path);
}

void ControllerWindow::showConnection()
{
	PageDialog dialog(this);
	dialog.setWindowTitle(tr("Connection"));
	auto *page = new FormPage(&dialog);
	auto *host = new QLineEdit(connection->host(), page);
	host->setPlaceholderText(tr("IP of the computer running obsMix"));
	auto *port = new QSpinBox(page);
	port->setRange(1, 65535);
	port->setValue(connection->port());

	// obsMix computers heard on the network (obsMix Link's announcement: local network and ZeroTier),
	// then the addresses used before. A click fills the address, a double click connects.
	auto *found = new QListWidget(page);
	found->setMinimumHeight(320);
	found->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	const QStringList recent = QSettings().value(QStringLiteral("recentHosts")).toStringList();
	// By network: this computer, then every network it is on (local, ZeroTier, VPN) with the obsMix found in it,
	// then the ones heard elsewhere and the addresses used before.
	auto fill = [found, recent, host, port] {
		QSignalBlocker block(found);
		const int scroll = found->verticalScrollBar()->value();
		found->clear();
		NetFinder *finder = NetFinder::instance();
		const bool searching = finder->searchingNetworks();
		QStringList listed;
		const auto header = [&](const QString &text) {
			auto *item = new QListWidgetItem(text, found);
			item->setFlags(Qt::NoItemFlags);
			QFont f = found->font();
			f.setBold(true);
			f.setPointSizeF(f.pointSizeF() * 0.85);
			item->setFont(f);
			item->setForeground(QColor(0x8B, 0x6C, 0xFF));
			item->setSizeHint(QSize(0, 34));
		};
		const auto note = [&](const QString &text) {
			auto *item = new QListWidgetItem(QStringLiteral("      ") + text, found);
			item->setFlags(Qt::NoItemFlags);
			item->setForeground(QColor(0x7A, 0x82, 0x92));
		};
		const auto add = [&](const QString &label, const QString &address, int apiPort, bool live) {
			auto *item = new QListWidgetItem(QStringLiteral("      ") + label, found);
			item->setData(Qt::UserRole, address);
			item->setData(Qt::UserRole + 1, apiPort);
			item->setForeground(live ? QColor(0xFF, 0xFF, 0xFF) : QColor(0xA3, 0xAB, 0xBA));
			if (address == host->text().trimmed() && apiPort == port->value())
				found->setCurrentItem(item);
			listed << QStringLiteral("%1:%2").arg(address).arg(apiPort);
		};
		const QVector<NetFinder::ObsMix> all = finder->obsMixes();
		QVector<bool> shown(all.size(), false);

		header(tr("THIS COMPUTER"));
		bool here = false;
		for (int i = 0; i < all.size(); i++)
			if (all[i].host == QLatin1String("127.0.0.1")) {
				add(QStringLiteral("%1   127.0.0.1").arg(all[i].name), all[i].host, all[i].apiPort, true);
				shown[i] = here = true;
			}
		if (!here)
			note(tr("obsMix is not open on this computer"));

		for (const NetFinder::Network &n : finder->networks()) {
			header(QStringLiteral("%1   ·   %2   ·   %3")
				       .arg(n.zeroTier ? tr("ZEROTIER") : tr("NETWORK"), n.name, tr("this computer is %1").arg(n.address)));
			bool any = false;
			for (int i = 0; i < all.size(); i++)
				if (!shown[i] && NetFinder::inRange(all[i].host, n.range)) {
					add(QStringLiteral("%1   %2").arg(all[i].name, all[i].host), all[i].host, all[i].apiPort, true);
					shown[i] = any = true;
				}
			if (!any)
				note(searching ? tr("Searching %1...").arg(n.range) : tr("No obsMix in %1").arg(n.range));
		}

		bool other = false;
		for (int i = 0; i < all.size(); i++)
			if (!shown[i]) {
				if (!other)
					header(tr("ELSEWHERE"));
				other = true;
				add(QStringLiteral("%1   %2").arg(all[i].name, all[i].host), all[i].host, all[i].apiPort, true);
			}

		bool before = false;
		for (const QString &r : recent) {
			const int colon = r.lastIndexOf(QLatin1Char(':'));
			const QString address = colon > 0 ? r.left(colon) : r;
			const int apiPort = colon > 0 ? r.mid(colon + 1).toInt() : 8088;
			if (listed.contains(QStringLiteral("%1:%2").arg(address).arg(apiPort)))
				continue;
			if (!before)
				header(tr("USED BEFORE"));
			before = true;
			add(r, address, apiPort, false);
		}
		found->verticalScrollBar()->setValue(scroll);
	};
	fill();
	connect(NetFinder::instance(), &NetFinder::feedsChanged, found, fill);
	auto *again = new QPushButton(tr("Search again"), page);
	auto *searchState = new QLabel(page);
	searchState->setStyleSheet(QStringLiteral("color: #A3ABBA;"));
	auto showState = [again, searchState] {
		const bool busy = NetFinder::instance()->searchingNetworks();
		again->setEnabled(!busy);
		searchState->setText(busy ? tr("Searching every network of this computer...") : tr("Search done"));
	};
	connect(NetFinder::instance(), &NetFinder::feedsChanged, searchState, showState);
	connect(again, &QPushButton::clicked, page, [port] { NetFinder::instance()->searchNetworks(port->value()); });
	NetFinder::instance()->searchNetworks(connection->port());
	showState();
	connect(found, &QListWidget::currentItemChanged, host, [host, port](QListWidgetItem *item) {
		if (!item || item->data(Qt::UserRole).toString().isEmpty())
			return;
		host->setText(item->data(Qt::UserRole).toString());
		port->setValue(item->data(Qt::UserRole + 1).toInt());
	});
	connect(found, &QListWidget::itemDoubleClicked, &dialog, [&dialog](QListWidgetItem *item) {
		if (!item->data(Qt::UserRole).toString().isEmpty())
			dialog.accept();
	});
	page->addWide(pageIntro(tr("The obsMix this Controller works with: on this computer, on the local network or on a ZeroTier network."), page));
	auto *foundTitle = new QLabel(tr("<b>obsMix on the network</b>"), page);
	page->addWide(foundTitle);
	page->addWide(found);
	auto *searchRow = new QWidget(page);
	searchRow->setObjectName(QStringLiteral("searchRow"));
	searchRow->setStyleSheet(QStringLiteral("QWidget#searchRow { background: transparent; }"));
	auto *searchLayout = new QHBoxLayout(searchRow);
	searchLayout->setContentsMargins(0, 0, 0, 0);
	searchLayout->addWidget(again);
	searchLayout->addSpacing(12);
	searchLayout->addWidget(searchState, 1);
	page->addWide(searchRow);
	page->addWide(pageIntro(tr("Every network this computer is on is searched (local network, ZeroTier, VPN): each open obsMix shows under "
			 "its network by itself. Click one to fill the address, double click to connect. Big networks are searched "
			 "in this computer's part (/24); an obsMix outside it can be typed below."), page));
	page->addSpacing();
	page->addRow(tr("obsMix address:"), host, true);
	page->addRow(tr("Port:"), port);
	auto *hidden = new QCheckBox(tr("Show obsMix's Hidden Inputs in the input lists"), page);
	hidden->setChecked(connection->showHidden());
	page->addField(hidden);
	page->addNote(tr("127.0.0.1 is this computer. The port is in obsMix's Settings > Web Controller / API (8088); on the "
			 "other computer, Windows' firewall must let obsMix in (the obsMix installer does it)."));
	auto *scroll = new QScrollArea(&dialog);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setWidget(page);
	dialog.addPage(tr("obsMix"), scroll);
	dialog.footerLayout()->addStretch(1);
	QPushButton *ok = dialog.addFooterButton(tr("Connect"));
	QPushButton *cancel = dialog.addFooterButton(tr("Cancel"));
	ok->setDefault(true);
	connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
	const QRect area = (screen() ? screen() : QGuiApplication::primaryScreen())->availableGeometry();
	dialog.resize(QSize(900, 680).boundedTo(area.size() * 0.92));
	if (dialog.exec() != QDialog::Accepted || host->text().trimmed().isEmpty())
		return;
	connection->setAddress(host->text().trimmed(), port->value());
	QSettings s;
	s.setValue(QStringLiteral("host"), connection->host());
	s.setValue(QStringLiteral("port"), connection->port());
	connection->setShowHidden(hidden->isChecked());
	s.setValue(QStringLiteral("showHidden"), hidden->isChecked());
	QStringList used = s.value(QStringLiteral("recentHosts")).toStringList();
	const QString now = QStringLiteral("%1:%2").arg(connection->host()).arg(connection->port());
	used.removeAll(now);
	used.prepend(now);
	s.setValue(QStringLiteral("recentHosts"), QStringList(used.mid(0, 8)));
	updateConnection();
}

void ControllerWindow::keyPressEvent(QKeyEvent *event)
{
	if (canvas->editing() && canvas->selectedWidget()) {
		if (event->key() == Qt::Key_Delete) {
			canvas->remove(canvas->selectedWidget());
			return;
		}
		if (event->key() == Qt::Key_D && event->modifiers() & Qt::ControlModifier) {
			canvas->duplicate(canvas->selectedWidget());
			return;
		}
	}
	QMainWindow::keyPressEvent(event);
}

void ControllerWindow::placeWindow()
{
	const QByteArray saved = QSettings().value(QStringLiteral("window")).toByteArray();
	if (!saved.isEmpty() && restoreGeometry(saved)) {
		// Kept only if most of the title bar is on a monitor there now (one may have been unplugged).
		const QRect bar(frameGeometry().topLeft(), QSize(frameGeometry().width(), 40));
		for (const QScreen *screen : QGuiApplication::screens()) {
			const QRect seen = screen->availableGeometry().intersected(bar);
			if (seen.width() >= std::min(200, bar.width()) && seen.height() >= 20)
				return;
		}
	}
	showNormal();
	const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
	const QSize size = QSize(1280, 800).boundedTo(area.size() * 0.9);
	resize(size);
	move(area.center() - QPoint(size.width() / 2, size.height() / 2));
}

void ControllerWindow::closeEvent(QCloseEvent *event)
{
	QSettings().setValue(QStringLiteral("window"), saveGeometry());
	QMainWindow::closeEvent(event);
}
