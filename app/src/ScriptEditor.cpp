#include "ScriptEditor.hpp"

#include <QAbstractItemView>
#include <QCompleter>
#include <QKeyEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QSyntaxHighlighter>
#include <QTextBlock>

#include <algorithm>

namespace {

constexpr int InsertRole = Qt::UserRole + 1;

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

struct ScriptEditor::Numbers : QWidget {
	explicit Numbers(ScriptEditor *editor) : QWidget(editor), editor(editor) {}
	void paintEvent(QPaintEvent *) override { editor->paintNumbers(this); }
	ScriptEditor *editor;
};

ScriptEditor::ScriptEditor(const QString &font, QWidget *parent)
	: QPlainTextEdit(parent), numbers(new Numbers(this)), completer(new QCompleter(this)), model(new QStandardItemModel(this))
{
	setLineWrapMode(NoWrap);
	new Highlighter(document());
	connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { setViewportMargins(numbersWidth(), 0, 0, 0); });
	connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &, int) { numbers->update(); });
	setViewportMargins(numbersWidth(), 0, 0, 0);

	completer->setModel(model);
	completer->setCompletionMode(QCompleter::UnfilteredPopupCompletion); // ScriptComplete already chose
	completer->setMaxVisibleItems(10);
	completer->setWidget(this);
	completer->popup()->setStyleSheet(
		QStringLiteral("QAbstractItemView { background: #23262E; color: #E7EAF0; border: 1px solid #565D6E; outline: 0; "
			       "selection-background-color: #4B3A99; selection-color: #FFFFFF; font-family: \"%1\"; font-size: 10pt; }")
			.arg(font));
	connect(completer, qOverload<const QModelIndex &>(&QCompleter::activated), this,
		[this](const QModelIndex &index) { take(index.data(InsertRole).toString()); });
}

void ScriptEditor::setErrorLine(int line)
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

void ScriptEditor::changeEvent(QEvent *event)
{
	QPlainTextEdit::changeEvent(event);
	if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
		setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
		setViewportMargins(numbersWidth(), 0, 0, 0);
	}
}

void ScriptEditor::resizeEvent(QResizeEvent *event)
{
	QPlainTextEdit::resizeEvent(event);
	const QRect r = contentsRect();
	numbers->setGeometry(r.left(), r.top(), numbersWidth(), r.height());
}

void ScriptEditor::keyPressEvent(QKeyEvent *event)
{
	const int key = event->key();
	if (completer->popup()->isVisible() &&
	    (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Tab || key == Qt::Key_Backtab || key == Qt::Key_Escape)) {
		event->ignore(); // the list's: take the one chosen, or close it
		return;
	}
	if (key == Qt::Key_Space && event->modifiers() == Qt::ControlModifier) {
		suggest(true);
		return;
	}
	// A new line starts where the one before did.
	const QString before = textCursor().block().text().left(textCursor().positionInBlock());
	QPlainTextEdit::keyPressEvent(event);
	if (key == Qt::Key_Return || key == Qt::Key_Enter) {
		qsizetype n = 0;
		while (n < before.size() && before[n].isSpace())
			n++;
		insertPlainText(before.left(n));
	}
	const QString typed = event->text();
	if (!typed.isEmpty() && (typed[0].isPrint() || (key == Qt::Key_Backspace && completer->popup()->isVisible())))
		suggest(false);
	else if (key != Qt::Key_Shift)
		completer->popup()->hide();
}

void ScriptEditor::suggest(bool asked)
{
	const QString code = toPlainText();
	const int at = textCursor().position();
	const ScriptComplete::Suggestions s = ScriptComplete::at(code, at, words);
	// By itself: in the quotes of a call, after a dot, or from the second letter of a word.
	const bool afterDot = at > s.prefix.size() && code[at - s.prefix.size() - 1] == QLatin1Char('.');
	if (s.items.isEmpty() || (!asked && !s.text && !afterDot && s.prefix.size() < 2)) {
		completer->popup()->hide();
		return;
	}
	model->clear();
	for (const ScriptComplete::Item &item : s.items) {
		auto *row = new QStandardItem(item.label);
		row->setData(item.insert, InsertRole);
		model->appendRow(row);
	}
	QAbstractItemView *popup = completer->popup();
	QRect r = cursorRect();
	r.translate(viewport()->x() - fontMetrics().horizontalAdvance(s.prefix), 2);
	r.setWidth(std::clamp(popup->sizeHintForColumn(0) + popup->verticalScrollBar()->sizeHint().width() + 16, 180, 560));
	completer->complete(r);
	popup->setCurrentIndex(completer->completionModel()->index(0, 0));
}

void ScriptEditor::take(const QString &insert)
{
	const QString code = toPlainText();
	QTextCursor c = textCursor();
	const ScriptComplete::Suggestions s = ScriptComplete::at(code, c.position(), words);
	QString text = insert;
	if (s.text) { // a name in quotes: closed after it
		text.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(s.quote, QLatin1Char('\\') + QString(s.quote));
		if (c.position() >= code.size() || code[c.position()] != s.quote)
			text += s.quote;
	}
	c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, int(s.prefix.size()));
	c.insertText(text);
	if (s.text && !text.endsWith(s.quote))
		c.movePosition(QTextCursor::Right); // past the quote that was there
	setTextCursor(c);
	if (!s.text && (insert.endsWith(QLatin1Char('"')) || insert.endsWith(QLatin1Char('.'))))
		QMetaObject::invokeMethod(this, [this] { suggest(false); }, Qt::QueuedConnection); // what goes in it
}

int ScriptEditor::numbersWidth() const
{
	return 18 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * std::max<int>(2, int(QString::number(blockCount()).size()));
}

void ScriptEditor::paintNumbers(QWidget *on)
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
