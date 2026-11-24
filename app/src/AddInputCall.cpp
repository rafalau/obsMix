// Add Input > Video Call (docs/25): a new room on the call server; the guest link is shown on the
// input (right click > Copy Guest Link, Input Settings).
#include "AddInputDialog.hpp"

#include "AudioEngine.hpp"
#include "CallReturn.hpp"
#include "Engine.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr const char *ServerKey = "call/server";
constexpr const char *AccessKey = "call/accessKey";
constexpr const char *DefaultServer = "http://localhost:8090";
} // namespace

QWidget *AddInputDialog::callPage()
{
	auto *w = new QWidget;
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(6, 6, 6, 10);
	l->setSpacing(8);
	auto *info = new QLabel(tr("A guest joins from a link in any browser (computer or phone) and their camera and "
				   "microphone come in as this input. Send the link from the input's right-click menu "
				   "(Copy Guest Link)."),
				w);
	info->setObjectName("info");
	info->setWordWrap(true);
	l->addWidget(info);

	auto *form = new QFormLayout;
	auto *name = new QLineEdit(tr("Video Call"), w);
	auto *server = new QLineEdit(QSettings().value(ServerKey, QString::fromLatin1(DefaultServer)).toString(), w);
	server->setPlaceholderText(QStringLiteral("https://call.example.com"));
	form->addRow(tr("Name"), name);
	form->addRow(tr("Call Server"), server);
	// Each operator runs their own call server (the model one, from its own repository); its
	// ACCESS_KEY keeps others from using it.
	auto *access = new QLineEdit(QSettings().value(AccessKey).toString(), w);
	access->setEchoMode(QLineEdit::Password);
	access->setPlaceholderText(tr("the ACCESS_KEY set on your call server"));
	form->addRow(tr("Access Key"), access);
	auto *serverNote = new QLabel(tr("Use your own call server (obsMix's model server, installed on your machine or "
					 "a cloud server) and the access key you set on it."),
				      w);
	serverNote->setObjectName("info");
	serverNote->setWordWrap(true);
	form->addRow(QString(), serverNote);
	l->addLayout(form);

	// "Return Feed (To Guest)": what the guest sees and hears (the last choice is remembered).
	auto *returnTitle = new QLabel(tr("Return Feed (To Guest)"), w);
	returnTitle->setObjectName("heading");
	l->addSpacing(6);
	l->addWidget(returnTitle);
	QSettings remembered;
	auto *videoSource = new QComboBox(w);
	videoSource->addItem(tr("None"), 0);
	for (int o = 1; o <= 4; o++)
		videoSource->addItem(tr("Output %1").arg(o), o);
	videoSource->setCurrentIndex(videoSource->findData(remembered.value("call/videoSource", 1).toInt()));
	auto *quality = new QComboBox(w);
	for (int q = 0; q < CallReturnVideo::QualityCount; q++)
		quality->addItem(QString::fromLatin1(CallReturnVideo::qualities[q].name), q);
	quality->setCurrentIndex(quality->findData(remembered.value("call/quality", CallReturnVideo::DefaultQuality).toInt()));
	auto *audioSource = new QComboBox(w);
	audioSource->addItem(tr("Master"), int(AudioTap::Master));
	audioSource->addItem(tr("Headphones"), int(AudioTap::Headphones));
	for (int b = 0; b < AudioEngine::BusCount; b++)
		audioSource->addItem(tr("Bus %1").arg(engine->audio()->busLabel(b)), b + 1);
	audioSource->setCurrentIndex(std::max(0, audioSource->findData(remembered.value("call/audioSource", 0).toInt())));
	auto *p2p = new QCheckBox(tr("Allow only direct peer to peer connections"), w);
	p2p->setChecked(remembered.value("call/p2p", false).toBool());
	auto *returnForm = new QFormLayout;
	returnForm->addRow(tr("Video Source"), videoSource);
	returnForm->addRow(tr("Video Bandwidth"), quality);
	returnForm->addRow(tr("Audio Source"), audioSource);
	returnForm->addRow(p2p);
	l->addLayout(returnForm);
	l->addStretch(1);

	makers[Call] = [this, name, server, access, videoSource, quality, audioSource, p2p](QString *problem) -> Input * {
		const QString url = server->text().trimmed();
		const QUrl parsed(url);
		if (!parsed.isValid() || (parsed.scheme() != QLatin1String("http") && parsed.scheme() != QLatin1String("https")) ||
		    parsed.host().isEmpty()) {
			*problem = tr("The call server must be an address like https://call.example.com");
			return nullptr;
		}
		QSettings s;
		s.setValue(ServerKey, url);
		s.setValue(AccessKey, access->text().trimmed());
		s.setValue("call/videoSource", videoSource->currentData());
		s.setValue("call/quality", quality->currentData());
		s.setValue("call/audioSource", audioSource->currentData());
		s.setValue("call/p2p", p2p->isChecked());
		Input *in = engine->addCallInput(url, name->text().trimmed(), access->text().trimmed());
		if (in) {
			engine->setCallSetting(in, "call_video_source", videoSource->currentData().toInt());
			engine->setCallSetting(in, "call_return_quality", quality->currentData().toInt());
			engine->setCallSetting(in, "call_audio_source", audioSource->currentData().toInt());
			engine->setCallFlag(in, "call_p2p_only", p2p->isChecked());
		}
		return in;
	};
	return w;
}
