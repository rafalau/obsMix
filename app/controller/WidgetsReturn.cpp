// Return: obsMix's Output (or any feed) watched here over NDI, SRT or RTSP (Receiver).
#include "AudioOut.hpp"
#include "Connection.hpp"
#include "Icons.hpp"
#include "NetFinder.hpp"
#include "Controls.hpp"
#include "PageDialog.hpp"
#include "Receiver.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>

#include <functional>
#include <memory>
#include <mutex>

namespace {

// The picture, kept in proportion on black, with the state written over it while there is none.
class Screen : public QWidget {
public:
	explicit Screen(QWidget *parent) : QWidget(parent) { setMinimumSize(160, 90); }
	std::function<void(const QSize &)> resized; // its size in real pixels, for the receiver to scale to
	void setPicture(const QImage &image)
	{
		picture = image;
		// Made for real pixels: drawn one to one on a scaled screen (125 %, 150 %), not blown up.
		picture.setDevicePixelRatio(devicePixelRatioF());
		update();
	}
	void setStatus(const QString &text)
	{
		status = text;
		if (!text.isEmpty())
			picture = QImage();
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), Qt::black);
		if (!picture.isNull()) {
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			const QSize s = picture.deviceIndependentSize().toSize().scaled(size(), Qt::KeepAspectRatio);
			p.drawImage(QRect(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s), picture);
		}
		if (!status.isEmpty()) {
			p.setPen(QColor(0xA3, 0xAB, 0xBA));
			p.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap, status);
		}
	}

	void resizeEvent(QResizeEvent *) override
	{
		if (resized)
			resized(size() * devicePixelRatioF());
	}

private:
	QImage picture;
	QString status;
};

class ReturnWidget : public ControlWidget {
public:
	ReturnWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Return, c, parent)
	{
		screen = new Screen(this);
		screen->resized = [this](const QSize &s) {
			if (receiver)
				receiver->setSize(s);
		};
		bodyLayout()->setContentsMargins(2, 2, 2, 2);
		bodyLayout()->addWidget(screen, 1);
		// The sound: always off when the page opens; on only for an operator who needs to hear it.
		sound = new QPushButton(this);
		sound->setCheckable(true);
		sound->setFocusPolicy(Qt::NoFocus);
		connect(sound, &QPushButton::toggled, this, &ReturnWidget::setSound);
		auto *bar = new QHBoxLayout;
		bar->setContentsMargins(4, 2, 4, 2);
		bar->addStretch(1);
		bar->addWidget(sound);
		bodyLayout()->addLayout(bar);
		showSound();
		audio = new AudioOut(this);
		// Pictures: only the newest is kept; the interface is called again only once it took the last one
		// (never a queue of old pictures behind a busy moment).
		receiver = std::make_unique<Receiver>(
			[this](const QImage &image) {
				{
					std::lock_guard<std::mutex> l(pictureLock);
					latest = image;
				}
				if (!picturePending.exchange(true))
					QMetaObject::invokeMethod(this, [this] { takePicture(); }, Qt::QueuedConnection);
			},
			[this](const QString &text) { QMetaObject::invokeMethod(this, [this, text] { screen->setStatus(text); }, Qt::QueuedConnection); },
			[this](const float *samples, int frames) { audio->push(samples, frames); });
		setCaption(tr("Return"));
		screen->setStatus(tr("Choose the feed in Edit > Properties"));
	}
	~ReturnWidget() override
	{
		receiver.reset(); // its thread ends before the widget goes
		audio->stop();
	}
	QVector<DeckAction> deckActions() const override { return {{QStringLiteral("sound"), tr("Sound on / off")}}; }
	void deckPress(const QString &action) override
	{
		if (action == QLatin1String("sound"))
			sound->toggle();
	}
	QSize defaultSize() const override { return {480, 300}; }

protected:
	bool configured() const
	{
		return config.kind == Receiver::Kind::Ndi ? !config.ndiName.isEmpty()
		       : config.kind == Receiver::Kind::Rtsp ? !config.url.isEmpty()
							      : config.listener || !config.host.isEmpty();
	}
	void restart()
	{
		receiver->setSize(screen->size() * devicePixelRatioF());
		if (configured())
			receiver->start(config);
		else
			receiver->stop();
	}
	void saveOwn(QJsonObject &o) const override
	{
		o[QStringLiteral("kind")] = int(config.kind);
		o[QStringLiteral("ndi")] = config.ndiName;
		o[QStringLiteral("url")] = config.url;
		o[QStringLiteral("host")] = config.host;
		o[QStringLiteral("port")] = config.port;
		o[QStringLiteral("listener")] = config.listener;
		o[QStringLiteral("latency")] = config.latencyMs;
		o[QStringLiteral("passphrase")] = config.passphrase;
		o[QStringLiteral("low")] = config.lowQuality;
	}
	void loadOwn(const QJsonObject &o) override
	{
		config.kind = Receiver::Kind(std::clamp(o.value(QStringLiteral("kind")).toInt(), 0, 2));
		config.ndiName = o.value(QStringLiteral("ndi")).toString();
		config.url = o.value(QStringLiteral("url")).toString();
		config.host = o.value(QStringLiteral("host")).toString();
		config.port = o.value(QStringLiteral("port")).toInt(9001);
		config.listener = o.value(QStringLiteral("listener")).toBool();
		config.latencyMs = o.value(QStringLiteral("latency")).toInt(200);
		config.passphrase = o.value(QStringLiteral("passphrase")).toString();
		config.lowQuality = o.value(QStringLiteral("low")).toBool();
		restart();
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		auto *kind = new QComboBox(page);
		kind->addItems({QStringLiteral("NDI"), QStringLiteral("SRT"), QStringLiteral("RTSP")});
		kind->setCurrentIndex(int(config.kind));
		page->addRow(tr("Receive by:"), kind, true);
		page->addNote(tr("In obsMix: Settings > Outputs / NDI / OMT / SRT, tick NDI, SRT or RTSP on the Output to watch."));
		auto *stack = new QStackedWidget(page);

		// NDI
		auto *ndiPage = new FormPage(stack);
		auto *source = new QComboBox(ndiPage);
		source->setEditable(true);
		source->addItems(Receiver::ndiSources());
		source->setCurrentText(config.ndiName);
		source->setMinimumWidth(280);
		source->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		// The list follows the network while the window is open (sources found on a thread of their own).
		auto *refresh = new QTimer(source);
		connect(refresh, &QTimer::timeout, source, [source] {
			const QStringList now = Receiver::ndiSources();
			QStringList shown;
			for (int i = 0; i < source->count(); i++)
				shown << source->itemText(i);
			if (now == shown)
				return;
			const QString keep = source->currentText();
			source->clear();
			source->addItems(now);
			source->setCurrentText(keep);
		});
		refresh->start(1000);
		ndiPage->addRow(tr("Source:"), source);
		ndiPage->addNote(tr("NDI sources on the network appear here by themselves; a name can also be typed."));
		auto *low = new QCheckBox(tr("Lower quality (less network and computer)"), ndiPage);
		low->setChecked(config.lowQuality);
		ndiPage->addField(low);
		QString why;
		if (!Receiver::ndiAvailable(&why))
			ndiPage->addNote(why);
		stack->addWidget(ndiPage);

		// SRT
		auto *srtPage = new FormPage(stack);
		auto *host = new QLineEdit(config.host, srtPage);
		host->setPlaceholderText(tr("obsMix's IP (empty with Listener)"));
		auto *port = new QSpinBox(srtPage);
		port->setRange(1, 65535);
		port->setValue(config.port);
		auto *listener = new QCheckBox(tr("Wait for obsMix to call (Listener)"), srtPage);
		listener->setChecked(config.listener);
		auto *latency = new QSpinBox(srtPage);
		latency->setRange(20, 8000);
		latency->setSuffix(tr(" ms"));
		latency->setValue(config.latencyMs);
		auto *pass = new QLineEdit(config.passphrase, srtPage);
		srtPage->addRow(tr("obsMix address:"), host);
		srtPage->addRow(tr("Port:"), port);
		srtPage->addField(listener);
		srtPage->addRow(tr("Latency:"), latency);
		srtPage->addRow(tr("Passphrase:"), pass);
		stack->addWidget(srtPage);

		// RTSP
		auto *rtspPage = new FormPage(stack);
		// Found on the network: obsMix Outputs served over RTSP (always listening) and, after Search cameras,
		// ONVIF cameras. Picking one fills the address; any address can be typed too.
		auto *found = new QListWidget(rtspPage);
		found->setFixedHeight(130);
		found->setMinimumWidth(280);
		auto *url = new QLineEdit(config.url, rtspPage);
		url->setPlaceholderText(QStringLiteral("rtsp://<IP>:8554/output1"));
		auto *searchCameras = new QPushButton(tr("Search cameras"), rtspPage);
		auto fill = [found, searchCameras, url] {
			NetFinder *finder = NetFinder::instance();
			QSignalBlocker block(found);
			found->clear();
			const QVector<NetFinder::Feed> feeds = finder->rtspFeeds();
			for (const NetFinder::Feed &f : feeds) {
				auto *item = new QListWidgetItem(f.label, found);
				item->setData(Qt::UserRole, f.url);
				if (f.url == url->text().trimmed())
					found->setCurrentItem(item);
			}
			if (feeds.isEmpty()) {
				auto *item = new QListWidgetItem(finder->searching() ? tr("Searching...") : tr("Nothing found yet"), found);
				item->setFlags(Qt::NoItemFlags);
			}
			searchCameras->setEnabled(!finder->searching());
			searchCameras->setText(finder->searching() ? tr("Searching...") : tr("Search cameras"));
		};
		fill();
		connect(NetFinder::instance(), &NetFinder::feedsChanged, found, fill);
		connect(searchCameras, &QPushButton::clicked, found, [] { NetFinder::instance()->searchCameras(); });
		connect(found, &QListWidget::currentItemChanged, url, [url](QListWidgetItem *item) {
			if (item && !item->data(Qt::UserRole).toString().isEmpty())
				url->setText(item->data(Qt::UserRole).toString());
		});
		rtspPage->addRow(tr("On the network:"), found);
		auto *searchRow = new QHBoxLayout;
		searchRow->addWidget(searchCameras);
		searchRow->addStretch(1);
		rtspPage->addRow(QString(), searchRow);
		rtspPage->addRow(tr("Address:"), url);
		rtspPage->addNote(tr("obsMix computers on the network show here the Outputs they send over RTSP (Settings > Outputs). "
				     "Search cameras looks for IP cameras (ONVIF)."));
		stack->addWidget(rtspPage);

		stack->setCurrentIndex(kind->currentIndex());
		connect(kind, &QComboBox::currentIndexChanged, stack, &QStackedWidget::setCurrentIndex);
		page->addWide(stack);
		apply.push_back([=] {
			config.kind = Receiver::Kind(kind->currentIndex());
			config.ndiName = source->currentText().trimmed();
			config.lowQuality = low->isChecked();
			config.host = host->text().trimmed();
			config.port = port->value();
			config.listener = listener->isChecked();
			config.latencyMs = latency->value();
			config.passphrase = pass->text();
			config.url = url->text().trimmed();
			restart();
		});
	}

private:
	void takePicture()
	{
		QImage image;
		{
			std::lock_guard<std::mutex> l(pictureLock);
			image.swap(latest);
		}
		picturePending = false;
		if (!image.isNull())
			screen->setPicture(image);
	}
	void setSound(bool on)
	{
		if (on && !audio->start()) {
			QSignalBlocker block(sound);
			sound->setChecked(false);
			on = false;
		}
		if (!on)
			audio->stop();
		receiver->setAudio(on);
		showSound();
	}
	void showSound()
	{
		const bool on = sound->isChecked();
		sound->setIcon(Icons::icon(on ? Icons::Glyph::Speaker : Icons::Glyph::SpeakerMuted));
		sound->setText(on ? tr("Sound on") : tr("Sound off"));
		sound->setStyleSheet(on ? QStringLiteral("QPushButton { background: #1E7D3A; color: white; }") : QString());
	}

	Screen *screen;
	QPushButton *sound;
	AudioOut *audio;
	std::mutex pictureLock;
	QImage latest;
	std::atomic<bool> picturePending{false};
	std::unique_ptr<Receiver> receiver;
	Receiver::Config config;
};

} // namespace

ControlWidget *makeReturnWidget(Connection *c, QWidget *parent)
{
	return new ReturnWidget(c, parent);
}
