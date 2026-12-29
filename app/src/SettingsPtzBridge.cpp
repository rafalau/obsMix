// Settings > ptzBridge (docs/49): turning the bridge on, the cameras found and the addresses to use from the
// other side. What is done here takes effect at once (a search shows its cameras right away), not on OK.

#include "SettingsDialog.hpp"

#include "PtzBridge.hpp"

#include <QCheckBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

class PtzBridgePage : public QWidget {
	Q_OBJECT

public:
	explicit PtzBridgePage(PtzBridge *bridge_) : bridge(bridge_)
	{
		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(28, 20, 28, 16);
		l->setSpacing(10);
		enabled = new QCheckBox(tr("Enable the PTZ bridge (control this network's PTZ cameras from far away, over ZeroTier)"), this);
		enabled->setChecked(bridge->enabled());
		connect(enabled, &QCheckBox::toggled, bridge, &PtzBridge::setEnabled);
		l->addWidget(enabled);

		needs = new QLabel(tr("To work, ZeroTier must be installed and set up: open on this computer and on the one at the other "
				      "side, both joined to the same network and authorised in it (zerotier.com)."),
				   this);
		needs->setWordWrap(true);
		l->addWidget(needs);

		auto *row = new QHBoxLayout;
		status = new QLabel(this);
		status->setTextInteractionFlags(Qt::TextSelectableByMouse);
		row->addWidget(status, 1);
		searchButton = new QPushButton(tr("Search for cameras"), this);
		searchButton->setAutoDefault(false);
		connect(searchButton, &QPushButton::clicked, bridge, &PtzBridge::search);
		row->addWidget(searchButton);
		l->addLayout(row);

		auto *scroll = new QScrollArea(this);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		content = new QWidget(scroll);
		cards = new QVBoxLayout(content);
		cards->setContentsMargins(0, 0, 6, 0);
		cards->setSpacing(12);
		scroll->setWidget(content);
		l->addWidget(scroll, 1);

		auto *manual = new QHBoxLayout;
		manual->addWidget(new QLabel(tr("Add by address:"), this));
		address = new QLineEdit(this);
		address->setPlaceholderText(QStringLiteral("192.168.1.50"));
		address->setMaximumWidth(180);
		manual->addWidget(address);
		addButton = new QPushButton(tr("Add"), this);
		addButton->setAutoDefault(false);
		connect(addButton, &QPushButton::clicked, this, [this] {
			if (done([this](QString *e) { return bridge->add(address->text(), e); }))
				address->clear();
		});
		manual->addWidget(addButton);
		error = new QLabel(this);
		error->setStyleSheet(QStringLiteral("color: #F0A040;"));
		error->setWordWrap(true);
		manual->addWidget(error, 1);
		l->addLayout(manual);

		auto *note = new QLabel(tr("From the other side, over the same ZeroTier network: Input Settings > PTZ, with VISCA over IP and the "
					   "address and port shown. Anyone in that ZeroTier network can reach these cameras. Changes on "
					   "this page take effect at once."),
					this);
		note->setObjectName(QStringLiteral("hint"));
		note->setWordWrap(true);
		l->addWidget(note);

		// Queued: a card being edited is not deleted inside its own signal.
		connect(bridge, &PtzBridge::changed, this, &PtzBridgePage::refresh, Qt::QueuedConnection);
		refresh();
	}

private:
	bool done(const std::function<bool(QString *)> &action)
	{
		QString message;
		const bool ok = action(&message);
		error->setText(ok ? QString() : message);
		return ok;
	}

	void refresh()
	{
		const bool on = bridge->enabled();
		const QStringList zt = bridge->addresses();
		status->setText(!on ? tr("Off")
				: zt.isEmpty() ? tr("ZeroTier not found on this computer.")
					       : tr("ZeroTier: %1").arg(zt.join(QStringLiteral(", "))));
		status->setStyleSheet(!on ? QString() : zt.isEmpty() ? QStringLiteral("color: #F0A040;") : QStringLiteral("color: #4CC38A;"));
		needs->setStyleSheet(on && zt.isEmpty() // what is missing, loud; else only a reminder
					     ? QStringLiteral("padding: 8px 10px; border-radius: 6px; color: #1F2933; background: #F0A040;")
					     : QStringLiteral("padding: 8px 10px; border-radius: 6px; color: #F5D98B; background: #3A3320;"));
		searchButton->setEnabled(on && !bridge->searching());
		searchButton->setText(bridge->searching() ? tr("Searching...") : tr("Search for cameras"));
		addButton->setEnabled(on);
		address->setEnabled(on);

		// The cards are made again only when what they show changed: the operator may be typing in one.
		QStringList key{QString::number(on), QString::number(bridge->searching() && bridge->cameras().isEmpty())};
		for (const PtzBridge::Camera &c : bridge->cameras()) {
			key << QString::number(c.number) << c.name << c.address << c.mac << QString::number(c.srtPort) << QString::number(c.videoPort)
			    << QString::number(c.webRtcPort) << c.srtPassword
			    << QString::number(c.online());
			for (const PtzBridge::Line &line : bridge->lines(c))
				key << line.address << QString::number(line.failed);
		}
		for (const PtzBridge::Found &f : bridge->others())
			key << f.address << f.name;
		if (key == shown)
			return;
		// Not under the operator's fingers: with something typed and not applied yet, the next change (the
		// bridge tells its state every 3 s) brings the cards up to date.
		QWidget *focus = window()->focusWidget();
		if (!focus || !content->isAncestorOf(focus))
			focus = nullptr;
		if (focus && unsaved(focus))
			return;
		const QString focusName = focus ? focus->objectName() : QString();
		shown = key;
		while (QLayoutItem *item = cards->takeAt(0)) {
			if (item->widget()) {
				item->widget()->hide();
				item->widget()->setParent(nullptr);
				item->widget()->deleteLater();
			}
			delete item;
		}
		if (on) {
			QVector<PtzBridge::Camera> all = bridge->cameras();
			std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.number < b.number; });
			for (const PtzBridge::Camera &c : all)
				cards->addWidget(card(c));
			if (all.isEmpty())
				cards->addWidget(hint(bridge->searching() ? tr("Searching...")
									  : tr("No PTZ camera found. Check the network cable and that the "
									       "camera is in the same address range as this computer, or "
									       "add it by its address.")));
			if (!bridge->others().isEmpty())
				cards->addWidget(hint(tr("Other cameras on this network: they did not answer VISCA and may be the venue's "
							 "security cameras. They join the bridge only if you add them.")));
			for (const PtzBridge::Found &f : bridge->others())
				cards->addWidget(other(f));
		}
		cards->addStretch(1);
		// Tab goes on to the next field, although the cards are new.
		if (QWidget *again = focusName.isEmpty() ? nullptr : content->findChild<QWidget *>(focusName))
			again->setFocus();
	}

	static QLineEdit *editor(QWidget *field)
	{
		auto *edit = qobject_cast<QLineEdit *>(field);
		return edit ? edit : field->findChild<QLineEdit *>(); // a spin box has one inside
	}
	static bool unsaved(QWidget *field)
	{
		QLineEdit *edit = editor(field);
		return edit && edit->isModified();
	}

	QLabel *hint(const QString &text)
	{
		auto *l = new QLabel(text);
		l->setObjectName(QStringLiteral("hint"));
		l->setWordWrap(true);
		return l;
	}

	QWidget *other(const PtzBridge::Found &f)
	{
		auto *w = new QWidget;
		auto *row = new QHBoxLayout(w);
		row->setContentsMargins(0, 0, 0, 0);
		auto *name = new QLabel(f.name.isEmpty() ? f.address : f.address + QStringLiteral("  ") + f.name, w);
		name->setTextFormat(Qt::PlainText); // comes from the network
		row->addWidget(name, 1);
		auto *add = new QPushButton(tr("Add"), w);
		add->setAutoDefault(false);
		connect(add, &QPushButton::clicked, this,
			[this, a = f.address] { done([this, a](QString *e) { return bridge->add(a, e); }); });
		row->addWidget(add);
		return w;
	}

	QWidget *card(const PtzBridge::Camera &c)
	{
		auto *frame = new QFrame;
		frame->setObjectName(QStringLiteral("ptzBridgeCard"));
		frame->setStyleSheet(QStringLiteral("QFrame#ptzBridgeCard { background: #2A2E37; border: 1px solid #3A4150; border-radius: 6px; }"
						    "QFrame#ptzBridgeCard QLabel { background: transparent; }"));
		auto *l = new QVBoxLayout(frame);
		l->setContentsMargins(12, 10, 12, 10);
		l->setSpacing(8);

		auto *row = new QHBoxLayout;
		auto *number = new QSpinBox(frame);
		number->setRange(1, 99);
		number->setValue(c.number);
		number->setKeyboardTracking(false);
		auto *name = new QLineEdit(c.name, frame);
		name->setMaxLength(60);
		auto portBox = [frame](int value) {
			auto *box = new QSpinBox(frame);
			box->setRange(0, 65535);
			box->setSpecialValueText(tr("off"));
			box->setValue(value);
			box->setKeyboardTracking(false);
			box->setMinimumWidth(90);
			return box;
		};
		auto *srt = portBox(c.srtPort);
		auto *video = portBox(c.videoPort);
		auto *webRtc = portBox(c.webRtcPort);
		auto *password = new QLineEdit(c.srtPassword, frame);
		password->setMaxLength(79);
		password->setPlaceholderText(tr("no password"));
		password->setMaximumWidth(170);
		auto *remove = new QPushButton(tr("Remove"), frame);
		remove->setAutoDefault(false);
		row->addWidget(number);
		row->addWidget(name, 1);
		row->addWidget(remove);
		l->addLayout(row);
		auto *ports = new QHBoxLayout; // as set in the camera
		ports->addWidget(new QLabel(tr("SRT port:"), frame));
		ports->addWidget(srt);
		ports->addWidget(new QLabel(tr("SRT password:"), frame));
		ports->addWidget(password);
		ports->addSpacing(12);
		ports->addWidget(new QLabel(tr("Web page's video:"), frame));
		ports->addWidget(video);
		ports->addWidget(new QLabel(tr("WebRTC:"), frame));
		ports->addWidget(webRtc);
		ports->addStretch(1);
		l->addLayout(ports);
		int f = 0;
		for (QWidget *field : std::initializer_list<QWidget *>{number, name, remove, srt, password, video, webRtc})
			field->setObjectName(QStringLiteral("ptzBridge%1.%2").arg(c.number).arg(f++));
		auto apply = [this, was = c, number, name, srt, password, video, webRtc] {
			for (QWidget *field : std::initializer_list<QWidget *>{number, name, srt, password, video, webRtc})
				editor(field)->setModified(false);
			PtzBridge::Camera n = was;
			n.number = number->value();
			n.name = name->text();
			n.srtPort = srt->value();
			n.srtPassword = password->text();
			n.videoPort = video->value();
			n.webRtcPort = webRtc->value();
			if (n.number != was.number || n.name != was.name || n.srtPort != was.srtPort || n.srtPassword != was.srtPassword ||
			    n.videoPort != was.videoPort || n.webRtcPort != was.webRtcPort)
				done([this, &was, &n](QString *e) { return bridge->update(was.number, n, e); });
		};
		connect(number, &QSpinBox::editingFinished, this, apply);
		connect(name, &QLineEdit::editingFinished, this, apply);
		for (QSpinBox *box : {srt, video, webRtc})
			connect(box, &QSpinBox::editingFinished, this, apply);
		connect(password, &QLineEdit::editingFinished, this, apply);
		connect(remove, &QPushButton::clicked, this, [this, n = c.number] { bridge->remove(n); });

		auto *state = new QLabel(c.address.isEmpty() ? tr("Not found on this network")
					 : c.online()        ? tr("Answering: %1").arg(c.address)
							     : tr("No answer lately: %1").arg(c.address),
					 frame);
		state->setStyleSheet(c.online() ? QStringLiteral("color: #4CC38A;") : QStringLiteral("color: #F0A040;"));
		l->addWidget(state);

		auto *grid = new QGridLayout;
		grid->setHorizontalSpacing(18);
		grid->setVerticalSpacing(4);
		grid->setColumnStretch(1, 1);
		int i = 0;
		for (const PtzBridge::Line &line : bridge->lines(c)) {
			grid->addWidget(new QLabel(line.service, frame), i, 0);
			auto *where = new QLabel(line.failed ? tr("%1 (port taken on this computer)").arg(line.address) : line.address, frame);
			where->setTextFormat(Qt::PlainText);
			where->setTextInteractionFlags(Qt::TextSelectableByMouse);
			if (line.failed)
				where->setStyleSheet(QStringLiteral("color: #F0A040;"));
			grid->addWidget(where, i++, 1);
		}
		l->addLayout(grid);
		return frame;
	}

	PtzBridge *bridge;
	QCheckBox *enabled;
	QLabel *needs, *status, *error;
	QPushButton *searchButton, *addButton;
	QLineEdit *address;
	QWidget *content;
	QVBoxLayout *cards;
	QStringList shown;
};

} // namespace

QWidget *SettingsDialog::ptzBridgePage()
{
	::PtzBridge *bridge = ::PtzBridge::instance(); // none in a bare test
	return bridge ? static_cast<QWidget *>(new PtzBridgePage(bridge)) : new QWidget(this);
}

#include "SettingsPtzBridge.moc"
