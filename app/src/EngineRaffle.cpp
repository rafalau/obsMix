// Raffle inputs (docs/32): a number from a range or a name from a list, drawn with a shuffle on the
// input's own screen (RaffleSource). The set-up is the source's "raffle" setting, so the project
// saves it and a clone copies it like any other setting.

#include "Engine.hpp"
#include "RaffleSource.hpp"

#include <QJsonDocument>

Input *Engine::addRaffleInput(RaffleSettings::Mode mode)
{
	RaffleSettings s;
	s.mode = mode;
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "raffle", QJsonDocument(s.toJson()).toJson(QJsonDocument::Compact).constData());
	return addInput(InputType::Raffle, mode == RaffleSettings::Mode::Names ? tr("Raffle (Names)") : tr("Raffle"),
			settings);
}

RaffleSettings Engine::raffle(const Input *input) const
{
	if (!input || input->type != InputType::Raffle)
		return {};
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	return RaffleSettings::fromJson(QJsonDocument::fromJson(obs_data_get_string(settings, "raffle")).object());
}

void Engine::setRaffle(Input *input, const RaffleSettings &s)
{
	if (!input || input->type != InputType::Raffle)
		return;
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "raffle", QJsonDocument(s.toJson()).toJson(QJsonDocument::Compact).constData());
	obs_source_update(input->source, settings);
	emit raffleChanged(input);
	emit stateChanged(); // autosave
}

bool Engine::raffleDraw(Input *input, QString *problem)
{
	QString why;
	if (!input || input->type != InputType::Raffle) {
		why = tr("Not a Raffle input.");
	} else if (RaffleSource::drawing(input->source)) {
		why = tr("A draw is still running.");
	} else {
		RaffleSettings s = raffle(input);
		Raffle::Draw draw;
		if (Raffle::draw(&s, &draw, &why)) {
			// The shuffle first: the new history waits for it to land.
			RaffleSource::draw(input->source, draw, s.style == RaffleSettings::Style::Wheel, s.spinSeconds * 1000);
			setRaffle(input, s);
			return true;
		}
	}
	if (problem)
		*problem = why;
	return false;
}

void Engine::raffleReset(Input *input)
{
	if (!input || input->type != InputType::Raffle)
		return;
	RaffleSettings s = raffle(input);
	s.reset();
	RaffleSource::stop(input->source);
	setRaffle(input, s);
}

bool Engine::raffleDrawing(const Input *input) const
{
	return input && input->type == InputType::Raffle && RaffleSource::drawing(input->source);
}
