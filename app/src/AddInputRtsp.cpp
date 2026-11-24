// Add Input > IP Camera (RTSP) (docs/28): cameras found on the network (ONVIF) or typed in, played
// by obsMix's own low-delay RTSP source (RtspSource.cpp), on Windows and Linux.
#include "AddInputDialog.hpp"

#include "Engine.hpp"
#include "PtzManager.hpp"
#include "Onvif.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>

QWidget *AddInputDialog::rtspPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(8, 8, 8, 10);
	l->setSpacing(8);

	// Cameras on the network.
	auto *findRow = new QHBoxLayout;
	auto *find = new QPushButton(tr("Find cameras"), w);
	auto *found = new QLabel(tr("Finds the IP cameras on every network (ONVIF), with their streams."), w);
	found->setWordWrap(true);
	findRow->addWidget(find);
	findRow->addWidget(found, 1);
	l->addLayout(findRow);
	auto *cameras = new QListWidget(w);
	cameras->setMaximumHeight(120);
	l->addWidget(cameras);

	auto *form = new QFormLayout;
	auto *host = new QLineEdit(w);
	host->setPlaceholderText(QStringLiteral("192.168.1.100"));
	auto *port = new QSpinBox(w);
	port->setRange(1, 65535);
	port->setValue(554);
	auto *hostRow = new QHBoxLayout;
	hostRow->addWidget(host, 1);
	hostRow->addWidget(new QLabel(tr("Port"), w));
	hostRow->addWidget(port);
	form->addRow(tr("Camera IP"), hostRow);
	auto *path = new QComboBox(w);
	path->setEditable(true);
	path->addItems({QStringLiteral("/1"), QStringLiteral("/2"), QStringLiteral("/stream1"), QStringLiteral("/stream2")});
	form->addRow(tr("Stream"), path);
	auto *user = new QLineEdit(w);
	auto *password = new QLineEdit(w);
	password->setEchoMode(QLineEdit::Password);
	auto *loginRow = new QHBoxLayout;
	loginRow->addWidget(user, 1);
	loginRow->addWidget(new QLabel(tr("Password"), w));
	loginRow->addWidget(password, 1);
	form->addRow(tr("User"), loginRow);
	auto *protocol = new QComboBox(w);
	protocol->addItem(tr("TCP (recommended: no lost packets)"), QStringLiteral("tcp"));
	protocol->addItem(tr("UDP"), QStringLiteral("udp"));
	protocol->addItem(tr("Automatic (TCP, then UDP)"), QStringLiteral("auto"));
	form->addRow(tr("Protocol"), protocol);
	auto *decoder = new QComboBox(w);
	decoder->addItem(tr("Automatic (GPU, CPU if it fails)"), QStringLiteral("auto"));
#ifdef _WIN32
	decoder->addItem(tr("GPU - DirectX 11 (D3D11VA)"), QStringLiteral("d3d11va"));
	decoder->addItem(tr("GPU - DXVA2"), QStringLiteral("dxva2"));
#elif !defined(__APPLE__)
	decoder->addItem(tr("GPU - NVIDIA (NVDEC)"), QStringLiteral("cuda"));
	decoder->addItem(tr("GPU - VA-API"), QStringLiteral("vaapi"));
#endif
	decoder->addItem(tr("CPU (software)"), QStringLiteral("cpu"));
	form->addRow(tr("Decoder"), decoder);
	auto *lowLatency = new QCheckBox(tr("Low delay (no network buffer)"), w);
	lowLatency->setChecked(true);
	form->addRow(QString(), lowLatency);
	auto *freeze = new QCheckBox(tr("Keep the last picture while reconnecting"), w);
	freeze->setChecked(true);
	form->addRow(QString(), freeze);
	auto *sound = new QCheckBox(tr("Camera sound (a channel in the Audio Mixer)"), w);
	sound->setChecked(true);
	form->addRow(QString(), sound);
	auto *name = new QLineEdit(w);
	name->setPlaceholderText(tr("(the camera's name)"));
	form->addRow(tr("Name"), name);
	l->addLayout(form);
	l->addStretch();

	// The last camera used comes back filled in.
	QSettings settings;
	host->setText(settings.value("rtsp/host").toString());
	user->setText(settings.value("rtsp/user").toString());
	if (settings.contains("rtsp/path"))
		path->setCurrentText(settings.value("rtsp/path").toString());

	connect(find, &QPushButton::clicked, this, [this, find, found, cameras, user, password] {
		find->setEnabled(false);
		found->setText(tr("Looking for cameras..."));
		cameras->clear();
		Onvif::discover(user->text().trimmed(), password->text(), this, [find, found, cameras](const QVector<Onvif::Camera> &list) {
			find->setEnabled(true);
			found->setText(list.isEmpty() ? tr("No camera answered (it may have ONVIF off, or be on another network).")
						      : tr("%n camera(s) found: choose one.", nullptr, int(list.size())));
			for (const Onvif::Camera &c : list) {
				if (c.streams.isEmpty()) {
					auto *item = new QListWidgetItem(QStringLiteral("%1  —  %2  (%3)").arg(c.name, c.address, c.error), cameras);
					item->setData(Qt::UserRole, QStringLiteral("rtsp://%1:554/1").arg(c.address));
					item->setData(Qt::UserRole + 1, c.name);
					continue;
				}
				for (const Onvif::Camera::Stream &s : c.streams) {
					auto *item = new QListWidgetItem(QStringLiteral("%1  —  %2  ·  %3").arg(c.name, c.address, s.profile), cameras);
					item->setData(Qt::UserRole, s.url);
					item->setData(Qt::UserRole + 1, c.name);
				}
			}
		});
	});
	connect(cameras, &QListWidget::currentItemChanged, this, [host, port, path, name](QListWidgetItem *item) {
		if (!item)
			return;
		const QUrl url(item->data(Qt::UserRole).toString());
		host->setText(url.host());
		port->setValue(url.port(554));
		path->setCurrentText(url.path(QUrl::FullyEncoded) + (url.hasQuery() ? QLatin1Char('?') + url.query() : QString()));
		name->setPlaceholderText(item->data(Qt::UserRole + 1).toString());
	});

	makers[Rtsp] = [this, host, port, path, user, password, protocol, decoder, lowLatency, freeze, sound, name](QString *problem) -> Input * {
		Engine::RtspCamera camera;
		camera.host = host->text().trimmed();
		if (camera.host.isEmpty()) {
			*problem = tr("Type the camera's IP, or Find cameras and choose one.");
			return nullptr;
		}
		camera.port = port->value();
		camera.path = path->currentText().trimmed();
		if (!camera.path.startsWith(QLatin1Char('/')))
			camera.path.prepend(QLatin1Char('/'));
		camera.user = user->text().trimmed();
		camera.password = password->text();
		camera.protocol = protocol->currentData().toString();
		camera.decoder = decoder->currentData().toString();
		camera.lowLatency = lowLatency->isChecked();
		camera.freezeOnDrop = freeze->isChecked();
		camera.sound = sound->isChecked();
		QSettings s;
		s.setValue("rtsp/host", camera.host);
		s.setValue("rtsp/user", camera.user);
		s.setValue("rtsp/path", camera.path);
		const QString title = name->text().trimmed().isEmpty() ? name->placeholderText().startsWith(QLatin1Char('(')) ? camera.host
													     : name->placeholderText()
								      : name->text().trimmed();
		Input *in = engine->addRtspInput(camera, title);
		if (!in)
			*problem = tr("Could not create the camera input.");
		else
			engine->ptz()->autoConnect(in); // a PTZ camera is ready to move at once
		return in;
	};
	return w;
}
