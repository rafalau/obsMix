#include "ScriptsPanel.hpp"

#include "ScriptEditor.hpp"
#include "Scripts.hpp"
#include "Widgets.hpp"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace {

const char *Example = R"(// Adds 500 to the bid and shows it for 5 seconds.
SetText("My Title", "Value", "+=500");
OverlayIn(1, "My Title");
Sleep(5000);
OverlayOut(1);
)";

const char *Help = QT_TRANSLATE_NOOP(
	"ScriptsPanel", "API.Function(\"Fade\", {Input: 2, Duration: 1000})   SetText(input, field, value)   GetText(input, field)   "
			"OverlayIn(1, input)   OverlayOut(1)   Input.Find(\"name\").State   Sleep(ms)   console.log(...)\n"
			"Ctrl+Space: suggestions. Test: looks for errors without changing anything.");

} // namespace

ScriptsPanel::ScriptsPanel(Scripts *scripts_, QWidget *parent) : QWidget(parent), scripts(scripts_)
{
	const QString mono = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(16, 16, 16, 16);
	root->setSpacing(12);
	auto button = [this](const QString &text) {
		auto *b = new QPushButton(text, this);
		b->setAutoDefault(false); // Enter in the name is not a click
		return b;
	};

	auto *left = new QVBoxLayout;
	list = new QListWidget(this);
	list->setMinimumWidth(200);
	list->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding); // as wide as its buttons
	left->addWidget(list, 1);
	auto *add = button(tr("Add"));
	remove = button(tr("Remove"));
	auto *listButtons = new QHBoxLayout;
	listButtons->addWidget(add);
	listButtons->addWidget(remove);
	left->addLayout(listButtons);
	root->addLayout(left);

	auto *right = new QVBoxLayout;
	auto *top = new QHBoxLayout;
	name = new QLineEdit(this);
	name->setPlaceholderText(tr("Script name"));
	top->addWidget(name, 1);
	test = button(tr("Test"));
	start = button(tr("Start"));
	stop = button(tr("Stop"));
	top->addWidget(test);
	top->addWidget(start);
	top->addWidget(stop);
	right->addLayout(top);

	auto *split = new QSplitter(Qt::Vertical, this);
	split->setChildrenCollapsible(false);
	editor = new ScriptEditor(mono, split);
	console = new QPlainTextEdit(split);
	console->setReadOnly(true);
	console->setPlaceholderText(tr("Console: what the scripts write with console.log, and their errors"));
	for (QPlainTextEdit *e : {static_cast<QPlainTextEdit *>(editor), console})
		e->setStyleSheet(QStringLiteral("QPlainTextEdit { background: #16181D; color: #E7EAF0; border: 1px solid #343945; "
						"selection-background-color: #4B3A99; font-family: \"%1\"; font-size: 10pt; }")
					 .arg(mono)); // the app's style sets a font: setFont alone loses to it
	split->setStretchFactor(0, 3);
	split->setStretchFactor(1, 1);
	right->addWidget(split, 1);

	auto *bottom = new QHBoxLayout;
	status = new QLabel(this);
	status->setWordWrap(true);
	bottom->addWidget(status, 1);
	auto *stopAll = button(tr("Stop All"));
	auto *clear = button(tr("Clear Console"));
	bottom->addWidget(stopAll);
	bottom->addWidget(clear);
	right->addLayout(bottom);
	auto *help = new QLabel(tr(Help), this);
	help->setObjectName(QStringLiteral("hint"));
	help->setWordWrap(true);
	help->setTextInteractionFlags(Qt::TextSelectableByMouse);
	right->addWidget(help);
	root->addLayout(right, 1);

	consoleTimer = new QTimer(this);
	consoleTimer->setSingleShot(true);
	consoleTimer->setInterval(100); // a script that writes a lot: a few updates a second

	connect(list, &QListWidget::currentRowChanged, this, [this] {
		if (!updating)
			showScript();
	});
	connect(add, &QPushButton::clicked, this, &ScriptsPanel::addScript);
	connect(remove, &QPushButton::clicked, this, &ScriptsPanel::removeScript);
	connect(name, &QLineEdit::editingFinished, this, &ScriptsPanel::rename);
	connect(editor, &QPlainTextEdit::textChanged, this, [this] {
		QVector<Script> all = scripts->list();
		if (updating || row() < 0 || all[row()].code == editor->toPlainText())
			return;
		all[row()].code = editor->toPlainText();
		scripts->setList(all);
		editor->setErrorLine(0);
		if (!scripts->isRunning(all[row()].name))
			say(QString(), false);
	});
	connect(test, &QPushButton::clicked, this, [this] {
		if (row() < 0)
			return;
		editor->setErrorLine(0);
		say(tr("Testing..."), false);
		scripts->test(scripts->list()[row()].name, editor->toPlainText());
	});
	connect(scripts, &Scripts::tested, this, [this](const QString &script, const QString &problem, int line, bool whole) {
		if (row() < 0 || scripts->list()[row()].name != script)
			return;
		editor->setErrorLine(line);
		if (!problem.isEmpty())
			say(problem, true);
		else
			say(whole ? tr("No errors found") : tr("No errors found (it does not end by itself: tested for 2 seconds)"), false);
	});
	connect(start, &QPushButton::clicked, this, [this] {
		if (row() < 0)
			return;
		editor->setErrorLine(0);
		QString error;
		if (!scripts->start(scripts->list()[row()].name, &error))
			say(error, true);
	});
	connect(stop, &QPushButton::clicked, this, [this] {
		if (row() >= 0)
			scripts->stop(scripts->list()[row()].name);
	});
	connect(stopAll, &QPushButton::clicked, scripts, &Scripts::stopAll);
	connect(clear, &QPushButton::clicked, scripts, &Scripts::clearConsole);
	connect(scripts, &Scripts::runningChanged, this, &ScriptsPanel::showRunning);
	connect(scripts, &Scripts::failed, this, [this](const QString &script, const QString &, int line) {
		if (row() >= 0 && scripts->list()[row()].name == script)
			editor->setErrorLine(line);
	});
	connect(scripts, &Scripts::consoleChanged, this, [this] {
		if (!consoleTimer->isActive())
			consoleTimer->start();
	});
	connect(consoleTimer, &QTimer::timeout, this, &ScriptsPanel::showConsole);
	fillList(0);
	showConsole();
}

int ScriptsPanel::row() const
{
	const int r = list->currentRow();
	return r >= 0 && r < scripts->list().size() ? r : -1;
}

void ScriptsPanel::fillList(int select)
{
	updating = true;
	list->clear();
	list->addItems(scripts->names());
	list->setCurrentRow(std::min<int>(select, list->count() - 1));
	updating = false;
	showScript();
}

void ScriptsPanel::showScript()
{
	updating = true;
	const bool any = row() >= 0;
	name->setText(any ? scripts->list()[row()].name : QString());
	editor->setErrorLine(0);
	editor->setWords(scripts->words());
	editor->setPlainText(any ? scripts->list()[row()].code : QString());
	name->setEnabled(any);
	editor->setEnabled(any);
	editor->setPlaceholderText(any ? QString() : tr("Click Add to write a script"));
	remove->setEnabled(any);
	updating = false;
	showRunning();
}

void ScriptsPanel::showRunning()
{
	for (int i = 0; i < list->count() && i < scripts->list().size(); i++)
		list->item(i)->setForeground(scripts->isRunning(scripts->list()[i].name) ? QColor(0x4A, 0xDE, 0x80) : QColor(0xE7, 0xEA, 0xF0));
	const bool running = row() >= 0 && scripts->isRunning(scripts->list()[row()].name);
	start->setEnabled(row() >= 0 && !running);
	stop->setEnabled(running);
	test->setEnabled(row() >= 0);
	say(running ? tr("Running") : QString(), false);
}

void ScriptsPanel::say(const QString &text, bool bad)
{
	status->setStyleSheet(bad ? QStringLiteral("color: #FF8A8A; font-weight: 600;") : QStringLiteral("color: #4ADE80; font-weight: 600;"));
	status->setText(text);
}

void ScriptsPanel::addScript()
{
	const QStringList names = scripts->names();
	int n = 1;
	while (names.contains(tr("Script %1").arg(n), Qt::CaseInsensitive))
		n++;
	QVector<Script> all = scripts->list();
	all.push_back({tr("Script %1").arg(n), QString::fromLatin1(Example)});
	scripts->setList(all);
	fillList(int(all.size()) - 1);
	name->setFocus();
	name->selectAll();
}

void ScriptsPanel::removeScript()
{
	const int r = row();
	if (r < 0 || !confirmDestructive(this, tr("Scripting"), tr("Remove the script \"%1\"?").arg(scripts->list()[r].name), tr("Remove")))
		return;
	QVector<Script> all = scripts->list();
	if (r >= all.size())
		return;
	scripts->stop(all[r].name);
	all.removeAt(r);
	scripts->setList(all);
	fillList(std::max(0, r - 1));
}

void ScriptsPanel::rename()
{
	const int r = row();
	const QString wanted = name->text().trimmed();
	if (updating || r < 0 || wanted == scripts->list()[r].name)
		return;
	QVector<Script> all = scripts->list();
	// Shortcuts and triggers find a script by its name: never two alike, never empty, not while it runs.
	const bool taken = std::any_of(all.begin(), all.end(), [&](const Script &s) {
		return &s != &all.at(r) && s.name.compare(wanted, Qt::CaseInsensitive) == 0;
	});
	if (wanted.isEmpty() || taken || scripts->isRunning(all.at(r).name)) {
		name->setText(all.at(r).name);
		say(wanted.isEmpty() ? tr("A script needs a name")
		    : taken	     ? tr("There is already a script \"%1\"").arg(wanted)
				     : tr("Stop the script to rename it"),
		    true);
		return;
	}
	all[r].name = wanted;
	scripts->setList(all);
	list->item(r)->setText(wanted);
}

void ScriptsPanel::showConsole()
{
	QScrollBar *bar = console->verticalScrollBar();
	const bool atEnd = bar->value() >= bar->maximum();
	const int was = bar->value();
	QString html;
	for (const ScriptConsole::Line &line : scripts->console())
		html += QStringLiteral("<div style='white-space:pre-wrap; color:%1'>%2</div>")
				.arg(line.error ? QStringLiteral("#FF8A8A") : QStringLiteral("#C8D0DA"),
				     line.text.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")));
	console->clear();
	if (!html.isEmpty())
		console->appendHtml(html);
	bar->setValue(atEnd ? bar->maximum() : was);
}
