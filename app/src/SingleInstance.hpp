#pragma once

#include <QStringList>

#include <functional>

class QObject;

// obsMix runs once (2026-11-21: "não faz sentido abrir o mesmo app várias vezes... tanto ele como
// o app de título"). The first obsMix holds a lock from its very start and listens on a local
// channel; a second launch hands its command line to it (bring the window up, --designer[=file],
// files to add) and quits.
namespace SingleInstance {

// True: this is the only obsMix, go on. False: another one is running (it got `args`, or it does
// not answer and the operator was told): quit now.
bool claim(const QStringList &args);

// The running obsMix: `handler` gets each later launch's command line (on the UI thread).
void listen(QObject *parent, std::function<void(const QStringList &)> handler);

} // namespace SingleInstance
