// --selftest: scripts (docs/40): += / -= keep how a number is written; a script sets a title, waits and goes on;
// errors say their line; an endless loop is stopped and loses no frame; they come back with the project.

#include "SelfTest.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "NumberText.hpp"
#include "Scripts.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>

#include <memory>

void SelfTest::addScriptChecks()
{
	add(0, [this] {
		const struct {
			QString text, change, want;
		} cases[] = {
			{"100", "+=10", "110"},
			{"", "+=10", "10"},
			{"R$ 1.500,00", "+=500", "R$ 2.000,00"},
			{"R$ 900", "+=500", "R$ 1.400"},
			{"900,00", "+=500", "1.400,00"},
			{"1.500", "-=600", "900"},
			{"$1,250.50", "-=50", "$1,200.50"},
			{"1500", "+=1000", "2500"},
			{"2.5", "+=0.25", "2.75"},
			{"R$ 1.000.000", "+=1.000", "R$ 1.001.000"},
			{"Lote 009", "+=1", "Lote 010"},
			{"5", "-=8", "-3"},
			{"-3", "+=5", "2"},
			{"Lot-5 of 9", "+=1", "Lot-6 of 9"},
		};
		QStringList wrong;
		for (const auto &c : cases) {
			QString got, error;
			if (!NumberText::apply(c.text, c.change, &got, &error) || got != c.want)
				wrong << QStringLiteral("'%1' %2 -> '%3' %4").arg(c.text, c.change, got, error);
		}
		QString got, error;
		const bool refuses = !NumberText::apply("no number", "+=1", &got, &error) && !NumberText::apply("10", "+=abc", &got, &error);
		check(QStringLiteral("scripts: += / -= mantem o formato do numero"), wrong.isEmpty() && refuses, wrong.join(QStringLiteral("; ")));
	});

	struct State {
		QVector<Script> saved;
		Input *title = nullptr, *a = nullptr, *b = nullptr;
		QStringList failures;
		uint32_t lag = 0;
		int spins = 0;
		QMetaObject::Connection failed;
	};
	auto st = std::make_shared<State>();
	auto text = [this, st] {
		QString t;
		ApiFunctions::titleText(engine, st->title ? st->title->key : QString(), QStringLiteral("Value"), &t);
		return t;
	};
	auto said = [] {
		QStringList all;
		for (const ScriptConsole::Line &line : Scripts::instance()->console())
			all << (line.error ? QStringLiteral("!") : QString()) + line.text.section(QStringLiteral(": "), 1);
		return all;
	};
	add(0, [this, st] {
		Scripts *s = Scripts::instance();
		st->saved = s->list();
		st->a = engine->addColourInput(Qt::red, QStringLiteral("script A"));
		st->b = engine->addColourInput(Qt::blue, QStringLiteral("script B"));
		st->title = engine->addTitleInput(QCoreApplication::applicationDirPath() + QStringLiteral("/none.obstitle"));
		engine->setTitleValue(st->title, QStringLiteral("Value.Text"), QStringLiteral("R$ 1.500,00"));
		engine->setPreview(st->a);
		st->failed = connect(s, &Scripts::failed, this, [st](const QString &name, const QString &, int line) {
			st->failures << QStringLiteral("%1:%2").arg(name).arg(line);
		});
		s->clearConsole();
		s->setList({{"bid", QStringLiteral("const t = Input.Find('%1');\n"
						   "SetText(t, 'Value', '+=500');\n"
						   "Sleep(600);\n"
						   "API.Function('SetText', {Input: t, SelectedName: 'Value.Text', Value: '+=500'});\n"
						   "console.log(t.Text('Value'), API.XML().includes('<inputs>'), Input.Preview.Name);\n"
						   "API.Function('PreviewInput', 'script B');")
					   .arg(st->title->key)},
			    {"syntax", QStringLiteral("let a = 1;\nlet = ;\n")},
			    {"throws", QStringLiteral("let a = 1;\n\nnope(a);\n")},
			    {"goes on", QStringLiteral("const ok = API.Function('PreviewInput', 'no such input');\nconsole.log('after', ok);")},
			    {"spin", QStringLiteral("try { while (true) {} } catch (e) { while (true) {} }")},
			    {"flood", QStringLiteral("while (true) { API.Function('PreviewInput', 'script B'); console.log('x'); }")},
			    {"sleeper", QStringLiteral("Sleep(3600000);")}});
		QString error;
		ApiFunctions::run(engine, QStringLiteral("ScriptStart"), {{"Value", "bid"}});
		const bool twice = s->start(QStringLiteral("bid"), &error);
		check(QStringLiteral("scripts: um script rodando nao comeca de novo"), !twice && s->isRunning(QStringLiteral("bid")), error);
	});
	add(350, [st, text, this] { st->failures << text() + (engine->preview() == st->a ? QString() : QStringLiteral(" early")); });
	add(700, [st, text, said, this] {
		const QString half = st->failures.isEmpty() ? QString() : st->failures.takeFirst();
		check(QStringLiteral("scripts: SetText soma, Sleep espera, le o texto e o estado, muda o Preview"),
		      half == QLatin1String("R$ 2.000,00") && text() == QLatin1String("R$ 2.500,00") && engine->preview() == st->b &&
			      said().contains(QStringLiteral("R$ 2.500,00 true script A")) && !Scripts::instance()->isRunning(QStringLiteral("bid")),
		      QStringLiteral("half way '%1', end '%2', said: %3").arg(half, text(), said().join(QStringLiteral(" | "))));
		Scripts::instance()->clearConsole();
		QString error;
		for (const char *name : {"syntax", "throws", "goes on"})
			Scripts::instance()->start(QString::fromLatin1(name), &error);
	});
	add(700, [st, said, this] {
		const QStringList lines = said();
		check(QStringLiteral("scripts: erro diz a linha; funcao que falha avisa e o script segue"),
		      st->failures.contains(QStringLiteral("syntax:2")) && st->failures.contains(QStringLiteral("throws:3")) &&
			      st->failures.size() == 2 && lines.contains(QStringLiteral("after false")) &&
			      !lines.filter(QStringLiteral("!line 1: PreviewInput")).isEmpty(),
		      st->failures.join(QStringLiteral(", ")) + QStringLiteral(" | ") + lines.join(QStringLiteral(" | ")));
		st->lag = engine->frameStats().renderLagged;
		QString error;
		for (const char *name : {"spin", "flood", "sleeper"})
			Scripts::instance()->start(QString::fromLatin1(name), &error);
		Scripts::instance()->startDynamic(QStringLiteral("while (true) Sleep(10);"), &error);
	});
	// The interface still answers while they run.
	for (int i = 0; i < 20; i++)
		add(100, [st] { st->spins++; });
	add(0, [st, this] {
		Scripts *s = Scripts::instance();
		const bool all = s->isRunning("spin") && s->isRunning("flood") && s->isRunning("sleeper");
		const uint32_t lagged = engine->frameStats().renderLagged - st->lag;
		QElapsedTimer t;
		t.start();
		ApiFunctions::run(engine, QStringLiteral("ScriptStopAll"), {});
		const qint64 ms = t.elapsed();
		st->failures = {QStringLiteral("%1 %2 %3").arg(all).arg(lagged).arg(ms)};
	});
	add(300, [st, this] {
		Scripts *s = Scripts::instance();
		const bool ended = !s->isRunning("spin") && !s->isRunning("flood") && !s->isRunning("sleeper");
		check(QStringLiteral("scripts: laco sem fim para na hora e nao perde quadros"),
		      ended && st->spins == 20 && st->failures.value(0).startsWith(QLatin1String("1 0 ")),
		      QStringLiteral("all ran / lagged / ms to ask the stop: %1; ended %2").arg(st->failures.value(0)).arg(ended));
		const QJsonArray json = s->toJson();
		s->fromJson({});
		const bool empty = s->list().isEmpty();
		s->fromJson(json);
		check(QStringLiteral("scripts: voltam com o projeto"), empty && s->list().size() == 7 && s->list()[0].name == QLatin1String("bid"), QString());
		disconnect(st->failed);
		s->setList(st->saved);
		s->clearConsole();
		for (Input *in : {st->title, st->a, st->b})
			if (in)
				engine->removeInput(in);
	});
}
