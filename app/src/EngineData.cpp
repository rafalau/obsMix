// Title fields fed by data sources (Title Editor > Data Source): the bindings live in the
// title's settings ("bindings": field -> {source, table, column, format, row}); whenever a source's
// data or selected row changes, the bound fields get the new values (only those that changed are
// sent, so a source polled every 200 ms redraws the title only when something really changed).
#include "Engine.hpp"

#include "DataSource.hpp"
#include "Stinger.hpp"
#include "TitleSource.hpp"

#include <QTimer>

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace {

QJsonObject toJson(const TitleBinding &b)
{
	if (b.kind == TitleBinding::Kind::Clock)
		return QJsonObject{{"kind", "clock"}, {"timeFormat", b.timeFormat}, {"language", b.language}};
	if (b.kind == TitleBinding::Kind::Countdown)
		return QJsonObject{{"kind", "countdown"}, {"timeFormat", b.timeFormat}, {"durationMs", b.durationMs},
				   {"stopTime", b.stopTime}, {"countUp", b.countUp}};
	return QJsonObject{{"source", b.source}, {"table", b.table}, {"column", b.column},
			   {"format", b.format}, {"row", b.row}};
}

TitleBinding fromJson(const QJsonObject &o)
{
	TitleBinding b;
	const QString kind = o["kind"].toString();
	if (kind == QLatin1String("clock") || kind == QLatin1String("countdown")) {
		b.kind = kind == QLatin1String("clock") ? TitleBinding::Kind::Clock : TitleBinding::Kind::Countdown;
		b.timeFormat = o["timeFormat"].toString(QStringLiteral("HH:mm:ss"));
		b.language = o["language"].toString();
		b.durationMs = std::max<qint64>(0, o["durationMs"].toInteger(5 * 60 * 1000));
		b.stopTime = o["stopTime"].toString();
		b.countUp = o["countUp"].toBool();
		return b;
	}
	b.source = o["source"].toString();
	b.table = o["table"].toString();
	b.column = o["column"].toString(QStringLiteral("Auto"));
	b.format = o["format"].toString(QStringLiteral("{0}"));
	b.row = o["row"].toInt(-1);
	return b;
}

} // namespace

QHash<QString, TitleBinding> Engine::titleBindings(const Input *input) const
{
	QHash<QString, TitleBinding> bindings;
	if (!input || input->type != InputType::Title)
		return bindings;
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	const QJsonObject o = QJsonDocument::fromJson(obs_data_get_string(settings, "bindings")).object();
	for (auto it = o.begin(); it != o.end(); ++it) {
		const TitleBinding b = fromJson(it->toObject());
		if (b.linked())
			bindings.insert(it.key(), b);
	}
	return bindings;
}

void Engine::setTitleBinding(Input *input, const QString &field, const TitleBinding &binding)
{
	if (!input || input->type != InputType::Title)
		return;
	QJsonObject all;
	const QHash<QString, TitleBinding> current = titleBindings(input);
	for (auto it = current.begin(); it != current.end(); ++it)
		all.insert(it.key(), toJson(it.value()));
	if (!binding.linked())
		all.remove(field);
	else
		all.insert(field, toJson(binding));
	if (binding.kind != TitleBinding::Kind::Countdown)
		countdowns.erase(QStringLiteral("%1/%2").arg(input->id).arg(field));
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "bindings", QJsonDocument(all).toJson(QJsonDocument::Compact).constData());
	obs_source_update(input->source, settings);
	if (binding.linked())
		setTitleValue(input, field, bindingValue(input, field, binding));
	emit stateChanged();
}

QString Engine::bindingValue(const Input *input, const QString &field, const TitleBinding &binding) const
{
	if (binding.kind != TitleBinding::Kind::Data)
		return timeValue(input, field, binding);
	const DataSource *source = sources->find(binding.source);
	if (!source)
		return {};
	const DataTable &table = source->table();
	const QString base = field.section(QLatin1Char('.'), 0, -2);
	int column = -1;
	if (binding.column.compare(QLatin1String("Auto"), Qt::CaseInsensitive) == 0) {
		// "Auto": a column named like the field ("NOME" for NOME.Text), else by position.
		for (int c = 0; c < table.columns.size() && column < 0; c++)
			if (table.columns[c].compare(base, Qt::CaseInsensitive) == 0)
				column = c;
		if (column < 0 && input) {
			const QVector<Title::Field> fields = TitleSource::fields(input->source);
			for (int i = 0; i < fields.size(); i++)
				if (fields[i].name == field)
					column = i;
		}
	} else {
		column = int(table.columns.indexOf(binding.column));
	}
	if (column < 0 && !input && !table.columns.isEmpty()) {
		column = 0; // a stinger's picture (no title input to ask): the first column
	}
	const int row = binding.row >= 0 ? binding.row : source->selectedRow();
	const QString value = table.value(row, column);
	if (!binding.format.contains(QLatin1String("{0}")))
		return value;
	QString out = binding.format;
	return out.replace(QLatin1String("{0}"), value);
}

void Engine::applyDataSource(DataSource *source)
{
	for (const auto &owned : inputList) {
		Input *input = owned.get();
		if (input->type != InputType::Title)
			continue;
		QHash<QString, QString> values;
		const QHash<QString, TitleBinding> bindings = titleBindings(input);
		for (auto it = bindings.begin(); it != bindings.end(); ++it)
			if (it->source == source->id())
				values.insert(it.key(), bindingValue(input, it.key(), it.value()));
		if (!values.isEmpty())
			setTitleValues(input, values); // sends only what changed
	}
	refreshStingerData();
}

// A stinger's title pictures tied to a data source: what they show now.
StingerSettings Engine::resolvedStingerSettings(const StingerSettings &settings) const
{
	StingerSettings result = settings;
	for (auto it = settings.bindings.cbegin(); it != settings.bindings.cend(); ++it) {
		const QJsonObject &json = it.value();
		TitleBinding binding;
		binding.source = json["source"].toString();
		binding.table = json["table"].toString();
		binding.column = json["column"].toString(QStringLiteral("Auto"));
		binding.format = json["format"].toString(QStringLiteral("{0}"));
		binding.row = json["row"].toInt(-1);
		if (binding.linked()) {
			result.values[it.key()] = bindingValue(nullptr, it.key(), binding);
		}
	}
	return result;
}

// The stingers made from titles follow their data sources, also while they run (not from the start again).
void Engine::refreshStingerData()
{
	bool retry = false;
	auto apply = [&](obs_source_t *media, const StingerSettings &settings) {
		if (media && !settings.bindings.isEmpty() &&
		    !Stinger::setTitleValues(media, resolvedStingerSettings(settings).values)) {
			retry = true;
		}
	};
	for (const TransitionSlot &slot : transitionSlots) {
		const int n = TransitionEffects::stingerIndex(slot.typeId);
		if (n >= 0) {
			apply(slot.transition, stingerBanks[size_t(n)]);
		}
	}
	for (const auto &[name, transition] : effectTransitions) {
		const int n = TransitionEffects::stingerIndex(name);
		if (n >= 0) {
			apply(transition, stingerBanks[size_t(n)]);
		}
	}
	for (const auto &input : inputList) {
		if (input->type == InputType::List) {
			apply(input->listStingerMedia, input->listStinger);
		}
	}
	if (retry && !stingerDataRetryPending) {
		stingerDataRetryPending = true;
		QTimer::singleShot(100, this, [this] {
			stingerDataRetryPending = false;
			refreshStingerData();
		});
	}
}
