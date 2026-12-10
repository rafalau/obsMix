#include "ControllerWindow.hpp"

#include "Canvas.hpp"
#include "Connection.hpp"
#include "DeckServer.hpp"
#include "Icons.hpp"
#include "PageDialog.hpp"
#include "Version.hpp"
#include "Widgets.hpp"

#include <QCloseEvent>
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
#include <QMenu>
#include <QMutex>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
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
	connect(newButton, &QPushButton::clicked, this, &ControllerWindow::newPage);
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
	linkButton->setText(on ? tr("CONNECTED") : tr("OFFLINE"));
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

void ControllerWindow::newPage()
{
	if (!confirmDestructive(this, tr("New page"), tr("Start an empty page?"), tr("New Page"),
				tr("The current page stays saved in its file.")))
		return;
	savePage(pagePath);
	canvas->clear();
	pagePath = defaultPath();
	savePage(pagePath);
	setEditing(true);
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
	auto *port = new QSpinBox(page);
	port->setRange(1, 65535);
	port->setValue(connection->port());
	page->addRow(tr("obsMix address:"), host, true);
	page->addRow(tr("Port:"), port);
	page->addNote(tr("127.0.0.1 when obsMix runs on this computer; its IP when it runs on another one. "
			 "The port is in obsMix's Settings > Web Controller / API (8088)."));
	dialog.addPage(tr("obsMix"), page);
	dialog.footerLayout()->addStretch(1);
	QPushButton *ok = dialog.addFooterButton(tr("OK"));
	QPushButton *cancel = dialog.addFooterButton(tr("Cancel"));
	connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
	dialog.resize(720, 360);
	if (dialog.exec() != QDialog::Accepted)
		return;
	connection->setAddress(host->text(), port->value());
	QSettings s;
	s.setValue(QStringLiteral("host"), connection->host());
	s.setValue(QStringLiteral("port"), connection->port());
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
