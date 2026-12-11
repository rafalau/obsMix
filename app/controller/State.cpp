#include "State.hpp"

#include <QXmlStreamReader>

QString ControllerInput::text(const QString &field) const
{
	const QString full = field.contains(QLatin1Char('.')) ? field : field + QStringLiteral(".Text");
	for (const auto &[name, value] : texts)
		if (name.compare(full, Qt::CaseInsensitive) == 0 || name.compare(field, Qt::CaseInsensitive) == 0)
			return value;
	return {};
}

static bool isTrue(const QStringView v)
{
	return v.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
}

bool ControllerState::parse(const QByteArray &xml)
{
	ControllerState s;
	QXmlStreamReader r(xml);
	ControllerInput *in = nullptr;
	QString element; // the simple element being read (<preview>, <active>...)
	while (!r.atEnd()) {
		switch (r.readNext()) {
		case QXmlStreamReader::StartElement: {
			const QStringView name = r.name();
			const QXmlStreamAttributes a = r.attributes();
			if (name == QLatin1String("input") && !in) {
				s.inputs.append(ControllerInput());
				in = &s.inputs.last();
				in->key = a.value(QLatin1String("key")).toString();
				in->number = a.value(QLatin1String("number")).toString();
				in->title = a.value(QLatin1String("title")).toString();
				in->type = a.value(QLatin1String("type")).toString();
				in->state = a.value(QLatin1String("state")).toString();
				in->hidden = isTrue(a.value(QLatin1String("hidden")));
				in->hasAudio = a.hasAttribute(QLatin1String("volume"));
				in->muted = isTrue(a.value(QLatin1String("muted")));
				in->loop = isTrue(a.value(QLatin1String("loop")));
				in->autoPlayNext = isTrue(a.value(QLatin1String("autoPlayNext")));
				in->volume = a.value(QLatin1String("volume")).toInt();
				in->selectedIndex = a.value(QLatin1String("selectedIndex")).toInt();
				in->position = a.value(QLatin1String("position")).toLongLong();
				in->duration = a.value(QLatin1String("duration")).toLongLong();
			}
			else if (in && name == QLatin1String("text"))
				in->texts.append({a.value(QLatin1String("name")).toString(), r.readElementText()});
			else if (in && name == QLatin1String("item"))
				in->listItems.append(r.readElementText());
			else if (!in && name == QLatin1String("overlay"))
				s.overlays.append(r.readElementText());
			else if (!in && name == QLatin1String("master")) {
				s.masterVolume = a.value(QLatin1String("volume")).toInt();
				s.masterMuted = isTrue(a.value(QLatin1String("muted")));
			}
			else if (!in)
				element = name.toString();
			break;
		}
		case QXmlStreamReader::EndElement:
			if (in && r.name() == QLatin1String("input"))
				in = nullptr;
			element.clear();
			break;
		case QXmlStreamReader::Characters: {
			if (in || element.isEmpty())
				break;
			const QString t = r.text().toString();
			if (element == QLatin1String("preview"))
				s.preview = t;
			else if (element == QLatin1String("active"))
				s.active = t;
			else if (element == QLatin1String("recording"))
				s.recording = isTrue(t);
			else if (element == QLatin1String("streaming"))
				s.streaming = isTrue(t);
			else if (element == QLatin1String("fadeToBlack"))
				s.fadeToBlack = isTrue(t);
			else if (element == QLatin1String("fullscreen"))
				s.fullscreen = isTrue(t);
			break;
		}
		default:
			break;
		}
	}
	if (r.hasError() || (s.inputs.isEmpty() && s.preview.isEmpty() && s.active.isEmpty()))
		return false;
	*this = std::move(s);
	return true;
}

const ControllerInput *ControllerState::find(const QString &key, const QString &title) const
{
	if (key.startsWith(QLatin1Char('#'))) {
		for (const ControllerInput &in : inputs)
			if (in.number == key.mid(1))
				return &in;
		return nullptr;
	}
	if (!key.isEmpty())
		for (const ControllerInput &in : inputs)
			if (in.key == key)
				return &in;
	if (!title.isEmpty())
		for (const ControllerInput &in : inputs)
			if (in.title == title)
				return &in;
	return nullptr;
}

int ControllerState::tally(const ControllerInput *in) const
{
	if (!in)
		return 0;
	if (in->number == active || overlays.contains(in->number))
		return 2;
	return in->number == preview ? 1 : 0;
}
