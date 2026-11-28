#include "RaffleSource.hpp"

#include "Raffle.hpp"
#include "RafflePictures.hpp"
#include "RaffleWheel.hpp"

#include <obs-module.h>
#include <graphics/vec4.h>
#include <util/platform.h>

#include <QImage>
#include <QJsonDocument>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

namespace {

std::atomic<int> activeWorkers{0};
gs_effect_t *spriteEffect = nullptr; // graphics thread only

constexpr const char *SpriteEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float opacity;

sampler_state def_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertInOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertInOut VSDefault(VertInOut vert_in)
{
	VertInOut vert_out;
	vert_out.pos = mul(float4(vert_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = vert_in.uv;
	return vert_out;
}

float to_linear(float c)
{
	return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

// The picture is premultiplied sRGB: the colour is taken back out of the alpha before going linear
// (decoding the premultiplied value would darken whatever is see-through, like the history chips).
float4 PSDraw(VertInOut vert_in) : TARGET
{
	float4 c = image.Sample(def_sampler, vert_in.uv);
	if (c.a > 0.0) {
		float3 rgb = c.rgb / c.a;
		c.rgb = float3(to_linear(rgb.r), to_linear(rgb.g), to_linear(rgb.b)) * c.a;
	}
	return c * opacity;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(vert_in);
		pixel_shader  = PSDraw(vert_in);
	}
}
)";

constexpr double Pi = 3.14159265358979323846;
constexpr int MaxTexts = 8;           // text pictures kept (the shuffle shows one, the next is drawn ahead)
constexpr double ConfettiMs = 15000.0; // falling, the last 2.5 s fading out
constexpr double ConfettiFadeMs = 2500.0;

const uint32_t ConfettiColours[] = {0x0f766e, 0xea580c, 0xf59e0b, 0x2563eb, 0x7c3aed};

struct Texture {
	gs_texture_t *texture = nullptr;
	uint32_t cx = 0, cy = 0;
};

struct Text {
	QString value;
	bool names = false;
	Texture tex;
	uint64_t used = 0;
};

// What the screen shows when not drawing.
struct Display {
	bool names = false;
	QString value = QStringLiteral("--");
	QStringList history;
	bool wheel = false;  // the Wheel style: the entries on a wheel instead of the value
	QStringList entries; // Wheel: what is on it
};

struct Confetti {
	double x, y, size, speed, drift, rotation, spin;
	vec4 colour;
};

// Shared by the source and its worker thread (which may outlive the source for a moment).
struct State {
	std::mutex mutex;
	std::condition_variable wake;
	bool alive = true;
	uint32_t cx = 1920, cy = 1080;

	Display shown;
	Display pending; // settings that came during a draw: shown when it lands
	bool hasPending = false;

	// The draw
	bool drawing = false;
	uint64_t drawNs = 0;
	std::vector<double> swaps; // ms from the start of each change of the shuffled value
	QStringList sequence;      // the value from each swap
	QString winner;
	uint64_t confettiNs = 0;   // 0: none
	std::vector<Confetti> confetti;
	double pulse = 0.0; // 0..1 this frame (scale / opacity of the value)

	// Pictures: wanted by the video thread, drawn by the worker.
	QStringList wantTexts; // values with no picture yet (in the mode shown)
	Texture background;
	uint32_t backgroundCx = 0, backgroundCy = 0;
	Texture history;
	QStringList historyDrawn;  // the history in `history`
	uint32_t historyCx = 0;    // the output width it was drawn for
	std::vector<Text> texts;
	uint64_t frame = 0;
	QString lastText; // the value drawn last frame (kept on screen until the next one's picture is ready)
	bool lastNames = false;

	// Wheel (RaffleWheel): turned by `angle` degrees clockwise; a spin eases from angleFrom to angleTo.
	bool spinWheel = false;    // the draw running is a spin
	int spinMs = 8000;
	double angle = 0.0, angleFrom = 0.0, angleTo = 0.0;
	QStringList wheelEntries;  // on the wheel now
	bool wheelHold = false;    // after a spin: the wheel stays as it spun (winner included) until the next change
	bool landed = false;       // the winner's card is up
	uint64_t landNs = 0;
	Texture wheel, pointer, card;
	QStringList wheelDrawn;    // the entries in `wheel`
	int wheelD = 0, pointerD = 0; // the diameter they were drawn for
	QString cardWant, cardDrawn;
	uint32_t cardCx = 0;
};

struct RaffleData {
	std::shared_ptr<State> state = std::make_shared<State>();
};

double seconds(uint64_t from, uint64_t to)
{
	return to > from ? double(to - from) / 1e9 : 0.0;
}

using namespace RafflePictures; // scaleOf, valuePixels, the wheel size, the pictures


Texture upload(const QImage &image)
{
	Texture t;
	const uint8_t *bits = image.constBits();
	t.cx = uint32_t(image.width());
	t.cy = uint32_t(image.height());
	t.texture = gs_texture_create(t.cx, t.cy, GS_RGBA, 1, &bits, 0);
	return t;
}

void work(std::shared_ptr<State> state)
{
	for (;;) {
		uint32_t cx, cy;
		bool needBackground, needHistory;
		QStringList history;
		QString text;
		bool names = false;
		bool needWheel = false, needPointer = false, needCard = false;
		QStringList wheelEntries;
		QString card;
		int diameter = 0;
		{
			std::unique_lock<std::mutex> lock(state->mutex);
			auto wheelShown = [&] { return state->drawing ? state->spinWheel : state->shown.wheel; };
			auto due = [&] {
				const int d = wheelDiameter(state->cy);
				return !state->alive || !state->wantTexts.isEmpty() || state->backgroundCx != state->cx ||
				       state->backgroundCy != state->cy || state->historyDrawn != state->shown.history ||
				       state->historyCx != state->cx ||
				       (wheelShown() && (state->wheelDrawn != state->wheelEntries || state->wheelD != d ||
							 state->pointerD != d)) ||
				       (!state->cardWant.isEmpty() && (state->cardWant != state->cardDrawn || state->cardCx != state->cx));
			};
			state->wake.wait(lock, due);
			if (!state->alive)
				break;
			cx = state->cx;
			cy = state->cy;
			needBackground = state->backgroundCx != cx || state->backgroundCy != cy;
			history = state->shown.history;
			needHistory = state->historyDrawn != history || state->historyCx != cx;
			if (!state->wantTexts.isEmpty()) {
				text = state->wantTexts.takeFirst();
				names = state->shown.names;
			}
			diameter = wheelDiameter(cy);
			needWheel = wheelShown() && (state->wheelDrawn != state->wheelEntries || state->wheelD != diameter);
			needPointer = wheelShown() && state->pointerD != diameter;
			wheelEntries = state->wheelEntries;
			card = state->cardWant;
			needCard = !card.isEmpty() && (card != state->cardDrawn || state->cardCx != cx);
		}
		const double s = scaleOf(cx);
		QImage wheelImage = needWheel ? gpuImage(RaffleWheel::drawWheel(wheelEntries, diameter, s)) : QImage();
		QImage pointerImage = needPointer ? gpuImage(RaffleWheel::drawPointer(diameter, s)) : QImage();
		QImage cardImage = needCard ? gpuImage(RaffleWheel::drawWinner(card, int(cx * 0.8), s)) : QImage();
		// A size change makes every picture again: the old text pictures are dropped below.
		QImage background = needBackground ? gpuImage(drawBackground(cx, cy)) : QImage();
		QImage historyImage = needHistory && !history.isEmpty() ? gpuImage(drawHistory(history, cx)) : QImage();
		QImage textImage = text.isEmpty() ? QImage() : gpuImage(drawText(text, names, cx));

		Texture bg, hist, txt, wheelTex, pointerTex, cardTex;
		obs_enter_graphics();
		if (!wheelImage.isNull())
			wheelTex = upload(wheelImage);
		if (!pointerImage.isNull())
			pointerTex = upload(pointerImage);
		if (!cardImage.isNull())
			cardTex = upload(cardImage);
		if (!background.isNull())
			bg = upload(background);
		if (!historyImage.isNull())
			hist = upload(historyImage);
		if (!textImage.isNull())
			txt = upload(textImage);
		obs_leave_graphics();

		std::vector<gs_texture_t *> drop;
		{
			std::lock_guard<std::mutex> lock(state->mutex);
			if (needBackground) {
				drop.push_back(state->background.texture);
				state->background = bg;
				state->backgroundCx = cx;
				state->backgroundCy = cy;
				for (Text &t : state->texts)
					drop.push_back(t.tex.texture);
				state->texts.clear();
			}
			if (needWheel) {
				drop.push_back(state->wheel.texture);
				state->wheel = wheelTex;
				state->wheelDrawn = wheelEntries;
				state->wheelD = diameter;
			}
			if (needPointer) {
				drop.push_back(state->pointer.texture);
				state->pointer = pointerTex;
				state->pointerD = diameter;
			}
			if (needCard) {
				drop.push_back(state->card.texture);
				state->card = cardTex;
				state->cardDrawn = card;
				state->cardCx = cx;
			}
			if (needHistory) {
				drop.push_back(state->history.texture);
				state->history = hist;
				state->historyDrawn = history;
				state->historyCx = cx;
			}
			if (txt.texture) {
				if (!state->alive || cx != state->cx) {
					drop.push_back(txt.texture);
				} else {
					state->texts.push_back({text, names, txt, state->frame});
					// The least recently shown go (never the one on screen).
					while (int(state->texts.size()) > MaxTexts) {
						auto oldest = std::min_element(state->texts.begin(), state->texts.end(),
									       [](const Text &a, const Text &b) { return a.used < b.used; });
						drop.push_back(oldest->tex.texture);
						state->texts.erase(oldest);
					}
				}
			}
		}
		drop.erase(std::remove(drop.begin(), drop.end(), nullptr), drop.end());
		if (!drop.empty()) {
			obs_enter_graphics();
			for (gs_texture_t *t : drop)
				gs_texture_destroy(t);
			obs_leave_graphics();
		}
	}
	// The source is gone: its pictures with it.
	std::vector<gs_texture_t *> drop;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		drop.push_back(state->background.texture);
		drop.push_back(state->history.texture);
		for (const Texture &t : {state->wheel, state->pointer, state->card})
			drop.push_back(t.texture);
		for (Text &t : state->texts)
			drop.push_back(t.tex.texture);
		state->texts.clear();
		state->background = {};
		state->history = {};
		state->wheel = state->pointer = state->card = {};
	}
	obs_enter_graphics();
	for (gs_texture_t *t : drop)
		if (t)
			gs_texture_destroy(t);
	obs_leave_graphics();
	activeWorkers--;
}

Display displayOf(obs_data_t *settings)
{
	const RaffleSettings s =
		RaffleSettings::fromJson(QJsonDocument::fromJson(obs_data_get_string(settings, "raffle")).object());
	Display d;
	d.names = s.mode == RaffleSettings::Mode::Names;
	d.value = s.result.isEmpty() ? QStringLiteral("--") : s.result;
	d.wheel = s.style == RaffleSettings::Style::Wheel;
	if (d.wheel)
		d.entries = s.pool();
	else if (!d.names)
		for (int n : s.history)
			d.history << s.format(n);
	return d;
}

const char *raffleName(void *)
{
	return "obsMix Raffle";
}

void raffleUpdate(void *data, obs_data_t *settings)
{
	State *state = static_cast<RaffleData *>(data)->state.get();
	const Display d = displayOf(settings);
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		if (state->drawing) {
			state->pending = d;
			state->hasPending = true;
		} else {
			// A change after a spin: the wheel takes the entries left; the card stays only for the same result.
			state->landed = state->landed && d.wheel && d.value == state->cardWant;
			state->wheelHold = false;
			state->wheelEntries = d.entries;
			state->shown = d;
		}
	}
	state->wake.notify_one();
}

void *raffleCreate(obs_data_t *settings, obs_source_t *)
{
	auto *raffle = new RaffleData;
	obs_video_info ovi;
	if (obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
		raffle->state->cx = ovi.base_width;
		raffle->state->cy = ovi.base_height;
	}
	activeWorkers++;
	std::thread(work, raffle->state).detach();
	raffleUpdate(raffle, settings);
	return raffle;
}

void raffleDestroy(void *data)
{
	auto *raffle = static_cast<RaffleData *>(data);
	{
		std::lock_guard<std::mutex> lock(raffle->state->mutex);
		raffle->state->alive = false;
	}
	raffle->state->wake.notify_one();
	delete raffle; // the worker keeps the state and frees the pictures
}

uint32_t raffleWidth(void *data)
{
	State *state = static_cast<RaffleData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cx;
}

uint32_t raffleHeight(void *data)
{
	State *state = static_cast<RaffleData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cy;
}

std::vector<Confetti> makeConfetti(uint32_t cx, uint32_t cy)
{
	// In page units (1920 wide), as on the page; drawn scaled.
	const double s = scaleOf(cx);
	const double w = cx / s, h = cy / s;
	std::mt19937 random(std::random_device{}());
	auto uniform = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(random); };
	std::vector<Confetti> pieces(150);
	for (Confetti &c : pieces) {
		c.x = uniform(0, w);
		c.y = -20.0 - uniform(0, h * 0.4);
		c.size = 7.0 + uniform(0, 7);
		c.speed = 2.0 + uniform(0, 5);
		c.drift = -2.0 + uniform(0, 4);
		c.rotation = uniform(0, 360);
		c.spin = -8.0 + uniform(0, 16);
		const uint32_t rgb = ConfettiColours[std::uniform_int_distribution<int>(0, 4)(random)];
		vec4_from_rgba_srgb(&c.colour, 0xff000000u | ((rgb & 0xff) << 16) | (rgb & 0xff00) | ((rgb >> 16) & 0xff));
	}
	return pieces;
}

// The value on screen this frame; a draw that ran its time lands on the winner.
QString currentValue(State *state, uint64_t now)
{
	state->pulse = 0.0;
	if (!state->drawing)
		return state->shown.value;
	const double ms = seconds(state->drawNs, now) * 1000.0;
	if (ms >= RaffleSource::DrawMs || state->sequence.isEmpty()) {
		state->drawing = false;
		if (state->hasPending) {
			state->shown = state->pending;
			state->hasPending = false;
		}
		state->shown.value = state->winner;
		state->confettiNs = now;
		state->confetti = makeConfetti(state->cx, state->cy);
		state->wake.notify_one(); // the new history
		return state->winner;
	}
	const auto at = std::upper_bound(state->swaps.begin(), state->swaps.end(), ms);
	const int index = std::max(0, int(at - state->swaps.begin()) - 1);
	// The next one is drawn ahead, so it is ready when its turn comes.
	const QString &next = state->sequence[std::min(index + 1, int(state->sequence.size()) - 1)];
	const bool names = state->shown.names;
	const bool known = std::any_of(state->texts.begin(), state->texts.end(),
				       [&](const Text &t) { return t.value == next && t.names == names; });
	if (!known && !state->wantTexts.contains(next)) {
		state->wantTexts.append(next);
		state->wake.notify_one();
	}
	const double progress = ms / RaffleSource::DrawMs;
	state->pulse = std::max(0.0, std::sin(progress * Pi * 34.0)) * (1.0 - progress);
	return state->sequence[index];
}

const Text *findText(State *state, const QString &value, bool names)
{
	for (Text &t : state->texts)
		if (t.value == value && t.names == names) {
			t.used = state->frame;
			return &t;
		}
	return nullptr;
}

void drawTexture(const Texture &t, float x, float y, float scale, float opacity, gs_eparam_t *image, gs_eparam_t *alpha)
{
	if (!t.texture)
		return;
	gs_matrix_push();
	gs_matrix_translate3f(x, y, 0.0f);
	if (scale != 1.0f) {
		gs_matrix_translate3f(t.cx / 2.0f, t.cy / 2.0f, 0.0f);
		gs_matrix_scale3f(scale, scale, 1.0f);
		gs_matrix_translate3f(-(t.cx / 2.0f), -(t.cy / 2.0f), 0.0f);
	}
	gs_effect_set_texture(image, t.texture); // decoded in the shader (PSDraw)
	gs_effect_set_float(alpha, opacity);
	while (gs_effect_loop(spriteEffect, "Draw"))
		gs_draw_sprite(t.texture, 0, t.cx, t.cy);
	gs_matrix_pop();
}

void drawConfetti(State *state, uint64_t now)
{
	if (!state->confettiNs)
		return;
	const double ms = seconds(state->confettiNs, now) * 1000.0;
	if (ms >= ConfettiMs) {
		state->confettiNs = 0;
		state->confetti.clear();
		return;
	}
	const double left = ConfettiMs - ms;
	const float opacity = float(left < ConfettiFadeMs ? left / ConfettiFadeMs : 1.0);
	const double frames = ms / 1000.0 * 60.0; // the page moved them once per 60 Hz frame
	const float s = float(scaleOf(state->cx));
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	gs_eparam_t *colour = gs_effect_get_param_by_name(solid, "color");
	for (const Confetti &c : state->confetti) {
		const double y = c.y + c.speed * frames;
		if (y - c.size > state->cy / s)
			continue;
		vec4 premultiplied;
		vec4_mulf(&premultiplied, &c.colour, opacity);
		gs_matrix_push();
		gs_matrix_scale3f(s, s, 1.0f);
		gs_matrix_translate3f(float(c.x + c.drift * frames), float(y), 0.0f);
		gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, float((c.rotation + c.spin * frames) * Pi / 180.0));
		gs_matrix_translate3f(float(-c.size / 2.0), float(-c.size / 3.0), 0.0f);
		gs_effect_set_vec4(colour, &premultiplied);
		while (gs_effect_loop(solid, "Solid"))
			gs_draw_sprite(nullptr, 0, uint32_t(std::lround(c.size)), uint32_t(std::lround(c.size / 1.7)));
		gs_matrix_pop();
	}
}

void raffleTick(void *data, float)
{
	State *state = static_cast<RaffleData *>(data)->state.get();
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi) || !ovi.base_width || !ovi.base_height)
		return;
	std::lock_guard<std::mutex> lock(state->mutex);
	if (state->cx != ovi.base_width || state->cy != ovi.base_height) {
		state->cx = ovi.base_width;
		state->cy = ovi.base_height;
		state->wake.notify_one();
	}
}

// The Shuffle style: the value (shuffling while drawing) and the numbers drawn under it.
void drawValueScreen(State *state, uint64_t now, gs_eparam_t *image, gs_eparam_t *opacity)
{
	const QString value = currentValue(state, now);
	const bool names = state->shown.names;
	const Text *text = findText(state, value, names);
	if (!text) {
		if (!state->wantTexts.contains(value)) {
			state->wantTexts.prepend(value); // the one needed now goes first
			state->wake.notify_one();
		}
		text = findText(state, state->lastText, state->lastNames); // until it is ready
	} else {
		state->lastText = value;
	}
	state->lastNames = names;

	// The value and the history under it, centred a little above the middle (as on the page).
	const double s = scaleOf(state->cx);
	const bool showHistory = !names && state->history.texture && !state->historyDrawn.isEmpty();
	const double valueH = text ? text->tex.cy : valuePixels(names, state->cx) * 1.1;
	const double historyGap = 24.0 * s;
	const double total = valueH + (showHistory ? historyGap + state->history.cy : 0.0);
	const double top = (state->cy - 96.0 * s) / 2.0 - total / 2.0;
	if (text) {
		const float pulse = float(state->pulse);
		// The page dims the shuffling value to 82-100 % blending in sRGB; blending here is linear, where the
		// same look over a light background takes 1 - (1 - a)^2.2.
		const double pageOpacity = state->drawing ? 0.82 + pulse * 0.18 : 1.0;
		drawTexture(text->tex, float((state->cx - text->tex.cx) / 2.0), float(top), 1.0f + pulse * 0.045f,
			    float(1.0 - std::pow(1.0 - pageOpacity, 2.2)), image, opacity);
	}
	if (showHistory)
		drawTexture(state->history, float((state->cx - state->history.cx) / 2.0), float(top + valueH + historyGap), 1.0f,
			    1.0f, image, opacity);
}

// The Wheel style: the wheel turning (easing out over the spin time), the pointer, and the winner's card
// once it stops.
void drawWheelScreen(State *state, uint64_t now, gs_eparam_t *image, gs_eparam_t *opacity)
{
	if (state->drawing) {
		// The spin starts when its wheel is drawn (the entries may have just changed).
		if (state->wheelDrawn != state->wheelEntries || !state->wheel.texture)
			state->drawNs = now;
		const double p = std::min(1.0, seconds(state->drawNs, now) * 1000.0 / std::max(1, state->spinMs));
		state->angle = state->angleFrom + (state->angleTo - state->angleFrom) * (1.0 - std::pow(1.0 - p, 4.0));
		if (p >= 1.0) {
			state->drawing = false;
			state->angle = std::fmod(state->angleTo, 360.0);
			if (state->hasPending) {
				state->shown = state->pending; // the wheel keeps the winner's slice until the next change
				state->hasPending = false;
			}
			state->shown.value = state->winner;
			state->wheelHold = true;
			state->landed = true;
			state->landNs = now;
			state->confettiNs = now;
			state->confetti = makeConfetti(state->cx, state->cy);
		}
	}
	const Texture &wheel = state->wheel;
	const float x = float(state->cx / 2.0), y = float(wheelCentreY(state->cy));
	if (wheel.texture) {
		gs_matrix_push();
		gs_matrix_translate3f(x, y, 0.0f);
		gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, float(state->angle * Pi / 180.0));
		gs_matrix_translate3f(-(wheel.cx / 2.0f), -(wheel.cy / 2.0f), 0.0f);
		gs_effect_set_texture(image, wheel.texture);
		gs_effect_set_float(opacity, 1.0f);
		while (gs_effect_loop(spriteEffect, "Draw"))
			gs_draw_sprite(wheel.texture, 0, wheel.cx, wheel.cy);
		gs_matrix_pop();
	}
	// The pointer's tip reaches just into the slices.
	const double d = wheelDiameter(state->cy);
	if (state->pointer.texture)
		drawTexture(state->pointer, float(x - state->pointer.cx / 2.0), float(y - d / 2.0 + d * 0.04 - state->pointer.cy), 1.0f,
			    1.0f, image, opacity);
	// The winner's card pops up over the middle.
	if (state->landed && state->card.texture && state->cardDrawn == state->shown.value) {
		const double t = std::min(1.0, seconds(state->landNs, now) / 0.35);
		const double back = 1.0 + 2.7 * std::pow(t - 1.0, 3.0) + 1.7 * std::pow(t - 1.0, 2.0); // overshoots a little
		drawTexture(state->card, float(x - state->card.cx / 2.0), float(y - state->card.cy / 2.0), float(0.6 + 0.4 * back),
			    float(std::min(1.0, t * 2.0)), image, opacity);
	}
}

void raffleRender(void *data, gs_effect_t *)
{
	State *state = static_cast<RaffleData *>(data)->state.get();
	if (!spriteEffect) {
		char *errors = nullptr;
		spriteEffect = gs_effect_create(SpriteEffect, "obsmix_raffle_sprite.effect", &errors);
		if (!spriteEffect) {
			blog(LOG_WARNING, "[obsMix raffle] effect: %s", errors ? errors : "?");
			bfree(errors);
			return;
		}
	}
	gs_eparam_t *image = gs_effect_get_param_by_name(spriteEffect, "image");
	gs_eparam_t *opacity = gs_effect_get_param_by_name(spriteEffect, "opacity");

	std::lock_guard<std::mutex> lock(state->mutex); // contended only for the instant of a swap
	const uint64_t now = os_gettime_ns();
	state->frame++;
	const bool previousSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);

	drawTexture(state->background, 0, 0, 1.0f, 1.0f, image, opacity);
	if (state->drawing ? state->spinWheel : state->shown.wheel)
		drawWheelScreen(state, now, image, opacity);
	else
		drawValueScreen(state, now, image, opacity);
	drawConfetti(state, now);

	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previousSrgb);
}

State *stateOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), RaffleSource::SourceId) != 0)
		return nullptr;
	auto *raffle = static_cast<RaffleData *>(obs_obj_get_data(source));
	return raffle ? raffle->state.get() : nullptr;
}

// When the shuffled value changes (ms from the start): fast at first, slowing down to the end.
std::vector<double> swapTimes()
{
	std::vector<double> times;
	for (double t = 0.0; t < RaffleSource::DrawMs;) {
		times.push_back(t);
		const double p = t / RaffleSource::DrawMs;
		t += 26.0 + (1.0 - std::pow(1.0 - p, 3.0)) * 165.0;
	}
	return times;
}

} // namespace

void RaffleSource::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = raffleName;
	info.create = raffleCreate;
	info.destroy = raffleDestroy;
	info.update = raffleUpdate;
	info.get_width = raffleWidth;
	info.get_height = raffleHeight;
	info.video_tick = raffleTick;
	info.video_render = raffleRender;
	obs_register_source(&info);
}

void RaffleSource::waitForWorkers()
{
	for (int i = 0; i < 300 && activeWorkers > 0; i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	if (spriteEffect) {
		obs_enter_graphics();
		gs_effect_destroy(spriteEffect);
		spriteEffect = nullptr;
		obs_leave_graphics();
	}
}

void RaffleSource::draw(obs_source_t *source, const Raffle::Draw &d, bool wheel, int spinMs)
{
	State *state = stateOf(source);
	if (!state)
		return;
	std::mt19937 random(std::random_device{}());
	if (wheel) {
		const int slices = int(d.pool.size());
		const double offset = std::uniform_real_distribution<double>(-0.35, 0.35)(random); // not always the middle
		{
			std::lock_guard<std::mutex> lock(state->mutex);
			state->drawing = true;
			state->spinWheel = true;
			state->spinMs = spinMs;
			state->drawNs = os_gettime_ns();
			state->winner = d.winner;
			state->wheelEntries = d.pool;
			state->wheelHold = false;
			state->landed = false;
			state->cardWant = d.winner; // drawn now, shown when it stops
			state->angleFrom = std::fmod(state->angle, 360.0);
			state->angleTo = RaffleWheel::landingAngle(state->angleFrom, std::max(0, d.winnerIndex), slices, offset,
								   std::max(3, spinMs / 1000));
			state->confettiNs = 0;
			state->confetti.clear();
			state->hasPending = false;
		}
		state->wake.notify_one();
		return;
	}
	const std::vector<double> times = swapTimes();
	// The shuffled values, the sample gone through again (reshuffled) when it runs out.
	const QStringList &shuffle = d.shuffle;
	const QString &winner = d.winner;
	QStringList sequence;
	QStringList round;
	while (sequence.size() < qsizetype(times.size())) {
		if (round.isEmpty()) {
			round = shuffle.isEmpty() ? QStringList{winner} : shuffle;
			std::shuffle(round.begin(), round.end(), random);
		}
		sequence << round.takeFirst();
	}
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->drawing = true;
		state->spinWheel = false;
		state->drawNs = os_gettime_ns();
		state->swaps = times;
		state->sequence = sequence;
		state->winner = winner;
		state->confettiNs = 0;
		state->confetti.clear();
		state->hasPending = false;
		state->wantTexts.clear();
		for (int i = 0; i < 2 && i < sequence.size(); i++)
			state->wantTexts << sequence[i];
		state->wantTexts << winner;
	}
	state->wake.notify_one();
}

bool RaffleSource::drawing(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return false;
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->drawing;
}

void RaffleSource::stop(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->drawing = false;
		if (state->hasPending) {
			state->shown = state->pending;
			state->hasPending = false;
		}
		state->wheelHold = false;
		state->landed = false;
		state->wheelEntries = state->shown.entries;
		state->confettiNs = 0;
		state->confetti.clear();
	}
	state->wake.notify_one();
}
