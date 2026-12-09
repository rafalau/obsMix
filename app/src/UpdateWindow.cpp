#include "UpdateWindow.hpp"
#include "AppWindow.hpp"
#include "Updater.hpp"
#include "Widgets.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace {

const char *Style = R"(
UpdateWindow { background: #23262E; }
QLabel { color: #FFFFFF; background: transparent; }
QLabel#subtitle, QLabel#status { color: #9AA4AE; }
QLabel#title { font-size: 18px; font-weight: 600; }
QTextBrowser { background: #1B1F26; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 8px; }
QProgressBar { background: #1B1F26; border: 1px solid #4A5163; border-radius: 4px; color: #FFFFFF; text-align: center; height: 18px; }
QProgressBar::chunk { background: #2F81F7; border-radius: 3px; }
)";

} // namespace

void UpdateWindow::showWindow(QWidget *parent, Updater *updater, std::function<bool()> onAir, std::function<void()> closeApp,
			      bool checkNow)
{
	auto *w = parent->findChild<UpdateWindow *>();
	if (!w)
		w = new UpdateWindow(parent, updater);
	w->onAir = std::move(onAir);
	w->closeApp = std::move(closeApp);
	if (checkNow && updater->state() == Updater::State::Idle) {
		w->checking = true;
		updater->check(true);
	}
	w->refresh();
	AppWindow::show(w);
}

UpdateWindow::UpdateWindow(QWidget *parent, Updater *updater_) : QWidget(parent, Qt::Window), updater(updater_)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("obsMix Update"));
	setStyleSheet(QString::fromLatin1(Style));
	resize(720, 520);
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(16, 14, 16, 14);
	l->setSpacing(8);
	title = new QLabel(this);
	title->setObjectName("title");
	subtitle = new QLabel(this);
	subtitle->setObjectName("subtitle");
	notes = new QTextBrowser(this);
	notes->setOpenExternalLinks(true);
	bar = new QProgressBar(this);
	bar->setVisible(false);
	status = new QLabel(this);
	status->setObjectName("status");
	status->setWordWrap(true);
	l->addWidget(title);
	l->addWidget(subtitle);
	l->addWidget(notes, 1);
	l->addWidget(bar);
	l->addWidget(status);
	auto *buttons = new QHBoxLayout;
	buttons->addStretch(1);
	action = new QPushButton(this);
	action->setMinimumWidth(220);
	auto *later = new QPushButton(tr("Later"), this);
	later->setMinimumWidth(100);
	buttons->addWidget(action);
	buttons->addWidget(later);
	l->addLayout(buttons);
	connect(later, &QPushButton::clicked, this, &QWidget::close);
	connect(updater, &Updater::checked, this, [this] {
		checking = false;
		refresh();
	});
	connect(updater, &Updater::stateChanged, this, &UpdateWindow::refresh);
	connect(updater, &Updater::progress, this, [this](qint64 done, qint64 total) {
		bar->setVisible(true);
		bar->setMaximum(total > 0 ? int(total / 1024) : 0);
		bar->setValue(int(done / 1024));
		bar->setFormat(tr("%1 of %2 MB").arg(done / 1048576).arg(total / 1048576));
	});
	connect(action, &QPushButton::clicked, this, [this] {
		if (updater->state() == Updater::State::Ready) {
			if (onAir && onAir()) {
				status->setText(tr("Stop recording and streaming first: obsMix closes while it updates."));
				return;
			}
			if (!confirmDestructive(this, QStringLiteral("obsMix"),
						tr("obsMix closes, updates and opens again by itself (about a minute). Go on?"), tr("Install")))
				return;
			if (!updater->install()) {
				status->setText(updater->problem());
				return;
			}
			if (closeApp)
				closeApp();
			return;
		}
		if (updater->available())
			updater->download();
		else {
			checking = true;
			updater->check(true);
			refresh();
		}
	});
}

void UpdateWindow::refresh()
{
	const Updater::Release &r = updater->release();
	const bool available = updater->available();
	bar->setVisible(updater->state() == Updater::State::Downloading);
	action->setEnabled(!checking && updater->state() != Updater::State::Downloading);
	if (checking) {
		title->setText(tr("Looking for a new version..."));
		subtitle->setText(tr("This is obsMix %1.").arg(QStringLiteral(OBSMIX_VERSION)));
		notes->clear();
		status->clear();
		action->setText(tr("Check Again"));
		return;
	}
	if (!available) {
		title->setText(updater->lastCheckError().isEmpty() ? tr("obsMix is up to date") : tr("Could not check"));
		subtitle->setText(tr("This is obsMix %1.").arg(QStringLiteral(OBSMIX_VERSION)));
		notes->clear();
		status->setText(updater->lastCheckError());
		action->setText(tr("Check Again"));
		return;
	}
	title->setText(tr("obsMix %1 is ready").arg(r.version));
	subtitle->setText(tr("You have %1. What changed:").arg(QStringLiteral(OBSMIX_VERSION)));
	notes->setMarkdown(updater->changes());
	switch (updater->state()) {
	case Updater::State::Downloading:
		action->setText(tr("Downloading..."));
		status->clear();
		break;
	case Updater::State::Ready:
		action->setText(tr("Install now"));
		status->setText(tr("Downloaded. Install when you are not on air: obsMix closes and opens again with your "
				   "project."));
		break;
	case Updater::State::Failed:
		action->setText(tr("Download again"));
		status->setText(tr("The download failed: %1").arg(updater->problem()));
		break;
	default:
		action->setText(tr("Download"));
		status->setText(tr("The download goes on while you work; installing waits for you."));
		break;
	}
}
