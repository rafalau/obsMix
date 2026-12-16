// --selftest: the extra windows (AppWindow, docs/13): one at a time, in the same place, a window of its own (taskbar
// button, minimised and brought back), the main window stays free, and closing an input closes its settings, a question open in them included.

#include "SelfTest.hpp"

#include "AppWindow.hpp"
#include "AudioMixer.hpp"
#include "CallManager.hpp"
#include "Engine.hpp"
#include "MainWindow.hpp"
#include "SettingsDialog.hpp"

#include <QApplication>
#include <QDialog>
#include <QMouseEvent>
#include <QPoint>
#include <QPointer>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <memory>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

bool ownWindow(QWidget *w)
{
	if (!w->windowHandle() || w->windowHandle()->transientParent())
		return false;
#ifdef _WIN32
	return !GetWindow(reinterpret_cast<HWND>(w->winId()), GW_OWNER);
#else
	return true;
#endif
}

} // namespace

void SelfTest::addWindowChecks()
{
	struct State {
		MainWindow *main = nullptr;
		Input *input = nullptr;
		QPointer<QWidget> call;
		QPointer<QDialog> settings, inputSettings;
		QPoint where;
		bool own = false, free = false, minimised = false, back = false, replaced = false, samePlace = false;
		bool questionFree = false, questionGone = false;
	};
	auto st = std::make_shared<State>();
	// A double click on a volume fader never takes it up (it used to go to 100 %).
	add(0, [this] {
		FaderMeter fader;
		fader.resize(46, 212);
		fader.setValue(0.3f);
		float loudest = 0.0f;
		connect(&fader, &FaderMeter::valueChanged, &fader, [&loudest](float v) { loudest = std::max(loudest, v); });
		const QPointF cap(23, 205 - 0.3 * 200);
		for (QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease}) {
			QMouseEvent click(type, cap, fader.mapToGlobal(cap), Qt::LeftButton,
					  type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(&fader, &click);
		}
		check(QStringLiteral("mixer: duplo clique no volume nao sobe para 100 %"), fader.value() < 0.35f && loudest < 0.35f,
		      QStringLiteral("at 30 %, after a double click on its cap %1 %, loudest sent %2 %")
			      .arg(qRound(fader.value() * 100)).arg(qRound(loudest * 100)));
	});
	add(0, [this, st] {
		for (QWidget *w : QApplication::topLevelWidgets())
			if (auto *m = qobject_cast<MainWindow *>(w))
				st->main = m;
		st->input = engine->addColourInput(QColor(Qt::red), QStringLiteral("selftest windows"));
		if (!st->main || !st->input)
			return;
		CallManager::showFor(engine, nullptr, st->main);
		st->call = st->main->findChild<CallManager *>();
	});
	add(600, [st] {
		if (!st->call)
			return;
		st->own = ownWindow(st->call);
		st->free = !QApplication::activeModalWidget();
		st->call->showMinimized();
	});
	add(600, [this, st] {
		if (!st->call)
			return;
		st->minimised = st->call->isMinimized();
		CallManager::showFor(engine, nullptr, st->main);
	});
	add(600, [st] {
		if (!st->call)
			return;
		st->back = st->call->isVisible() && !st->call->isMinimized();
		st->call->move(st->call->pos() + QPoint(60, 30)); // the operator puts it elsewhere
		st->where = st->call->geometry().center();
		st->main->showSettings(SettingsDialog::Display);
		st->settings = AppWindow::find(st->main, QStringLiteral("settings"));
	});
	add(600, [this, st] {
		const QPoint off = st->settings ? st->settings->geometry().center() - st->where : QPoint(9999, 9999);
		st->samePlace = off.manhattanLength() < 10;
		st->replaced = st->settings && st->settings->isVisible() && !st->call;
		if (st->main && st->input) {
			st->main->showInputSettings(st->input);
			st->inputSettings = AppWindow::find(st->main, QStringLiteral("inputSettings%1").arg(st->input->id));
		}
		check(QStringLiteral("janelas: minimiza e volta, a principal fica livre"), st->own && st->free && st->minimised && st->back,
		      QStringLiteral("own window %1, main free %2, minimised %3, back %4")
			      .arg(st->own)
			      .arg(st->free)
			      .arg(st->minimised)
			      .arg(st->back));
		check(QStringLiteral("janelas: uma so, a outra abre no lugar dela"), st->replaced && st->samePlace,
		      QStringLiteral("replaced %1, %2,%3 px from the last one").arg(st->replaced).arg(off.x()).arg(off.y()));
	});
	add(600, [this, st] {
		if (!st->inputSettings)
			return;
		// A question open in Input Settings (on the stack, as they all are) while its input is closed.
		QTimer::singleShot(300, this, [this, st] {
			QWidget *question = QApplication::activeModalWidget();
			st->questionFree = question && question->windowModality() == Qt::WindowModal;
			engine->removeInput(st->input);
		});
		QDialog question(st->inputSettings);
		question.setWindowModality(Qt::WindowModal);
		st->questionGone = question.exec() == QDialog::Rejected && st->inputSettings; // not deleted under it
	});
	add(600, [this, st] {
		check(QStringLiteral("janelas: fechar o input fecha a configuracao dele, com uma pergunta aberta"),
		      st->questionFree && st->questionGone && !st->inputSettings && !st->settings,
		      QStringLiteral("question %1, answered %2, windows deleted %3")
			      .arg(st->questionFree)
			      .arg(st->questionGone)
			      .arg(!st->inputSettings && !st->settings));
	});
}
