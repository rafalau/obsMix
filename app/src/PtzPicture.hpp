#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

// A PTZ camera's picture settings (Input Settings > PTZ Picture, docs/26), in the standard VISCA
// "CAM_" commands most IP PTZ cameras understand (Sony, PTZOptics, Lumens, many others):
// exposure, colour, sharpness, noise reduction... Each one can be read back from the camera
// (inquiry), so the page shows how the camera is now. Ranges are the common ones; a camera that
// does not know a setting answers with an error and the page leaves it out.
namespace PtzPicture {

struct Setting {
	enum Kind { Choice, Toggle, Value, Button };
	QString group;  // "Exposure", "Colour", "Focus", "Picture"
	QString name;
	Kind kind = Value;
	QStringList choices;   // Choice: the names, in order of `codes`
	QVector<int> codes;    // Choice: the VISCA value of each
	int min = 0, max = 0;  // Value
	int command = 0;       // the "81 01 04 xx" byte
	int digits = 2;        // Value: nibbles sent ("0p 0q 0r 0s" = 4, "00 00 0p 0q" = 2, "00 00 00 0p" = 1, "0p" = 0)
	int buttonByte = 0x05; // Button: the byte after the command (One Push WB 10 05, One Push AF 18 01)
	bool hasInquiry = true;
	QStringList needs;     // shown only when the setting named first is one of the rest (e.g. Iris: AE mode Manual / Iris priority)
};

const QVector<Setting> &settings();

// The command that sets `s` to `value` (Choice: its index; Toggle: 0 / 1; Button: ignored).
QByteArray commandFor(const Setting &s, int value);
// The inquiry for `s`, and its answer turned back into the page's value (-1: no answer / unknown).
QByteArray inquiryFor(const Setting &s);
int valueFrom(const Setting &s, const QByteArray &reply);

} // namespace PtzPicture
