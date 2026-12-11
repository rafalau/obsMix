// Widgets that mirror obsMix as it is now: every input (Inputs) and a List input's videos (Video List).
// Rebuilt from the state read 4 times a second, so an input or a video added in obsMix shows here at once.
#include "Connection.hpp"
#include "Controls.hpp"
#include "FlowLayout.hpp"
#include "Icons.hpp"
#include "PageDialog.hpp"
#include "Theme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

QString clockText(qint64 ms)
{
	const qint64 s = std::max<qint64>(0, ms) / 1000;
	return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
			 : QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
}

// ---- Inputs: a button per obsMix input, coloured like its tile (green Preview, red on air).

class InputsWidget : public ControlWidget {
public:
	InputsWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Inputs, c, parent)
	{
		auto *scroll = new QScrollArea(this);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		box = new QWidget(scroll);
		box->setObjectName(QStringLiteral("inputsBox"));
		box->setStyleSheet(QStringLiteral("QWidget#inputsBox { background: #343945; }"));
		flow = new FlowLayout(box, 4);
		scroll->setWidget(box);
		bodyLayout()->addWidget(scroll, 1);
		setCaption(tr("Inputs"));
		refresh();
	}
	QSize defaultSize() const override { return {560, 200}; }

protected:
	void refresh() override
	{
		const ControllerState &s = connection->state();
		QStringList now;
		for (const ControllerInput &in : s.inputs)
			if (in.title.contains(filter, Qt::CaseInsensitive) && (!in.hidden || withHidden))
				now << in.key + QLatin1Char('\n') + in.label();
		if (now != shown) {
			// The inputs changed (added, removed, renamed, moved): new buttons.
			shown = now;
			while (QLayoutItem *item = flow->takeAt(0)) {
				delete item->widget();
				delete item;
			}
			buttons.clear();
			for (const QString &entry : now) {
				const QString key = entry.section(QLatin1Char('\n'), 0, 0);
				const QString label = entry.section(QLatin1Char('\n'), 1);
				auto *b = new QPushButton(box);
				b->setMinimumSize(120, 44);
				b->setMaximumWidth(220);
				b->setText(b->fontMetrics().elidedText(label, Qt::ElideRight, 170));
				connect(b, &QPushButton::clicked, this, [this, key] {
					connection->send(onAir ? QStringLiteral("CutDirect") : QStringLiteral("PreviewInput"), {{QStringLiteral("Input"), key}});
				});
				flow->addWidget(b);
				buttons.append({key, b});
			}
		}
		for (const auto &[key, b] : buttons) {
			const int t = s.tally(s.find(key));
			const QString bg = t == 2 ? Theme::ProgramGreen.name() : t == 1 ? Theme::PreviewOrange.name() : QStringLiteral("#4A5163");
			b->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: #FFFFFF; font-weight: 700; border-radius: 4px; }"
							"QPushButton:hover { border: 2px solid #8B6CFF; }")
						 .arg(bg));
		}
	}
	void saveOwn(QJsonObject &o) const override
	{
		o[QStringLiteral("onAir")] = onAir;
		o[QStringLiteral("filter")] = filter;
		o[QStringLiteral("hidden")] = withHidden;
	}
	void loadOwn(const QJsonObject &o) override
	{
		onAir = o.value(QStringLiteral("onAir")).toBool();
		filter = o.value(QStringLiteral("filter")).toString();
		withHidden = o.value(QStringLiteral("hidden")).toBool();
		shown.clear();
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		auto *cut = new QCheckBox(tr("A click puts it on air (Cut) instead of in Preview"), page);
		cut->setChecked(onAir);
		page->addField(cut);
		auto *only = new QLineEdit(filter, page);
		only->setPlaceholderText(tr("all of them"));
		page->addRow(tr("Only names with:"), only);
		auto *hidden = new QCheckBox(tr("Show the Hidden Inputs too (H1, H2...)"), page);
		hidden->setChecked(withHidden);
		page->addField(hidden);
		page->addNote(tr("Every obsMix input shows here, the new ones too, as soon as they are added."));
		apply.push_back([this, cut, only, hidden] {
			withHidden = hidden->isChecked();
			onAir = cut->isChecked();
			filter = only->text().trimmed();
			shown.clear();
		});
	}

private:
	QWidget *box;
	FlowLayout *flow;
	QStringList shown;
	QVector<QPair<QString, QPushButton *>> buttons;
	bool onAir = false;
	bool withHidden = false;
	QString filter;
};

// ---- Video List: an obsMix List input's videos, as its List panel shows them. Double click goes to one
// (as on air in obsMix: no black, it runs at once); Previous / Play-Pause / Next.

class MediaListWidget : public ControlWidget {
public:
	MediaListWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::MediaList, c, parent)
	{
		filter = new QLineEdit(this);
		filter->setPlaceholderText(tr("Find"));
		filter->setClearButtonEnabled(true);
		connect(filter, &QLineEdit::textChanged, this, [this] { applyFilter(); });
		items = new QTreeWidget(this);
		items->setRootIsDecorated(false);
		items->setUniformRowHeights(true);
		items->setHeaderHidden(true);
		items->setStyleSheet(QStringLiteral("QTreeWidget { background: #16181D; border: 1px solid #2A3138; }"
						    "QTreeWidget::item { padding: 3px 0; }"
						    "QTreeWidget::item:selected { background: #4B3A99; }"));
		time = new QLabel(this);
		time->setObjectName(QStringLiteral("timecode"));
		auto *row = new QHBoxLayout;
		auto *prev = new QPushButton(this);
		prev->setIcon(Icons::icon(Icons::Glyph::Previous));
		play = new QPushButton(this);
		play->setIcon(Icons::icon(Icons::Glyph::Play));
		auto *next = new QPushButton(this);
		next->setIcon(Icons::icon(Icons::Glyph::Next));
		row->addWidget(prev, 1);
		row->addWidget(play, 1);
		row->addWidget(next, 1);
		// Loop and Auto Next, lit as on obsMix's tile / List panel.
		auto *modes = new QHBoxLayout;
		loop = new QPushButton(this);
		loop->setIcon(Icons::icon(Icons::Glyph::Loop));
		loop->setText(tr("Loop"));
		loop->setCheckable(true);
		loop->setObjectName(QStringLiteral("loop"));
		autoNext = new QPushButton(tr("Auto Next"), this);
		autoNext->setCheckable(true);
		autoNext->setObjectName(QStringLiteral("loop"));
		for (QPushButton *b : {loop, autoNext})
			b->setStyleSheet(QStringLiteral("QPushButton#loop:checked { background: #15803D; color: #FFFFFF; }"));
		modes->addWidget(loop, 1);
		modes->addWidget(autoNext, 1);
		bodyLayout()->addWidget(filter);
		bodyLayout()->addWidget(items, 1);
		bodyLayout()->addWidget(time);
		bodyLayout()->addLayout(row);
		bodyLayout()->addLayout(modes);
		auto run = [this](const QString &function, const QString &value = QString()) {
			if (!input.isEmpty())
				connection->send(function, {{QStringLiteral("Input"), input.apiValue(connection)}, {QStringLiteral("Value"), value}});
		};
		connect(prev, &QPushButton::clicked, this, [run] { run(QStringLiteral("PreviousItem")); });
		connect(next, &QPushButton::clicked, this, [run] { run(QStringLiteral("NextItem")); });
		connect(play, &QPushButton::clicked, this, [run] { run(QStringLiteral("PlayPause")); });
		connect(loop, &QPushButton::clicked, this, [run] { run(QStringLiteral("Loop")); });
		connect(autoNext, &QPushButton::clicked, this, [run] { run(QStringLiteral("AutoPlayNext")); });
		connect(items, &QTreeWidget::itemDoubleClicked, this, [this, run](QTreeWidgetItem *item) {
			run(QStringLiteral("SelectIndex"), QString::number(items->indexOfTopLevelItem(item) + 1));
		});
		setCaption(tr("Video List"));
	}
	QSize defaultSize() const override { return {340, 360}; }
	QVector<DeckAction> deckActions() const override
	{
		return {{QStringLiteral("NextItem"), tr("Next video")},
			{QStringLiteral("PreviousItem"), tr("Previous video")},
			{QStringLiteral("PlayPause"), tr("Play / Pause")},
			{QStringLiteral("Loop"), tr("Loop on / off")},
			{QStringLiteral("AutoPlayNext"), tr("Auto Next on / off")}};
	}
	void deckPress(const QString &action) override
	{
		if (!input.isEmpty())
			connection->send(action, {{QStringLiteral("Input"), input.apiValue(connection)}});
	}

protected:
	void refresh() override
	{
		const ControllerInput *in = input.resolve(connection);
		const QStringList now = in ? in->listItems : QStringList();
		if (now != shown) {
			// Videos added, removed or moved in obsMix: the rows again.
			shown = now;
			const int keep = items->indexOfTopLevelItem(items->currentItem());
			items->clear();
			for (const QString &path : now)
				new QTreeWidgetItem(items, {QFileInfo(path).completeBaseName()});
			if (keep >= 0 && keep < items->topLevelItemCount())
				items->setCurrentItem(items->topLevelItem(keep));
			applyFilter();
		}
		loop->setChecked(in && in->loop);
		autoNext->setChecked(in && in->autoPlayNext);
		const int current = in ? in->selectedIndex - 1 : -1;
		for (int i = 0; i < items->topLevelItemCount(); i++) {
			QTreeWidgetItem *row = items->topLevelItem(i);
			QFont f = row->font(0);
			f.setBold(i == current);
			row->setFont(0, f);
			row->setForeground(0, i == current ? QColor(0x4A, 0xDE, 0x80) : QColor(0xE7, 0xEA, 0xF0));
		}
		const bool running = in && in->state == QLatin1String("Running");
		play->setIcon(Icons::icon(running ? Icons::Glyph::Pause : Icons::Glyph::Play));
		time->setText(in ? QStringLiteral("%1  |  -%2").arg(clockText(in->position), clockText(in->duration - in->position))
				 : tr("Choose a List input in Edit > Properties"));
	}
	void applyFilter()
	{
		const QString t = filter->text().trimmed();
		for (int i = 0; i < items->topLevelItemCount(); i++)
			items->topLevelItem(i)->setHidden(!t.isEmpty() && !items->topLevelItem(i)->text(0).contains(t, Qt::CaseInsensitive));
	}
	void saveOwn(QJsonObject &o) const override { o[QStringLiteral("input")] = input.save(); }
	void loadOwn(const QJsonObject &o) override
	{
		input = InputRef::load(o.value(QStringLiteral("input")));
		shown = QStringList{QStringLiteral("\n")}; // rebuilt at the next refresh
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		QComboBox *box = Pickers::input(connection, input, false, false, page);
		page->addRow(tr("List input:"), box, true);
		page->addNote(tr("The videos follow obsMix: added, removed or moved there, they change here too."));
		apply.push_back([this, box] {
			input = Pickers::pickedInput(box);
			shown = QStringList{QStringLiteral("\n")};
		});
	}
	InputRef tallyInput() const override { return input; }

private:
	QLineEdit *filter;
	QTreeWidget *items;
	QLabel *time;
	QPushButton *play, *loop, *autoNext;
	InputRef input;
	QStringList shown;
};

} // namespace

ControlWidget *makeInputsWidget(Connection *c, QWidget *parent)
{
	return new InputsWidget(c, parent);
}
ControlWidget *makeMediaListWidget(Connection *c, QWidget *parent)
{
	return new MediaListWidget(c, parent);
}
