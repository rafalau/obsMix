#include "ScriptComplete.hpp"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace ScriptComplete {

namespace {

using Items = QVector<Item>;

const Items Globals{
	{"SetText(\"", "SetText(\"input\", \"field\", \"value\")"},
	{"GetText(\"", "GetText(\"input\", \"field\")"},
	{"OverlayIn(", "OverlayIn(1, \"input\")"},
	{"OverlayOut(", "OverlayOut(1)"},
	{"Sleep(", "Sleep(ms)"},
	{"API.", "API"},
	{"Input.", "Input"},
	{"Overlay.", "Overlay"},
	{"console.log(", "console.log(...)"},
};

const char *const Keywords[] = {"break",  "case",  "catch", "const",  "continue", "default", "else", "false",  "finally", "for",   "function", "if",
				"let",	  "new",   "null",  "of",     "return",	  "switch",  "throw", "true",  "try",	  "typeof", "undefined", "while",
				"Date",	  "JSON",  "Math",  "Number", "String",	  "parseInt", "parseFloat"};

Items membersOf(const QString &object)
{
	if (object == QLatin1String("API"))
		return {{"Function(\"", "Function(\"name\", {Input, Value, Duration})"}, {"Input(\"", "Input(\"name\")"}, {"XML()", "XML()"}};
	if (object == QLatin1String("Input"))
		return {{"Find(\"", "Find(\"name\")"}, {"Preview", "Preview"}, {"Output", "Output"}};
	if (object == QLatin1String("Overlay"))
		return {{"Find(", "Find(1)"}};
	if (object == QLatin1String("Console"))
		return {{"WriteLine(", "WriteLine(...)"}};
	if (object == QLatin1String("console"))
		return {{"log(", "log(...)"}, {"error(", "error(...)"}};
	if (object == QLatin1String("Math"))
		return {{"abs(", "abs(n)"}, {"ceil(", "ceil(n)"}, {"floor(", "floor(n)"}, {"max(", "max(a, b)"},
			{"min(", "min(a, b)"}, {"random()", "random()"}, {"round(", "round(n)"}};
	if (object == QLatin1String("JSON"))
		return {{"parse(", "parse(text)"}, {"stringify(", "stringify(value)"}};
	if (object == QLatin1String("Date"))
		return {{"now()", "now()"}};
	// An input, an overlay, a text or a list: not known which.
	return {{"Text(\"", "Text(\"field\")"}, {"State", "State"}, {"Name", "Name"}, {"Number", "Number"}, {"Type", "Type"},
		{"Position", "Position"}, {"Duration", "Duration"}, {"Key", "Key"}, {"Function(\"", "Function(\"name\", value)"},
		{"WaitForCompletion(", "WaitForCompletion(ms)"}, {"In(\"", "In(\"input\")"}, {"Out()", "Out()"}, {"Off()", "Off()"},
		{"length", "length"}, {"includes(", "includes(text)"}, {"push(", "push(value)"}, {"replace(", "replace(a, b)"},
		{"split(", "split(separator)"}, {"toFixed(", "toFixed(decimals)"}, {"trim()", "trim()"}};
}

Items plain(const QStringList &list)
{
	Items items;
	for (const QString &s : list)
		items.push_back({s, s});
	return items;
}

// An open ( [ or { before the cursor.
struct Open {
	QChar bracket;
	qsizetype at = 0, firstComma = -1;
	int commas = 0;
};

QStringList allFields(const Words &words)
{
	QStringList all;
	for (const QStringList &fields : words.fields)
		all += fields;
	all.removeDuplicates();
	all.sort(Qt::CaseInsensitive);
	return all;
}

// What goes in the text that starts at `start`, from the call or the { key: } it is in.
Items inText(const QString &code, qsizetype start, const QVector<Open> &open, const Words &words)
{
	if (open.isEmpty())
		return {};
	const Open &in = open.last();
	if (in.bracket == QLatin1Char('{')) {
		static const QRegularExpression keyAt(QStringLiteral("([A-Za-z]+)\\s*:\\s*$"));
		const QString key = keyAt.match(code.left(start)).captured(1).toLower();
		return key == QLatin1String("input")	      ? plain(words.inputs)
		       : key == QLatin1String("selectedname") ? plain(allFields(words))
							      : Items();
	}
	if (in.bracket != QLatin1Char('('))
		return {};
	static const QRegularExpression callee(QStringLiteral("(?:([\\w$]+)\\s*\\.\\s*|(\\.)\\s*)?([\\w$]+)\\s*$"));
	const QRegularExpressionMatch m = callee.match(code.left(in.at));
	const QString object = m.captured(1), name = m.captured(3);
	const int arg = in.commas;
	if (name == QLatin1String("Function"))
		return arg == 0 ? plain(words.functions) : arg == 1 && object == QLatin1String("API") ? plain(words.inputs) : Items();
	if ((name == QLatin1String("Find") && object == QLatin1String("Input")) || (name == QLatin1String("Input") && object == QLatin1String("API")) ||
	    name == QLatin1String("In"))
		return arg == 0 ? plain(words.inputs) : Items();
	if (name == QLatin1String("OverlayIn"))
		return arg == 1 ? plain(words.inputs) : Items();
	if (name == QLatin1String("Text"))
		return arg == 0 ? plain(allFields(words)) : Items();
	if (name == QLatin1String("SetText") || name == QLatin1String("GetText")) {
		if (arg == 0) { // the titles first
			QStringList titles, others;
			for (const QString &input : words.inputs)
				(words.fields.contains(input) ? titles : others) << input;
			return plain(titles.isEmpty() ? others : titles);
		}
		if (arg > 1)
			return {};
		QString input = code.mid(in.at + 1, in.firstComma - in.at - 1).trimmed();
		if (input.size() >= 2)
			input = input.mid(1, input.size() - 2);
		return plain(words.fields.contains(input) ? words.fields.value(input) : allFields(words));
	}
	return {};
}

} // namespace

Suggestions at(const QString &code, qsizetype cursor, const Words &words)
{
	Suggestions s;
	QVector<Open> open;
	qsizetype textStart = -1;
	for (qsizetype i = 0; i < cursor; i++) {
		const QChar c = code[i], next = i + 1 < code.size() ? code[i + 1] : QChar();
		if (c == QLatin1Char('/') && (next == QLatin1Char('/') || next == QLatin1Char('*'))) {
			const bool line = next == QLatin1Char('/');
			const qsizetype end = line ? code.indexOf(QLatin1Char('\n'), i) : code.indexOf(QLatin1String("*/"), i + 2);
			if (end < 0 || end + (line ? 0 : 1) >= cursor)
				return s; // in a comment
			i = end + (line ? 0 : 1);
		} else if (c == QLatin1Char('"') || c == QLatin1Char('\'') || c == QLatin1Char('`')) {
			qsizetype end = i + 1;
			while (end < cursor && code[end] != c && (c == QLatin1Char('`') || code[end] != QLatin1Char('\n')))
				end += code[end] == QLatin1Char('\\') ? 2 : 1;
			if (end >= cursor) {
				textStart = i;
				break;
			}
			i = end;
		} else if (c == QLatin1Char('(') || c == QLatin1Char('[') || c == QLatin1Char('{')) {
			open.push_back({c, i, -1, 0});
		} else if (c == QLatin1Char(')') || c == QLatin1Char(']') || c == QLatin1Char('}')) {
			if (!open.isEmpty())
				open.pop_back();
		} else if (c == QLatin1Char(',') && !open.isEmpty()) {
			if (open.last().commas++ == 0)
				open.last().firstComma = i;
		}
	}

	Items candidates;
	if (textStart >= 0) {
		s.text = true;
		s.quote = code[textStart];
		s.prefix = code.mid(textStart + 1, cursor - textStart - 1);
		candidates = inText(code, textStart, open, words);
	} else {
		qsizetype from = cursor;
		while (from > 0 && (code[from - 1].isLetterOrNumber() || code[from - 1] == QLatin1Char('_') || code[from - 1] == QLatin1Char('$')))
			from--;
		s.prefix = code.mid(from, cursor - from);
		if (!s.prefix.isEmpty() && s.prefix[0].isDigit())
			return s;
		if (from > 0 && code[from - 1] == QLatin1Char('.')) {
			if (from > 1 && code[from - 2].isDigit())
				return s; // 1.5
			static const QRegularExpression object(QStringLiteral("([\\w$]+)\\.$"));
			candidates = membersOf(object.match(code.left(from)).captured(1));
		} else {
			candidates = Globals;
			QSet<QString> known{QStringLiteral("API"), QStringLiteral("Input"), QStringLiteral("Overlay"), QStringLiteral("console")};
			for (const Item &item : Globals)
				known.insert(item.insert.section(QLatin1Char('('), 0, 0));
			for (const char *k : Keywords) {
				candidates.push_back({QLatin1String(k), QLatin1String(k)});
				known.insert(QLatin1String(k));
			}
			// The script's own names.
			static const QRegularExpression names(QStringLiteral("\\b(?:let|const|var|function)\\s+([A-Za-z_$][\\w$]*)"));
			for (auto it = names.globalMatch(code); it.hasNext();) {
				const QString name = it.next().captured(1);
				if (!known.contains(name)) {
					known.insert(name);
					candidates.push_back({name, name});
				}
			}
		}
	}

	Items starts, has;
	for (const Item &item : std::as_const(candidates)) {
		if (item.insert == s.prefix)
			continue; // already typed
		if (item.insert.startsWith(s.prefix, Qt::CaseInsensitive))
			starts.push_back(item);
		else if (item.insert.contains(s.prefix, Qt::CaseInsensitive))
			has.push_back(item);
	}
	s.items = starts + has;
	return s;
}

} // namespace ScriptComplete
