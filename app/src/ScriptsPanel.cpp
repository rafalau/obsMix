#include "ScriptsPanel.hpp"

#include "Scripts.hpp"
#include "Widgets.hpp"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QSyntaxHighlighter>
#include <QTextBlock>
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
			"OverlayIn(1, input)   OverlayOut(1)   Input.Find(\"name\").State   Sleep(ms)   console.log(...)");

class Highlighter : public QSyntaxHighlighter {
public:
	explicit Highlighter(QTextDocument *doc) : QSyntaxHighlighter(doc) {}

protected:
	void highlightBlock(const QString &text) override
	{
		// Words first; strings and comments over them, left to right (// inside a string is text).
		static const QRegularExpression words(QStringLiteral(
			"\\b(?:(?<key>break|case|catch|class|const|continue|do|else|false|finally|for|function|if|in|let|new|null|of|return|"
			"switch|this|throw|true|try|typeof|undefined|var|while)|"
			"(?<api>API|Input|Overlay|Console|console|Sleep|SetText|GetText|OverlayIn|OverlayOut)|(?<number>\\d+(?:\\.\\d+)?))\\b"));
		for (auto it = words.globalMatch(text); it.hasNext();) {
			const QRegularExpressionMatch m = it.next();
			setFormat(int(m.capturedStart()), int(m.capturedLength()),
				  m.hasCaptured(QStringLiteral("key"))	 ? QColor(0xB9, 0xA8, 0xFF)
				  : m.hasCaptured(QStringLiteral("api")) ? QColor(0x7D, 0xC4, 0xFF)
									 : QColor(0xF0, 0xB0, 0x70));
		}
		const QColor comment(0x7C, 0x86, 0x94), string(0x8F, 0xD6, 0x8F);
		int from = 0;
		setCurrentBlockState(0);
		if (previousBlockState() == 1) { // inside /* */
			const qsizetype end = text.indexOf(QLatin1String("*/"));
			from = end < 0 ? int(text.size()) : int(end) + 2;
			setFormat(0, from, comment);
			if (end < 0)
				setCurrentBlockState(1);
		}
		static const QRegularExpression parts(
			QStringLiteral("//.*|/\\*.*?(?:\\*/|$)|\"(?:\\\\.|[^\"\\\\])*\"?|'(?:\\\\.|[^'\\\\])*'?|`(?:\\\\.|[^`\\\\])*`?"));
		for (auto it = parts.globalMatch(text, from); it.hasNext();) {
			const QRegularExpressionMatch m = it.next();
			const QString s = m.captured();
			setFormat(int(m.capturedStart()), int(m.capturedLength()), s.startsWith(QLatin1Char('/')) ? comment : string);
			if (s.startsWith(QLatin1String("/*")) && (s.size() < 4 || !s.endsWith(QLatin1String("*/"))))
				setCurrentBlockState(1);
		}
	}
};

} // namespace

// The code, with line numbers in its left margin.
class ScriptEditor : public QPlainTextEdit {
public:
	explicit ScriptEditor(QWidget *parent) : QPlainTextEdit(parent), numbers(new Numbers(this))
	{
		setLineWrapMode(NoWrap);
		new Highlighter(document());
		connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { setViewportMargins(numbersWidth(), 0, 0, 0); });
		connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &, int) { numbers->update(); });
		setViewportMargins(numbersWidth(), 0, 0, 0);
	}

	void setErrorLine(int line) // 0: none
	{
		if (line == errorLine)
			return;
		errorLine = line;
		QList<QTextEdit::ExtraSelection> marks;
		const QTextBlock block = line > 0 ? document()->findBlockByNumber(line - 1) : QTextBlock();
		if (block.isValid()) {
			QTextEdit::ExtraSelection mark;
			mark.format.setBackground(QColor(0x5A, 0x1E, 0x24));
			mark.format.setProperty(QTextFormat::FullWidthSelection, true);
			mark.cursor = QTextCursor(block);
			marks << mark;
		}
		setExtraSelections(marks);
		numbers->update();
	}

protected:
	void changeEvent(QEvent *event) override
	{
		QPlainTextEdit::changeEvent(event);
		if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
			setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
			setViewportMargins(numbersWidth(), 0, 0, 0);
		}
	}

	void resizeEvent(QResizeEvent *event) override
	{
		QPlainTextEdit::resizeEvent(event);
		const QRect r = contentsRect();
		numbers->setGeometry(r.left(), r.top(), numbersWidth(), r.height());
	}

	void keyPressEvent(QKeyEvent *event) override
	{
		// A new line starts where the one before did.
		const QString before = textCursor().block().text().left(textCursor().positionInBlock());
		QPlainTextEdit::keyPressEvent(event);
		if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
			qsizetype n = 0;
			while (n < before.size() && before[n].isSpace())
				n++;
			insertPlainText(before.left(n));
		}
	}

private:
	struct Numbers : QWidget {
		explicit Numbers(ScriptEditor *editor) : QWidget(editor), editor(editor) {}
		void paintEvent(QPaintEvent *) override { editor->paintNumbers(this); }
		ScriptEditor *editor;
	};

	int numbersWidth() const
	{
		return 18 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * std::max<int>(2, int(QString::number(blockCount()).size()));
	}

	void paintNumbers(QWidget *on)
	{
		if (on->width() != numbersWidth())
			on->resize(numbersWidth(), on->height());
		QPainter p(on);
		p.fillRect(on->rect(), QColor(0x1F, 0x22, 0x28));
		p.setFont(font());
		for (QTextBlock b = firstVisibleBlock(); b.isValid(); b = b.next()) {
			const QRectF r = blockBoundingGeometry(b).translated(contentOffset());
			if (r.top() > on->height())
				break;
			const bool bad = b.blockNumber() + 1 == errorLine;
			p.setPen(bad ? QColor(0xFF, 0x6B, 0x6B) : QColor(0x6A, 0x72, 0x85));
			p.drawText(QRectF(0, r.top(), on->width() - 8, fontMetrics().height()), Qt::AlignRight, QString::number(b.blockNumber() + 1));
		}
	}

	Numbers *numbers;
	int errorLine = 0;
};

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
	start = button(tr("Start"));
	stop = button(tr("Stop"));
	top->addWidget(start);
	top->addWidget(stop);
	right->addLayout(top);

	auto *split = new QSplitter(Qt::Vertical, this);
	split->setChildrenCollapsible(false);
	editor = new ScriptEditor(split);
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
	});
	connect(start, &QPushButton::clicked, this, [this] {
		if (row() < 0)
			return;
		editor->setErrorLine(0);
		QString error;
		if (!scripts->start(scripts->list()[row()].name, &error))
			status->setText(error);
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
	status->setText(running ? tr("Running") : QString());
	status->setStyleSheet(QStringLiteral("color: #4ADE80; font-weight: 600;"));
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
		status->setStyleSheet(QStringLiteral("color: #FF8A8A; font-weight: 600;"));
		status->setText(wanted.isEmpty() ? tr("A script needs a name")
				: taken		 ? tr("There is already a script \"%1\"").arg(wanted)
						 : tr("Stop the script to rename it"));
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
