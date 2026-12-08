// Streaming Settings (docs/04): Stream 1-3, each one switched on / off at the top of its tab. Off: its
// fields are greyed out and the Stream button leaves it alone. On: it starts with the Stream button.
//
//   [ ● YouTube ] [ Stream 2 · off ] [ ● Instagram ]
//   [  ON  ]  Stream 2 is on: it starts with the Stream button          (status / what is missing)
//   Destination:          Service [YouTube v]  Name [...]  URL [...]  Stream key [....] [Show]
//   Picture & quality:    Output [...]  Resolution [...]  Video [6000 kbps]  Audio [160 kbps]
#include "MainWindow.hpp"
#include "AppWindow.hpp"

#include "Engine.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <vector>
#include <memory>

namespace {

struct Service {
	const char *name;
	const char *url;  // empty: typed by hand
	const char *host; // how its URLs are recognised
};
// Fills the URL; the key always comes from the platform's live page.
const Service Services[] = {
	{"Custom", "", ""},
	{"YouTube", "rtmp://a.rtmp.youtube.com/live2", "youtube.com"},
	{"Facebook", "rtmps://live-api-s.facebook.com:443/rtmp/", "facebook.com"},
	{"Twitch", "rtmp://live.twitch.tv/app", "twitch.tv"},
};

const char *SwitchStyle = "QPushButton { min-width: 74px; min-height: 30px; border-radius: 15px; font-weight: 700;"
			  " background: #4A5163; color: #C8D0D8; border: none; }"
			  "QPushButton:checked { background: #2EA043; color: white; }";

// The service a URL belongs to (0: Custom).
int serviceOf(const QString &url)
{
	for (int i = 1; i < int(std::size(Services)); i++)
		if (url.contains(QLatin1String(Services[i].host), Qt::CaseInsensitive))
			return i;
	return 0;
}

} // namespace

void MainWindow::showStreamSettings(bool startAfter)
{
	if (QDialog *open = AppWindow::find(this, QStringLiteral("streamSettings"))) {
		if (startAfter) { // the Stream button, with this window already open
			open->setProperty("startAfter", true);
			open->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->setText(tr("Start"));
		}
		AppWindow::show(open);
		return;
	}
	auto *dialog = new QDialog(this);
	dialog->setObjectName(QStringLiteral("streamSettings"));
	dialog->setProperty("startAfter", startAfter);
	dialog->setWindowTitle(tr("Streaming Settings"));
	dialog->setMinimumWidth(640);
	auto *layout = new QVBoxLayout(dialog);
	layout->setSpacing(10);
	auto *tabs = new QTabWidget(dialog);
	layout->addWidget(tabs);

	struct Page {
		QPushButton *onOff;
		QLabel *status;
		QWidget *fields;
		QComboBox *service, *output, *size, *audio;
		QLineEdit *name, *server, *key;
		QSpinBox *video;
	};
	auto shared = std::make_shared<std::vector<Page>>(); // read again when the window closes
	std::vector<Page> &pages = *shared;
	const QList<QSize> sizes{{0, 0},    {1920, 1080}, {1600, 900}, {1280, 720},
				 {960, 540}, {854, 480},   {1080, 1920}, {720, 1280}}; // the last two stand up

	for (int c = 0; c < StreamSettings::Count; c++) {
		const StreamSettings current = engine->streamSettings(c);
		auto *page = new QWidget(tabs);
		auto *pl = new QVBoxLayout(page);
		pl->setContentsMargins(14, 14, 14, 14);
		pl->setSpacing(12);
		Page p;

		// On / off, the first thing on the page.
		auto *top = new QHBoxLayout;
		p.onOff = new QPushButton(page);
		p.onOff->setCheckable(true);
		p.onOff->setStyleSheet(SwitchStyle);
		p.onOff->setFocusPolicy(Qt::NoFocus);
		// Stream 1 as it was; 2 and 3 only on when they were set up (a new one starts off).
		p.onOff->setChecked(current.enabled && (c == 0 || current.configured()));
		p.status = new QLabel(page);
		p.status->setWordWrap(true);
		top->addWidget(p.onOff);
		top->addSpacing(10);
		top->addWidget(p.status, 1);
		pl->addLayout(top);

		p.fields = new QWidget(page);
		auto *fl = new QVBoxLayout(p.fields);
		fl->setContentsMargins(0, 0, 0, 0);
		fl->setSpacing(12);
		pl->addWidget(p.fields);

		// Where it goes.
		auto *dest = new QGroupBox(tr("Destination"), p.fields);
		auto *df = new QFormLayout(dest);
		p.service = new QComboBox(dest);
		for (const Service &s : Services)
			p.service->addItem(QString::fromLatin1(s.name), QString::fromLatin1(s.url));
		p.service->setCurrentIndex(serviceOf(current.server));
		df->addRow(tr("Service"), p.service);
		p.name = new QLineEdit(current.name, dest);
		p.name->setPlaceholderText(tr("Stream %1 (e.g. YouTube, Instagram)").arg(c + 1));
		df->addRow(tr("Name"), p.name);
		p.server = new QLineEdit(current.server.isEmpty() ? QStringLiteral("rtmp://") : current.server, dest);
		p.server->setMinimumWidth(420);
		df->addRow(tr("URL"), p.server);
		auto *keyRow = new QWidget(dest);
		auto *kl = new QHBoxLayout(keyRow);
		kl->setContentsMargins(0, 0, 0, 0);
		p.key = new QLineEdit(current.key, keyRow);
		p.key->setEchoMode(QLineEdit::Password);
		auto *show = new QPushButton(tr("Show"), keyRow);
		show->setCheckable(true);
		QLineEdit *key = p.key;
		connect(show, &QPushButton::toggled, key, [key](bool on) { key->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password); });
		kl->addWidget(p.key, 1);
		kl->addWidget(show);
		df->addRow(tr("Stream key"), keyRow);
		fl->addWidget(dest);

		// What it sends.
		auto *quality = new QGroupBox(tr("Picture && quality"), p.fields);
		auto *qf = new QFormLayout(quality);
		p.output = new QComboBox(quality);
		for (int o = 1; o <= NetOutputSettings::Count; o++)
			p.output->addItem(o == 1 ? tr("Output 1 (Program)") : tr("Output %1").arg(o), o);
		p.output->setCurrentIndex(std::max(0, p.output->findData(current.output)));
		qf->addRow(tr("Output"), p.output);
		p.size = new QComboBox(quality);
		for (const QSize &s : sizes)
			p.size->addItem(s.isEmpty()			  ? tr("Same as the output")
					: s.height() > s.width() ? tr("%1x%2 vertical (Instagram, sides cut)").arg(s.width()).arg(s.height())
								  : QStringLiteral("%1x%2").arg(s.width()).arg(s.height()),
					s);
		p.size->setCurrentIndex(std::max(0, p.size->findData(QSize(current.width, current.height))));
		qf->addRow(tr("Resolution"), p.size);
		p.video = new QSpinBox(quality);
		p.video->setRange(500, 50000);
		p.video->setSingleStep(500);
		p.video->setSuffix(tr(" kbps"));
		p.video->setValue(current.videoKbps);
		qf->addRow(tr("Video"), p.video);
		p.audio = new QComboBox(quality);
		for (int kbps : {96, 128, 160, 192, 256, 320})
			p.audio->addItem(tr("%1 kbps").arg(kbps), kbps);
		p.audio->setCurrentIndex(std::max(0, p.audio->findData(current.audioKbps)));
		qf->addRow(tr("Audio"), p.audio);
		fl->addWidget(quality);

		auto *note = new QLabel(tr("Uses the GPU encoder (NVENC) when there is one."), p.fields);
		note->setStyleSheet(QStringLiteral("color: #8A949E;"));
		fl->addWidget(note);
		pl->addStretch(1);
		tabs->addTab(page, QString());
		pages.push_back(p);

		// The service fills the URL; typing another URL makes it Custom.
		QComboBox *service = p.service;
		QLineEdit *server = p.server;
		connect(service, &QComboBox::activated, server, [service, server](int i) {
			if (i > 0)
				server->setText(service->itemData(i).toString());
		});
		connect(server, &QLineEdit::textEdited, service, [service](const QString &url) { service->setCurrentIndex(serviceOf(url)); });
	}

	// The switch, the fields, the status line and the tab's name follow what is set.
	auto refresh = [this, tabs, shared](int c) {
		const Page &p = (*shared)[size_t(c)];
		const bool on = p.onOff->isChecked();
		StreamSettings probe;
		probe.server = p.server->text().trimmed();
		probe.key = p.key->text().trimmed();
		const bool ready = probe.configured();
		p.onOff->setText(on ? tr("ON") : tr("OFF"));
		p.fields->setVisible(on); // off: only the switch and why
		const QString name = p.name->text().trimmed().isEmpty() ? tr("Stream %1").arg(c + 1) : p.name->text().trimmed();
		QString text, colour = QStringLiteral("#A3ABBA");
		if (engine->streaming(c)) {
			text = tr("Streaming now: changes apply the next time it starts.");
			colour = QStringLiteral("#FF5A5A");
		} else if (!on) {
			text = tr("Off: the Stream button leaves %1 alone. Switch it on to set it up and use it.").arg(name);
		} else if (!ready) {
			text = tr("On, but the URL (rtmp:// or rtmps://) and the stream key are needed.");
			colour = QStringLiteral("#F0A040");
		} else {
			text = tr("On: %1 starts with the Stream button.").arg(name);
			colour = QStringLiteral("#3CC864");
		}
		p.status->setText(text);
		p.status->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(colour));
		tabs->setTabText(c, on ? (ready ? QStringLiteral("● ") + name : QStringLiteral("● ") + name + tr(" (incomplete)"))
				       : name + tr("  · off"));
	};
	for (int c = 0; c < StreamSettings::Count; c++) {
		Page &p = pages[size_t(c)];
		auto again = [refresh, c] { refresh(c); };
		connect(p.onOff, &QPushButton::toggled, dialog, again);
		connect(p.name, &QLineEdit::textChanged, dialog, again);
		connect(p.server, &QLineEdit::textChanged, dialog, again);
		connect(p.key, &QLineEdit::textChanged, dialog, again);
		refresh(c);
	}

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
	if (startAfter)
		buttons->button(QDialogButtonBox::Ok)->setText(tr("Start"));
	connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
	layout->addWidget(buttons);
	AppWindow::showDialog(dialog, [this, dialog, shared](bool accepted) {
		if (!accepted)
			return;
		bool any = false;
		for (int c = 0; c < StreamSettings::Count; c++) {
			const Page &p = (*shared)[size_t(c)];
			StreamSettings updated;
			updated.enabled = p.onOff->isChecked();
			updated.name = p.name->text().trimmed();
			updated.server = p.server->text().trimmed();
			if (updated.server == QLatin1String("rtmp://"))
				updated.server.clear();
			updated.key = p.key->text().trimmed();
			updated.output = p.output->currentData().toInt();
			const QSize size = p.size->currentData().toSize();
			updated.width = size.width();
			updated.height = size.height();
			updated.videoKbps = p.video->value();
			updated.audioKbps = p.audio->currentData().toInt();
			engine->setStreamSettings(c, updated);
			any = any || (updated.enabled && updated.configured());
		}
		if (any && dialog->property("startAfter").toBool() && !engine->streaming())
			startStream();
	});
}

// Stream Log (arrow next to Stream): what each stream did, with the time and why it stopped. Kept
// open beside the work; it follows new events.
void MainWindow::showStreamLog()
{
	if (auto *open = findChild<QDialog *>(QStringLiteral("streamLog"))) {
		AppWindow::show(open);
		return;
	}
	auto *window = new QDialog(this);
	window->setObjectName(QStringLiteral("streamLog"));
	window->setAttribute(Qt::WA_DeleteOnClose);
	window->setWindowTitle(tr("Stream Log"));
	window->resize(640, 360);
	auto *l = new QVBoxLayout(window);
	auto *text = new QPlainTextEdit(window);
	text->setReadOnly(true);
	text->setStyleSheet(QStringLiteral("font-family: Consolas, monospace;"));
	l->addWidget(text);
	auto fill = [this, text] {
		text->setPlainText(engine->streamLog().isEmpty() ? tr("Nothing yet: starts, drops, reconnections and errors show here.")
								 : engine->streamLog().join(QLatin1Char('\n')));
		text->moveCursor(QTextCursor::End);
	};
	fill();
	connect(engine, &Engine::streamEvent, text, fill);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, window);
	connect(buttons, &QDialogButtonBox::rejected, window, &QDialog::close);
	l->addWidget(buttons);
	AppWindow::show(window);
}
