#include "Midi.hpp"

#include <RtMidi.h>

#include <util/base.h>

#include <QPointer>

struct MidiInput::Port {
	QString name;
	std::unique_ptr<RtMidiIn> in;
	QPointer<MidiInput> owner;
};

namespace {

// RtMidi's thread: parse, then hand over to the UI thread.
void onMidi(double, std::vector<unsigned char> *bytes, void *userData)
{
	auto *port = static_cast<MidiInput::Port *>(userData);
	if (!bytes || bytes->size() < 3 || !port)
		return;
	const int status = (*bytes)[0] & 0xF0, channel = ((*bytes)[0] & 0x0F) + 1;
	const int number = (*bytes)[1] & 0x7F, value = (*bytes)[2] & 0x7F;
	MidiInput::Message m;
	if (status == 0x90 || status == 0x80) // a note off (or a note on at velocity 0) comes with value 0
		m = {port->name, MidiInput::Message::Note, channel, number, status == 0x80 ? 0 : value};
	else if (status == 0xB0)
		m = {port->name, MidiInput::Message::Control, channel, number, value};
	else
		return; // pitch bend, clock...: not used
	QPointer<MidiInput> owner = port->owner;
	QMetaObject::invokeMethod(
		owner.data(),
		[owner, m] {
			if (owner)
				emit owner->message(m);
		},
		Qt::QueuedConnection);
}

std::unique_ptr<RtMidiIn> newInput()
{
	try {
		return std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, "obsMix");
	} catch (const RtMidiError &e) {
		blog(LOG_WARNING, "[obsMix MIDI] %s", e.getMessage().c_str());
		return nullptr;
	}
}

} // namespace

MidiInput::MidiInput(QObject *parent) : QObject(parent)
{
	qRegisterMetaType<MidiInput::Message>();
	timer.setInterval(3000);
	connect(&timer, &QTimer::timeout, this, &MidiInput::sync);
}

MidiInput::~MidiInput()
{
	for (auto &p : open)
		if (p->in)
			p->in->closePort();
}

QStringList MidiInput::ports() const
{
	QStringList names;
	std::unique_ptr<RtMidiIn> probe = newInput();
	if (!probe)
		return names;
	const unsigned count = probe->getPortCount();
	for (unsigned i = 0; i < count; i++)
		names << QString::fromStdString(probe->getPortName(i));
	return names;
}

void MidiInput::setWanted(const QSet<QString> &ports)
{
	wanted = ports;
	sync();
}

void MidiInput::setListenAll(bool all)
{
	listenAll = all;
	sync();
}

void MidiInput::sync()
{
	const QStringList present = ports();
	auto want = [&](const QString &name) { return listenAll || wanted.contains(name); };
	// Close what is no longer wanted or gone.
	for (auto it = open.begin(); it != open.end();) {
		if (!want((*it)->name) || !present.contains((*it)->name)) {
			(*it)->in->closePort();
			blog(LOG_INFO, "[obsMix MIDI] closed '%s'", (*it)->name.toUtf8().constData());
			it = open.erase(it);
		} else {
			++it;
		}
	}
	// Open what is wanted and present.
	for (int i = 0; i < present.size(); i++) {
		const QString &name = present[i];
		if (!want(name))
			continue;
		bool isOpen = false;
		for (const auto &p : open)
			isOpen = isOpen || p->name == name;
		if (isOpen)
			continue;
		auto port = std::make_unique<Port>();
		port->name = name;
		port->owner = this;
		port->in = newInput();
		if (!port->in)
			continue;
		try {
			port->in->setCallback(onMidi, port.get());
			port->in->ignoreTypes(true, true, true); // no sysex, timing, active sensing
			port->in->openPort(unsigned(i), "obsMix");
			blog(LOG_INFO, "[obsMix MIDI] listening to '%s'", name.toUtf8().constData());
			busy.remove(name);
			open.push_back(std::move(port));
		} catch (const RtMidiError &e) {
			// Open in another program (Windows lets only one): left for it, tried again later.
			if (!busy.contains(name))
				blog(LOG_WARNING, "[obsMix MIDI] '%s': %s", name.toUtf8().constData(), e.getMessage().c_str());
			busy.insert(name);
		}
	}
	// Keep looking for controllers plugged in later while something is wanted.
	if (listenAll || !wanted.isEmpty())
		timer.start();
	else
		timer.stop();
}
