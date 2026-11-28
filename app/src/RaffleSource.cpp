#include "RaffleSource.hpp"

#include "Raffle.hpp"

#include <obs-module.h>
#include <graphics/vec4.h>
#include <util/platform.h>

#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QJsonDocument>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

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

// The screen is laid out for a 1920-wide page and scaled to the output (s = width / 1920).
constexpr double Pi = 3.14159265358979323846;
constexpr double PageWidth = 1920.0;
constexpr int MaxTexts = 8;           // text pictures kept (the shuffle shows one, the next is drawn ahead)
constexpr double ConfettiMs = 15000.0; // falling, the last 2.5 s fading out
constexpr double ConfettiFadeMs = 2500.0;

const QColor TextColour(0x02, 0x06, 0x17);
const QColor ChipText(0x1e, 0x29, 0x3b);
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
	bool operator==(const Display &o) const { return names == o.names && value == o.value && history == o.history; }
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
};

struct RaffleData {
	std::shared_ptr<State> state = std::make_shared<State>();
};

double seconds(uint64_t from, uint64_t to)
{
	return to > from ? double(to - from) / 1e9 : 0.0;
}

double scaleOf(uint32_t cx)
{
	return cx / PageWidth;
}

QFont screenFont(double pixels)
{
	QFont f;
	f.setFamilies({QStringLiteral("Roboto"), QStringLiteral("Arial"), QStringLiteral("Helvetica"),
		       QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans")});
	f.setWeight(QFont::Black);
	f.setPixelSize(std::max(1, int(std::lround(pixels))));
	f.setStyleStrategy(QFont::PreferAntialias);
	return f;
}

// Font size of the value: a number very big (26 % of the width), a name like a headline.
double valuePixels(bool names, uint32_t cx)
{
	return names ? 96.0 * scaleOf(cx) : 0.26 * cx;
}

QImage gpuImage(const QImage &image)
{
	return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
}

// The page background: a light diagonal gradient with a teal and a blue glow.
QImage drawBackground(uint32_t cx, uint32_t cy)
{
	QImage image(int(cx), int(cy), QImage::Format_RGBA8888_Premultiplied);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	const double s = scaleOf(cx);
	// 135 degrees: from the top left to the bottom right, as long as the box seen on that diagonal.
	const QPointF centre(cx / 2.0, cy / 2.0);
	const double half = (cx + cy) * std::sqrt(0.5) / 2.0;
	const QPointF dir(std::sqrt(0.5), std::sqrt(0.5));
	QLinearGradient linear(centre - dir * half, centre + dir * half);
	linear.setColorAt(0.0, QColor(0xe0, 0xf2, 0xfe));
	linear.setColorAt(0.48, QColor(0xcc, 0xfb, 0xf1));
	linear.setColorAt(1.0, QColor(0xdb, 0xea, 0xfe));
	p.fillRect(image.rect(), linear);
	auto glow = [&](double fx, double fy, double radius, QColor colour) {
		QRadialGradient g(QPointF(cx * fx, cy * fy), radius * s);
		g.setColorAt(0.0, colour);
		colour.setAlphaF(0.0f);
		g.setColorAt(1.0, colour);
		p.fillRect(image.rect(), g);
	};
	glow(0.82, 0.22, 480.0, QColor(59, 130, 246, 77)); // blue under
	glow(0.18, 0.18, 544.0, QColor(45, 212, 191, 87)); // teal on top
	return image;
}

// The value: one line for a number (smaller if it does not fit), names wrapped to the width.
QImage drawText(const QString &value, bool names, uint32_t cx)
{
	const double s = scaleOf(cx);
	const double maxWidth = cx - 32.0 * s;
	double pixels = valuePixels(names, cx);
	QFont font = screenFont(pixels);
	QFontMetricsF fm(font);
	if (!names) {
		const double w = fm.horizontalAdvance(value);
		if (w > maxWidth) {
			pixels *= maxWidth / w;
			font = screenFont(pixels);
			fm = QFontMetricsF(font);
		}
	}
	int flags = int(Qt::AlignHCenter | Qt::AlignTop);
	if (names)
		flags |= int(Qt::TextWordWrap);
	const QRectF bound = fm.boundingRect(QRectF(0, 0, maxWidth, 1e6), flags, value);
	const int w = std::max(1, int(std::ceil(bound.width())) + 8);
	// At least 1.1 lines high, as the page keeps the value's box.
	const int h = std::max(int(std::ceil(bound.height())), int(std::ceil(1.1 * pixels)));
	QImage image(w, h, QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setFont(font);
	p.setPen(TextColour);
	p.drawText(QRectF(0, 0, w, bound.height()), flags, value);
	return image;
}

// The numbers drawn, as small round chips in rows (at most 896 wide), centred.
QImage drawHistory(const QStringList &history, uint32_t cx)
{
	const double s = scaleOf(cx);
	const double chip = 36.0 * s, gap = 8.0 * s, maxWidth = std::min(896.0 * s, cx - 32.0 * s);
	const QFont font = screenFont(14.0 * s);
	const QFontMetricsF fm(font);
	struct Item {
		QString text;
		double w;
	};
	std::vector<std::vector<Item>> rows(1);
	double rowWidth = 0.0;
	for (const QString &number : history) {
		const double w = std::max(chip, fm.horizontalAdvance(number) + 14.0 * s);
		if (!rows.back().empty() && rowWidth + gap + w > maxWidth) {
			rows.emplace_back();
			rowWidth = 0.0;
		}
		rowWidth += (rows.back().empty() ? 0.0 : gap) + w;
		rows.back().push_back({number, w});
	}
	const int w = int(std::ceil(maxWidth)) + 4;
	const int h = int(std::ceil(rows.size() * chip + (rows.size() - 1) * gap)) + 4;
	QImage image(w, h, QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setFont(font);
	double y = 2.0;
	for (const auto &row : rows) {
		double width = 0.0;
		for (const Item &item : row)
			width += item.w;
		width += gap * double(row.size() - 1);
		double x = (w - width) / 2.0;
		for (const Item &item : row) {
			const QRectF r(x, y, item.w, chip);
			p.setPen(QPen(QColor(255, 255, 255, 204), std::max(1.0, s)));
			p.setBrush(QColor(255, 255, 255, 179));
			p.drawRoundedRect(r, chip / 2.0, chip / 2.0);
			p.setPen(ChipText);
			p.drawText(r, Qt::AlignCenter, item.text);
			x += item.w + gap;
		}
		y += chip + gap;
	}
	return image;
}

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
		{
			std::unique_lock<std::mutex> lock(state->mutex);
			auto due = [&] {
				return !state->alive || !state->wantTexts.isEmpty() || state->backgroundCx != state->cx ||
				       state->backgroundCy != state->cy || state->historyDrawn != state->shown.history ||
				       state->historyCx != state->cx;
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
		}
		// A size change makes every picture again: the old text pictures are dropped below.
		QImage background = needBackground ? gpuImage(drawBackground(cx, cy)) : QImage();
		QImage historyImage = needHistory && !history.isEmpty() ? gpuImage(drawHistory(history, cx)) : QImage();
		QImage textImage = text.isEmpty() ? QImage() : gpuImage(drawText(text, names, cx));

		Texture bg, hist, txt;
		obs_enter_graphics();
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
		for (Text &t : state->texts)
			drop.push_back(t.tex.texture);
		state->texts.clear();
		state->background = {};
		state->history = {};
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
	if (!d.names)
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

	const bool previousSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);

	drawTexture(state->background, 0, 0, 1.0f, 1.0f, image, opacity);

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

void RaffleSource::draw(obs_source_t *source, const QStringList &shuffle, const QString &winner)
{
	State *state = stateOf(source);
	if (!state)
		return;
	const std::vector<double> times = swapTimes();
	// The shuffled values, the sample gone through again (reshuffled) when it runs out.
	QStringList sequence;
	QStringList round;
	std::mt19937 random(std::random_device{}());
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
		state->confettiNs = 0;
		state->confetti.clear();
	}
	state->wake.notify_one();
}
