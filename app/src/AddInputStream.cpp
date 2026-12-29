// Add Input > Stream / SRT (docs/20): the same fields, and the connections used
// before (click fills the fields, double-click adds it).
#include "AddInputDialog.hpp"

#include "Engine.hpp"
#include "PtzBridgeScan.hpp"
#include "PtzManager.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

QWidget *AddInputDialog::streamPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(8);
	auto *info = new QLabel(tr("Receive a stream sent over SRT (Secure Reliable Transport): H.264 or HEVC with AAC, "
				   "in a transport stream."),
				w);
	info->setObjectName("info");
	l->addWidget(info);

	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(10);
	auto *type = new QComboBox(w);
	type->addItem(tr("SRT (Caller)"), int(SrtSettings::Mode::Caller));
	type->addItem(tr("SRT (Listener)"), int(SrtSettings::Mode::Listener));
	type->addItem(tr("SRT (Rendezvous)"), int(SrtSettings::Mode::Rendezvous));
	auto *host = new QLineEdit(w);
	host->setPlaceholderText(tr("IP or name of the sender"));
	auto *port = new QLineEdit(QStringLiteral("9001"), w);
	port->setValidator(new QIntValidator(1, 65535, port));
	auto *latency = new QLineEdit(QStringLiteral("200"), w);
	latency->setValidator(new QIntValidator(20, 8000, latency));
	auto *streamId = new QLineEdit(w);
	auto *passphrase = new QLineEdit(w);
	auto *keyLength = new QComboBox(w);
	for (int k : {16, 24, 32})
		keyLength->addItem(QString::number(k), k);
	keyLength->setCurrentIndex(2);
	auto *hardware = new QCheckBox(tr("Use Hardware Decoder"), w);
	hardware->setChecked(true);

	int row = 0;
	grid->addWidget(new QLabel(tr("Stream Type"), w), row, 0, Qt::AlignRight);
	grid->addWidget(type, row++, 1, 1, 3);
	grid->addWidget(new QLabel(tr("Hostname"), w), row, 0, Qt::AlignRight);
	grid->addWidget(host, row, 1);
	grid->addWidget(new QLabel(tr("Port"), w), row, 2, Qt::AlignRight);
	grid->addWidget(port, row++, 3);
	grid->addWidget(new QLabel(tr("Latency (ms)"), w), row, 0, Qt::AlignRight);
	grid->addWidget(latency, row, 1);
	grid->addWidget(new QLabel(tr("Passphrase"), w), row, 2, Qt::AlignRight);
	grid->addWidget(passphrase, row++, 3);
	grid->addWidget(new QLabel(tr("Stream ID"), w), row, 0, Qt::AlignRight);
	grid->addWidget(streamId, row, 1);
	grid->addWidget(new QLabel(tr("Key Length"), w), row, 2, Qt::AlignRight);
	grid->addWidget(keyLength, row++, 3);
	grid->addWidget(hardware, row++, 1);
	grid->setColumnStretch(1, 1);
	grid->setColumnStretch(3, 1);
	l->addLayout(grid);

	auto *recent = new QListWidget(w);
	for (const QString &json : history(QStringLiteral("srt"))) {
		const SrtSettings s = SrtSettings::fromJson(QJsonDocument::fromJson(json.toUtf8()).object());
		auto *item = new QListWidgetItem(QStringLiteral("SRT %1").arg(s.describe()), recent);
		item->setData(Qt::UserRole, json);
	}
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout;
	bottom->addStretch(1);
	auto *clear = new QPushButton(tr("Clear"), w);
	bottom->addWidget(clear);
	l->addLayout(bottom);

	auto collect = [=] {
		SrtSettings s;
		s.mode = SrtSettings::Mode(type->currentData().toInt());
		s.host = host->text().trimmed();
		s.port = port->text().toInt();
		s.latencyMs = latency->text().toInt();
		s.passphrase = passphrase->text();
		s.keyLength = keyLength->currentData().toInt();
		s.streamId = streamId->text().trimmed();
		s.hardwareDecoder = hardware->isChecked();
		return s;
	};
	auto show = [=](const SrtSettings &s) {
		type->setCurrentIndex(type->findData(int(s.mode)));
		host->setText(s.host);
		port->setText(QString::number(s.port));
		latency->setText(QString::number(s.latencyMs));
		passphrase->setText(s.passphrase);
		keyLength->setCurrentIndex(keyLength->findData(s.keyLength));
		streamId->setText(s.streamId);
		hardware->setChecked(s.hardwareDecoder);
	};
	// The other side on a ZeroTier network: the latency that holds there.
	connect(host, &QLineEdit::editingFinished, w, [host, latency] {
		if (PtzBridgeScan::onZeroTier(host->text()) && latency->text().toInt() < PtzBridgeScan::ZeroTierLatencyMs)
			latency->setText(QString::number(PtzBridgeScan::ZeroTierLatencyMs));
	});
	auto modeChanged = [type, host] {
		const bool listener = SrtSettings::Mode(type->currentData().toInt()) == SrtSettings::Mode::Listener;
		host->setEnabled(!listener); // a listener waits on every network adapter
	};
	modeChanged();
	connect(type, &QComboBox::currentIndexChanged, w, modeChanged);
	connect(recent, &QListWidget::currentItemChanged, w, [show](QListWidgetItem *item) {
		if (item)
			show(SrtSettings::fromJson(QJsonDocument::fromJson(item->data(Qt::UserRole).toByteArray()).object()));
	});
	connect(recent, &QListWidget::itemDoubleClicked, this, [this] { accept(); });
	connect(clear, &QPushButton::clicked, w, [recent] {
		recent->clear();
		QSettings().remove("addInput/history/srt");
	});

	makers[Stream] = [this, collect](QString *problem) -> Input * {
		const SrtSettings s = collect();
		if (s.mode != SrtSettings::Mode::Listener && s.host.isEmpty()) {
			*problem = tr("Type the Hostname (IP or name) of the other side.");
			return nullptr;
		}
		if (s.port < 1 || s.port > 65535) {
			*problem = tr("Type a Port between 1 and 65535.");
			return nullptr;
		}
		if (!s.passphrase.isEmpty() && (s.passphrase.size() < 10 || s.passphrase.size() > 79)) {
			*problem = tr("The Passphrase must have 10 to 79 characters (or be empty).");
			return nullptr;
		}
		Input *in = engine->addSrtInput(s);
		if (!in)
			*problem = tr("Could not create the SRT input.");
		else {
			remember(QStringLiteral("srt"), QString::fromUtf8(QJsonDocument(s.toJson()).toJson(QJsonDocument::Compact)));
			engine->ptz()->autoConnect(in); // an SRT PTZ camera (or a PTZ bridge's) is ready to move at once
		}
		return in;
	};
	return w;
}
