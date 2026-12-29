// Add Input > SRT PTZ Camera (docs/49): the PTZ cameras of this network and those of the PTZ bridges of other obsMix
// (ZeroTier), found by themselves. The picture comes by SRT or RTSP, and the PTZ control is set at once on the same
// address (the bridge's VISCA ports for a bridged camera; PtzManager::autoConnect).
#include "AddInputDialog.hpp"

#include "Engine.hpp"
#include "Link.hpp"
#include "PtzBridgeRelay.hpp"
#include "PtzBridgeScan.hpp"
#include "PtzManager.hpp"

#include <QComboBox>
#include <QDesktopServices>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>

#include <atomic>
#include <memory>

namespace {

constexpr int LocalLatencyMs = 200;
constexpr int LocalSrtPort = 4578; // the usual one on PTZ cameras (the bridge starts with it too)

struct Found {
	QString name, host, where; // `where`: "this network" or the bridge's obsMix
	int bridgeCamera = 0;      // its number on that bridge; 0 = on this network
	bool visca = true, srt = true, password = false, online = true;
};

enum Role { FoundRole = Qt::UserRole };

} // namespace

Q_DECLARE_METATYPE(Found)

QWidget *AddInputDialog::ptzPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(8, 8, 8, 10);
	l->setSpacing(8);

	auto *info = new QLabel(tr("PTZ cameras on this network and on the ptzBridge of other obsMix (ZeroTier). Choose one: "
				   "its picture comes by SRT or RTSP and the PTZ control is set by itself."),
				w);
	info->setWordWrap(true);
	l->addWidget(info);
	auto *searchRow = new QHBoxLayout;
	auto *search = new QPushButton(tr("Search"), w);
	auto *status = new QLabel(w);
	status->setWordWrap(true);
	searchRow->addWidget(search);
	searchRow->addWidget(status, 1);
	l->addLayout(searchRow);
	auto *cameras = new QListWidget(w);
	cameras->setMinimumHeight(150);
	l->addWidget(cameras, 1);

	auto *form = new QFormLayout;
	auto *video = new QComboBox(w);
	video->addItem(tr("SRT"), QStringLiteral("srt"));
	video->addItem(tr("RTSP"), QStringLiteral("rtsp"));
	form->addRow(tr("Picture by"), video);
	auto *host = new QLineEdit(w);
	host->setPlaceholderText(QStringLiteral("192.168.1.50"));
	// The camera's own web page: where its SRT is turned on (the bridge's port for a bridged camera).
	auto *web = new QPushButton(tr("Web Controller"), w);
	auto webCamera = std::make_shared<int>(0); // the chosen camera's number on its bridge
	auto *hostRow = new QHBoxLayout;
	hostRow->addWidget(host, 1);
	hostRow->addWidget(web);
	form->addRow(tr("Address"), hostRow);
	connect(web, &QPushButton::clicked, w, [host, webCamera] {
		const QUrl page = PtzManager::webPage(host->text().trimmed(), *webCamera);
		if (page.isValid())
			QDesktopServices::openUrl(page);
	});
	connect(host, &QLineEdit::textEdited, w, [webCamera] { *webCamera = 0; }); // typed: the camera itself
	auto *srtPort = new QSpinBox(w);
	srtPort->setRange(1, 65535);
	srtPort->setValue(LocalSrtPort);
	auto *latency = new QSpinBox(w);
	latency->setRange(20, 8000);
	latency->setSuffix(QStringLiteral(" ms"));
	latency->setValue(LocalLatencyMs);
	auto *srtRow = new QHBoxLayout;
	srtRow->addWidget(srtPort);
	srtRow->addWidget(new QLabel(tr("Latency"), w));
	srtRow->addWidget(latency);
	srtRow->addStretch(1);
	form->addRow(tr("SRT port"), srtRow);
	// A typed address on a ZeroTier network: the latency that holds there.
	connect(host, &QLineEdit::editingFinished, w, [host, latency] {
		if (PtzBridgeScan::onZeroTier(host->text()))
			latency->setValue(PtzBridgeScan::ZeroTierLatencyMs);
	});

	auto *passphrase = new QLineEdit(w);
	passphrase->setEchoMode(QLineEdit::Password);
	passphrase->setPlaceholderText(tr("(none)"));
	form->addRow(tr("Passphrase"), passphrase);
	auto *rtspPort = new QSpinBox(w);
	rtspPort->setRange(1, 65535);
	rtspPort->setValue(554);
	auto *path = new QComboBox(w);
	path->setEditable(true);
	path->addItems({QStringLiteral("/1"), QStringLiteral("/2"), QStringLiteral("/stream1"), QStringLiteral("/stream2")});
	auto *rtspRow = new QHBoxLayout;
	rtspRow->addWidget(rtspPort);
	rtspRow->addWidget(new QLabel(tr("Stream"), w));
	rtspRow->addWidget(path, 1);
	form->addRow(tr("RTSP port"), rtspRow);
	auto *name = new QLineEdit(w);
	name->setPlaceholderText(tr("(the camera's name)"));
	form->addRow(tr("Name"), name);
	auto *note = new QLabel(tr("SRT: the camera's SRT must be on, as Listener (in the camera's web page)."), w);
	note->setWordWrap(true);
	form->addRow(QString(), note);
	l->addLayout(form);

	auto showVideo = [=] {
		const bool srt = video->currentData().toString() == QLatin1String("srt");
		form->setRowVisible(srtRow, srt);
		form->setRowVisible(passphrase, srt);
		form->setRowVisible(rtspRow, !srt);
		note->setVisible(srt);
	};
	showVideo();
	connect(video, &QComboBox::currentIndexChanged, w, showVideo);

	// The list: this network's cameras (searched here) and the bridges' (heard in the obsMix announcements).
	auto local = std::make_shared<QVector<Found>>();
	auto refill = [cameras, local] {
		const QString chosen = cameras->currentItem() ? cameras->currentItem()->text() : QString();
		QVector<Found> all = *local;
		if (LinkManager *link = LinkManager::instance()) {
			for (const LinkManager::Peer &peer : link->peers()) {
				const QString at = peer.ptz["at"].toString();
				for (const QJsonValue &v : peer.ptz["cameras"].toArray()) {
					Found f;
					f.bridgeCamera = v["n"].toInt();
					f.name = v["name"].toString();
					f.host = at;
					f.where = peer.name;
					f.srt = v["srt"].toBool();
					f.password = v["pass"].toBool();
					f.online = v["on"].toBool();
					if (f.bridgeCamera > 0 && !at.isEmpty())
						all.push_back(f);
				}
			}
		}
		cameras->clear();
		for (const Found &f : std::as_const(all)) {
			QString text = f.bridgeCamera ? tr("%1  —  ptzBridge of %2 (ZeroTier)").arg(f.name, f.where)
						      : tr("%1  —  %2, this network").arg(f.name, f.host);
			if (!f.online)
				text += tr("  ·  not answering");
			else if (!f.visca)
				text += tr("  ·  no PTZ control found");
			auto *item = new QListWidgetItem(text, cameras);
			item->setData(FoundRole, QVariant::fromValue(f));
			if (text == chosen)
				cameras->setCurrentItem(item);
		}
	};
	if (LinkManager *link = LinkManager::instance())
		connect(link, &LinkManager::peersChanged, w, refill);

	auto cancel = std::make_shared<std::atomic_bool>(false);
	connect(w, &QObject::destroyed, [cancel] { *cancel = true; });
	auto running = std::make_shared<bool>(false);
	auto runSearch = [=] {
		if (*running)
			return;
		*running = true;
		search->setEnabled(false);
		status->setText(tr("Looking for PTZ cameras on this network..."));
		auto result = std::make_shared<QVector<PtzBridge::Found>>();
		QThread *scan = QThread::create([result, cancel] {
			*result = PtzBridgeScan::run(PtzBridgeScan::localNetworks(), {}, *cancel);
		});
		connect(scan, &QThread::finished, scan, &QObject::deleteLater);
		connect(scan, &QThread::finished, w, [=] {
			*running = false;
			search->setEnabled(true);
			local->clear();
			for (const PtzBridge::Found &c : std::as_const(*result)) {
				Found f;
				f.host = c.address;
				f.name = c.name.isEmpty() ? c.address : c.name;
				f.visca = c.visca;
				local->push_back(f);
			}
			refill();
			const int bridged = cameras->count() - int(local->size());
			status->setText(cameras->count() ? tr("%1 on this network, %2 on ptzBridges: choose one.")
								   .arg(local->size())
								   .arg(bridged)
							 : tr("No PTZ camera found. Type its address, or turn on Settings > ptzBridge on "
							      "the obsMix at the cameras' network (same ZeroTier network)."));
		});
		scan->start(QThread::LowPriority);
	};
	connect(search, &QPushButton::clicked, w, runSearch);
	onShow[PtzCamera] = [=] {
		refill();
		if (local->isEmpty())
			runSearch();
	};

	connect(cameras, &QListWidget::currentItemChanged, w, [=](QListWidgetItem *item) {
		if (!item)
			return;
		const Found f = item->data(FoundRole).value<Found>();
		host->setText(f.host);
		*webCamera = f.bridgeCamera;
		name->setPlaceholderText(f.name);
		passphrase->clear();
		if (f.bridgeCamera) {
			srtPort->setValue(PtzBridgeRelay::portOf(f.bridgeCamera, "srt"));
			rtspPort->setValue(PtzBridgeRelay::portOf(f.bridgeCamera, "rtsp"));
			latency->setValue(PtzBridgeScan::ZeroTierLatencyMs);
			passphrase->setPlaceholderText(f.password ? tr("this camera's SRT has a passphrase: type it") : tr("(none)"));
			if (!f.srt)
				video->setCurrentIndex(video->findData(QStringLiteral("rtsp")));
		} else {
			srtPort->setValue(LocalSrtPort);
			rtspPort->setValue(554);
			latency->setValue(PtzBridgeScan::onZeroTier(f.host) ? PtzBridgeScan::ZeroTierLatencyMs : LocalLatencyMs);
			passphrase->setPlaceholderText(tr("(none)"));
		}
	});
	connect(cameras, &QListWidget::itemDoubleClicked, this, [this] { accept(); });

	makers[PtzCamera] = [=](QString *problem) -> Input * {
		const QString address = host->text().trimmed();
		if (address.isEmpty()) {
			*problem = tr("Choose a camera, or type its address.");
			return nullptr;
		}
		const QString title = name->text().trimmed().isEmpty()
					      ? (name->placeholderText().startsWith(QLatin1Char('(')) ? address : name->placeholderText())
					      : name->text().trimmed();
		Input *in = nullptr;
		if (video->currentData().toString() == QLatin1String("srt")) {
			SrtSettings s;
			s.mode = SrtSettings::Mode::Caller;
			s.host = address;
			s.port = srtPort->value();
			s.latencyMs = latency->value();
			s.passphrase = passphrase->text();
			if (!s.passphrase.isEmpty() && (s.passphrase.size() < 10 || s.passphrase.size() > 79)) {
				*problem = tr("The Passphrase must have 10 to 79 characters (or be empty).");
				return nullptr;
			}
			in = engine->addSrtInput(s, title);
		} else {
			Engine::RtspCamera camera;
			camera.host = address;
			camera.port = rtspPort->value();
			camera.path = path->currentText().trimmed();
			if (!camera.path.startsWith(QLatin1Char('/')))
				camera.path.prepend(QLatin1Char('/'));
			in = engine->addRtspInput(camera, title);
		}
		if (!in)
			*problem = tr("Could not create the camera input.");
		else
			engine->ptz()->autoConnect(in); // VISCA on the same address (the bridge's ports for a bridged camera)
		return in;
	};
	return w;
}
