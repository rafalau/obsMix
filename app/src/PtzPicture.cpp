#include "PtzPicture.hpp"

#include <QObject>

#include <algorithm>

namespace PtzPicture {

const QVector<Setting> &settings()
{
	using S = Setting;
	static const QVector<Setting> list = [] {
		QVector<Setting> l;
		auto choice = [&](const char *group, const QString &name, int command, QStringList names, QVector<int> codes) {
			S s;
			s.group = QString::fromLatin1(group);
			s.name = name;
			s.kind = S::Choice;
			s.command = command;
			s.choices = std::move(names);
			s.codes = std::move(codes);
			l.push_back(s);
		};
		auto toggle = [&](const char *group, const QString &name, int command) {
			S s;
			s.group = QString::fromLatin1(group);
			s.name = name;
			s.kind = S::Toggle;
			s.command = command;
			l.push_back(s);
		};
		auto value = [&](const char *group, const QString &name, int command, int min, int max, int digits, QStringList needs = {}) {
			S s;
			s.group = QString::fromLatin1(group);
			s.name = name;
			s.kind = S::Value;
			s.command = command;
			s.min = min;
			s.max = max;
			s.digits = digits;
			s.needs = std::move(needs);
			l.push_back(s);
		};
		const QString ae = QObject::tr("Exposure mode");
		// Exposure (CAM_AE 39; Shutter 4A, Iris 4B, Gain 4C, Bright 4D, ExpComp 3E / 4E, BackLight 33, WD 3D)
		choice("Exposure", ae, 0x39, {QObject::tr("Auto"), QObject::tr("Manual"), QObject::tr("Shutter priority"),
					      QObject::tr("Iris priority"), QObject::tr("Bright")},
		       {0x00, 0x03, 0x0A, 0x0B, 0x0D});
		value("Exposure", QObject::tr("Shutter"), 0x4A, 0, 21, 2, {ae, QObject::tr("Manual"), QObject::tr("Shutter priority")});
		value("Exposure", QObject::tr("Iris"), 0x4B, 0, 17, 2, {ae, QObject::tr("Manual"), QObject::tr("Iris priority")});
		value("Exposure", QObject::tr("Gain"), 0x4C, 0, 15, 2, {ae, QObject::tr("Manual")});
		value("Exposure", QObject::tr("Bright"), 0x4D, 0, 31, 2, {ae, QObject::tr("Bright")});
		toggle("Exposure", QObject::tr("Exposure compensation"), 0x3E);
		value("Exposure", QObject::tr("Compensation level"), 0x4E, 0, 14, 2);
		toggle("Exposure", QObject::tr("Backlight"), 0x33);
		toggle("Exposure", QObject::tr("Wide dynamic range (WDR)"), 0x3D);
		// Colour (CAM_WB 35, One Push trigger 10 05, R gain 43, B gain 44, colour gain 49, hue 4F)
		const QString wb = QObject::tr("White balance");
		choice("Colour", wb, 0x35, {QObject::tr("Auto"), QObject::tr("Indoor"), QObject::tr("Outdoor"), QObject::tr("One push"),
					    QObject::tr("Auto tracking (ATW)"), QObject::tr("Manual")},
		       {0x00, 0x01, 0x02, 0x03, 0x04, 0x05});
		{
			S s;
			s.group = QStringLiteral("Colour");
			s.name = QObject::tr("One push: set white now");
			s.kind = S::Button;
			s.command = 0x10;
			s.hasInquiry = false;
			s.needs = {wb, QObject::tr("One push")};
			l.push_back(s);
		}
		value("Colour", QObject::tr("Red"), 0x43, 0, 255, 2, {wb, QObject::tr("Manual")});
		value("Colour", QObject::tr("Blue"), 0x44, 0, 255, 2, {wb, QObject::tr("Manual")});
		value("Colour", QObject::tr("Saturation"), 0x49, 0, 14, 1);
		value("Colour", QObject::tr("Hue"), 0x4F, 0, 14, 1);
		// Focus (CAM_Focus mode 38, One Push AF 18 01, direct position 48, AF sensitivity 58, AF mode 57)
		const QString fm = QObject::tr("Focus mode");
		choice("Focus", fm, 0x38, {QObject::tr("Auto"), QObject::tr("Manual")}, {0x02, 0x03});
		{
			S s;
			s.group = QStringLiteral("Focus");
			s.name = QObject::tr("One push: focus now");
			s.kind = S::Button;
			s.command = 0x18;
			s.buttonByte = 0x01;
			s.hasInquiry = false;
			s.needs = {fm, QObject::tr("Manual")};
			l.push_back(s);
		}
		value("Focus", QObject::tr("Focus position"), 0x48, 0, 0xFFFF, 4, {fm, QObject::tr("Manual")});
		choice("Focus", QObject::tr("AF sensitivity"), 0x58, {QObject::tr("Normal"), QObject::tr("Low")}, {0x02, 0x03});
		l.back().needs = {fm, QObject::tr("Auto")};
		choice("Focus", QObject::tr("AF mode"), 0x57, {QObject::tr("Normal"), QObject::tr("Interval"), QObject::tr("Zoom trigger")},
		       {0x00, 0x01, 0x02});
		l.back().needs = {fm, QObject::tr("Auto")};
		// Picture (aperture 42, noise reduction 53, mirror 61, flip 66)
		value("Picture", QObject::tr("Sharpness"), 0x42, 0, 15, 2);
		value("Picture", QObject::tr("Noise reduction"), 0x53, 0, 5, 0);
		toggle("Picture", QObject::tr("Mirror"), 0x61);
		toggle("Picture", QObject::tr("Flip"), 0x66);
		return l;
	}();
	return list;
}

QByteArray commandFor(const Setting &s, int value)
{
	QByteArray m;
	m.append(char(0x81));
	m.append(char(0x01));
	m.append(char(0x04));
	m.append(char(s.command));
	switch (s.kind) {
	case Setting::Button:
		m.append(char(s.buttonByte)); // One Push WB 81 01 04 10 05, One Push AF 81 01 04 18 01
		break;
	case Setting::Toggle:
		m.append(char(value ? 0x02 : 0x03));
		break;
	case Setting::Choice:
		m.append(char(s.codes.value(value, 0) & 0x0F));
		break;
	case Setting::Value:
		if (s.digits == 0) {
			m.append(char(value & 0x0F)); // one byte: 0p
		} else if (s.digits == 4) {
			for (int shift : {12, 8, 4, 0}) // "0p 0q 0r 0s"
				m.append(char((value >> shift) & 0x0F));
		} else {
			// Four bytes "00 00 0p 0q" (or "00 00 00 0p"): the value's nibbles at the end.
			m.append(char(0x00));
			m.append(char(0x00));
			m.append(char(s.digits == 2 ? (value >> 4) & 0x0F : 0x00));
			m.append(char(value & 0x0F));
		}
		break;
	}
	m.append(char(0xFF));
	return m;
}

QByteArray inquiryFor(const Setting &s)
{
	if (!s.hasInquiry)
		return {};
	QByteArray m;
	m.append(char(0x81));
	m.append(char(0x09));
	m.append(char(0x04));
	m.append(char(s.command));
	m.append(char(0xFF));
	return m;
}

int valueFrom(const Setting &s, const QByteArray &reply)
{
	// 90 50 [data] FF
	if (reply.size() < 4 || uchar(reply[0]) != 0x90 || uchar(reply[1]) != 0x50)
		return -1;
	const QByteArray data = reply.mid(2, reply.size() - 3);
	if (data.isEmpty())
		return -1;
	switch (s.kind) {
	case Setting::Toggle:
		return uchar(data[0]) == 0x02 ? 1 : uchar(data[0]) == 0x03 ? 0 : -1;
	case Setting::Choice:
		return s.codes.indexOf(uchar(data[0]) & 0x0F);
	case Setting::Value: {
		if (s.digits == 0)
			return uchar(data[0]) & 0x0F;
		// The last four, two (or one) nibbles of "0p 0q 0r 0s".
		const int n = int(data.size());
		if (s.digits == 4) {
			int v = 0;
			for (int i = std::max(0, n - 4); i < n; i++)
				v = (v << 4) | (uchar(data[i]) & 0x0F);
			return v;
		}
		const int low = uchar(data[n - 1]) & 0x0F;
		const int high = n >= 2 ? uchar(data[n - 2]) & 0x0F : 0;
		return s.digits == 2 ? (high << 4) | low : low;
	}
	default:
		return -1;
	}
}

} // namespace PtzPicture
