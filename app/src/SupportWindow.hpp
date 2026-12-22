#pragma once

class QWidget;

// Support obsMix (? menu, Settings > About): PIX as a QR code and copy-and-paste code, and a PayPal link. Both come
// with the update manifest (Updater, "support"), kept in the settings, and with the installer (support.json next to
// obsmix.exe) for before the first one: nothing personal in the code, and changing them needs no new version.
namespace SupportWindow {
bool available(); // something to show: the manifest brought a PIX code or a PayPal link
void show(QWidget *parent);
} // namespace SupportWindow
