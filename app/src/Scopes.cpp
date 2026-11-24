#include "Scopes.hpp"

#include <QCoreApplication>
#include <QPainter>

#include <obs.h>
#include <graphics/vec4.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Scopes {

QString name(Mode mode)
{
	auto t = [](const char *s) { return QCoreApplication::translate("Scopes", s); };
	switch (mode) {
	case None:
		return t("None");
	case WaveformRgbPreview:
		return t("Waveform RGB + Preview");
	case WaveformRgb:
		return t("Waveform RGB");
	case WaveformYPreview:
		return t("Waveform Y + Preview");
	case WaveformY:
		return t("Waveform Y");
	case ParadeRgbPreview:
		return t("Parade RGB + Preview");
	case ParadeRgb:
		return t("Parade RGB");
	case VectorscopePreview:
		return t("Vectorscope + Preview");
	case Vectorscope:
		return t("Vectorscope");
	case VectorscopeWaveformY:
		return t("Vectorscope + Waveform Y");
	case VectorscopeWaveformYPreview:
		return t("Vectorscope + Waveform Y + Preview");
	case ModeCount:
		break;
	}
	return {};
}

bool withPicture(Mode mode)
{
	return mode == WaveformRgbPreview || mode == WaveformYPreview || mode == ParadeRgbPreview || mode == VectorscopePreview ||
	       mode == VectorscopeWaveformYPreview;
}

namespace {

constexpr int Levels = 256, Margin = 16, PanelH = Levels + 2 * Margin; // a waveform: 0..255 with room above / below

// BT.709 from 8-bit RGB.
inline float luma(int r, int g, int b)
{
	return 0.2126f * float(r) + 0.7152f * float(g) + 0.0722f * float(b);
}

// Counts to brightness: a few hits already show, many saturate.
inline float glow(uint32_t count, float gain)
{
	return 1.0f - std::exp(-float(count) * gain);
}

void addPixel(QImage &img, int x, int y, float r, float g, float b)
{
	uchar *p = img.scanLine(y) + x * 4;
	p[0] = uchar(std::min(255.0f, p[0] + r * 255.0f));
	p[1] = uchar(std::min(255.0f, p[1] + g * 255.0f));
	p[2] = uchar(std::min(255.0f, p[2] + b * 255.0f));
}

// A waveform panel (one channel or luma) at `left`, `width` columns wide: column = picture column,
// height = level (0 at the bottom).
void waveform(QImage &img, int left, int width, const uint8_t *rgba, int w, int h, int stride, int channel,
	      float cr, float cg, float cb)
{
	std::vector<uint32_t> counts(size_t(width) * Levels, 0);
	for (int y = 0; y < h; y++) {
		const uint8_t *row = rgba + size_t(y) * size_t(stride);
		for (int x = 0; x < w; x++) {
			const uint8_t *p = row + x * 4;
			const int v = channel < 0 ? int(luma(p[0], p[1], p[2]) + 0.5f) : p[channel];
			counts[size_t(x * width / w) * Levels + size_t(std::clamp(v, 0, 255))]++;
		}
	}
	const float gain = 2.5f * float(width) / float(w * h) * float(Levels); // about the same look at any size
	for (int c = 0; c < width; c++)
		for (int v = 0; v < Levels; v++)
			if (const uint32_t n = counts[size_t(c) * Levels + size_t(v)]) {
				const float k = glow(n, gain);
				addPixel(img, left + c, Margin + (Levels - 1 - v), cr * k, cg * k, cb * k);
			}
}

void waveformGraticule(QPainter &p, int left, int width)
{
	p.setPen(QColor(255, 255, 255, 60));
	for (int i = 0; i <= 4; i++) { // 0, 25, 50, 75, 100 %
		const int y = Margin + (Levels - 1) - (Levels - 1) * i / 4;
		p.drawLine(left, y, left + width - 1, y);
	}
	p.setPen(QColor(255, 255, 255, 28));
	for (int i = 1; i < 10; i += 2) { // the tens between
		const int y = Margin + (Levels - 1) - (Levels - 1) * i / 10;
		p.drawLine(left, y, left + width - 1, y);
	}
}

// Vectorscope in a size x size square at `left`: Cb across, Cr up; 75 % and 100 % colour-bar targets.
void vectorscope(QImage &img, QPainter &p, int left, int size, const uint8_t *rgba, int w, int h, int stride)
{
	const float half = float(size) / 2.0f, reach = half * 0.92f / 0.5f; // |Cb|, |Cr| up to 0.5 fills 92 %
	auto at = [&](float cb, float cr) { return QPointF(left + half + cb * reach, half - cr * reach); };
	auto chroma = [](float r, float g, float b, float *cb, float *cr) {
		const float y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
		*cb = (b - y) / 1.8556f;
		*cr = (r - y) / 1.5748f;
	};
	std::vector<uint32_t> counts(size_t(size) * size_t(size), 0);
	for (int y = 0; y < h; y++) {
		const uint8_t *row = rgba + size_t(y) * size_t(stride);
		for (int x = 0; x < w; x++) {
			const uint8_t *px = row + x * 4;
			float cb, cr;
			chroma(px[0] / 255.0f, px[1] / 255.0f, px[2] / 255.0f, &cb, &cr);
			const QPointF q = at(cb, cr);
			const int ix = int(q.x()) - left, iy = int(q.y());
			if (ix >= 0 && ix < size && iy >= 0 && iy < size)
				counts[size_t(iy) * size_t(size) + size_t(ix)]++;
		}
	}
	// Graticule first (under the trace): circle, axes, skin-tone line, targets.
	p.setRenderHint(QPainter::Antialiasing);
	p.setBrush(Qt::NoBrush);
	p.setPen(QColor(255, 255, 255, 55));
	p.drawEllipse(at(0, 0), reach * 0.5, reach * 0.5);
	p.drawLine(at(-0.5f, 0), at(0.5f, 0));
	p.drawLine(at(0, -0.5f), at(0, 0.5f));
	p.setPen(QColor(255, 190, 140, 90)); // skin tones lie along this line
	p.drawLine(at(0, 0), at(-0.5f * 0.55f, 0.5f * 0.83f));
	struct Bar { float r, g, b; QColor c; };
	const Bar bars[] = {{1, 0, 0, QColor(255, 70, 70)},  {1, 0, 1, QColor(255, 80, 255)}, {0, 0, 1, QColor(90, 120, 255)},
			    {0, 1, 1, QColor(80, 255, 255)}, {0, 1, 0, QColor(80, 255, 80)},  {1, 1, 0, QColor(255, 255, 80)}};
	for (const Bar &bar : bars)
		for (float level : {0.75f, 1.0f}) {
			float cb, cr;
			chroma(bar.r * level, bar.g * level, bar.b * level, &cb, &cr);
			const QPointF c = at(cb, cr);
			const double s = level == 1.0f ? 5.0 : 4.0;
			QColor col = bar.c;
			col.setAlpha(level == 1.0f ? 200 : 120);
			p.setPen(col);
			p.drawRect(QRectF(c.x() - s, c.y() - s, 2 * s, 2 * s));
		}
	p.setRenderHint(QPainter::Antialiasing, false);
	const float gain = 40.0f * float(size * size) / float(w * h) / 255.0f;
	for (int iy = 0; iy < size; iy++)
		for (int ix = 0; ix < size; ix++)
			if (const uint32_t n = counts[size_t(iy) * size_t(size) + size_t(ix)]) {
				const float k = glow(n, gain * 6.0f);
				addPixel(img, left + ix, iy, 0.45f * k, 1.0f * k, 0.55f * k);
			}
}

} // namespace

QImage render(Mode mode, const uint8_t *rgba, int w, int h, int stride)
{
	const int waveW = 512; // waveform width (picture columns are spread over it)
	int width = waveW;
	if (mode == Vectorscope || mode == VectorscopePreview)
		width = PanelH;
	else if (mode == VectorscopeWaveformY || mode == VectorscopeWaveformYPreview)
		width = PanelH + 8 + waveW;
	QImage img(width, PanelH, QImage::Format_RGBA8888);
	img.fill(QColor(8, 10, 12));
	QPainter p(&img);
	switch (mode) {
	case WaveformRgb:
	case WaveformRgbPreview:
		waveformGraticule(p, 0, waveW);
		p.end();
		waveform(img, 0, waveW, rgba, w, h, stride, 0, 1.0f, 0.25f, 0.25f);
		waveform(img, 0, waveW, rgba, w, h, stride, 1, 0.25f, 1.0f, 0.25f);
		waveform(img, 0, waveW, rgba, w, h, stride, 2, 0.3f, 0.4f, 1.0f);
		return img;
	case WaveformY:
	case WaveformYPreview:
		waveformGraticule(p, 0, waveW);
		p.end();
		waveform(img, 0, waveW, rgba, w, h, stride, -1, 0.55f, 1.0f, 0.6f);
		return img;
	case ParadeRgb:
	case ParadeRgbPreview: {
		const int third = waveW / 3;
		for (int k = 0; k < 3; k++)
			waveformGraticule(p, k * third + 2, third - 4);
		p.end();
		waveform(img, 0 * third + 2, third - 4, rgba, w, h, stride, 0, 1.0f, 0.3f, 0.3f);
		waveform(img, 1 * third + 2, third - 4, rgba, w, h, stride, 1, 0.3f, 1.0f, 0.3f);
		waveform(img, 2 * third + 2, third - 4, rgba, w, h, stride, 2, 0.35f, 0.45f, 1.0f);
		return img;
	}
	case Vectorscope:
	case VectorscopePreview:
		vectorscope(img, p, 0, PanelH, rgba, w, h, stride);
		return img;
	case VectorscopeWaveformY:
	case VectorscopeWaveformYPreview:
		waveformGraticule(p, PanelH + 8, waveW);
		vectorscope(img, p, 0, PanelH, rgba, w, h, stride);
		p.end();
		waveform(img, PanelH + 8, waveW, rgba, w, h, stride, -1, 0.55f, 1.0f, 0.6f);
		return img;
	case None:
	case ModeCount:
		break;
	}
	return {};
}

} // namespace Scopes

// --- The renderer ---------------------------------------------------------------------------------

ScopeRenderer::ScopeRenderer()
{
	worker = std::thread([this] { work(); });
}

ScopeRenderer::~ScopeRenderer()
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		quit = true;
	}
	wake.notify_all();
	if (worker.joinable())
		worker.join(); // it only waits or computes one small picture
	obs_enter_graphics();
	gs_texrender_destroy(texrender);
	gs_stagesurface_destroy(stage);
	gs_texture_destroy(texture);
	obs_leave_graphics();
}

void ScopeRenderer::work()
{
	for (;;) {
		std::vector<uint8_t> mine;
		int mode = 0;
		{
			std::unique_lock<std::mutex> lock(mutex);
			wake.wait(lock, [this] { return quit || !frame.empty(); });
			if (quit)
				return;
			mine.swap(frame);
			mode = frameMode;
		}
		QImage img = Scopes::render(Scopes::Mode(mode), mine.data(), CaptureWidth, CaptureHeight, CaptureWidth * 4);
		std::lock_guard<std::mutex> lock(mutex);
		result = std::move(img);
	}
}

void ScopeRenderer::capture(obs_source_t *source, bool mainTexture, uint32_t bw, uint32_t bh)
{
	const int mode = modeNow;
	if (!mode || (!source && !mainTexture) || ++frames % 3) // about 20 times a second at 60 fps
		return;
	// Last time's copy reached the CPU by now: hand it to the worker if it is free (never waits).
	if (staged && stage) {
		uint8_t *data = nullptr;
		uint32_t lineSize = 0;
		if (gs_stagesurface_map(stage, &data, &lineSize)) {
			std::unique_lock<std::mutex> lock(mutex, std::try_to_lock);
			if (lock.owns_lock() && frame.empty()) {
				frame.resize(size_t(CaptureWidth) * CaptureHeight * 4);
				for (int y = 0; y < CaptureHeight; y++)
					std::memcpy(frame.data() + size_t(y) * CaptureWidth * 4, data + size_t(y) * lineSize, size_t(CaptureWidth) * 4);
				frameMode = mode;
				lock.unlock();
				wake.notify_one();
			}
			gs_stagesurface_unmap(stage);
		}
		staged = false;
	}
	// This frame, small.
	if (!texrender)
		texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	if (!stage)
		stage = gs_stagesurface_create(CaptureWidth, CaptureHeight, GS_RGBA);
	gs_texrender_reset(texrender);
	if (!gs_texrender_begin(texrender, CaptureWidth, CaptureHeight))
		return;
	vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	gs_ortho(0.0f, float(bw), 0.0f, float(bh), -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	if (mainTexture)
		obs_render_main_texture();
	else
		obs_source_video_render(source);
	gs_blend_state_pop();
	gs_texrender_end(texrender);
	gs_stage_texture(stage, gs_texrender_get_texture(texrender));
	staged = true;
}

void ScopeRenderer::draw(int x, int y, int w, int h)
{
	QImage img;
	{
		std::unique_lock<std::mutex> lock(mutex, std::try_to_lock);
		if (lock.owns_lock() && !result.isNull())
			img = std::move(result);
	}
	if (!img.isNull()) {
		if (!texture || textureW != img.width() || textureH != img.height()) {
			gs_texture_destroy(texture);
			texture = gs_texture_create(uint32_t(img.width()), uint32_t(img.height()), GS_RGBA, 1, nullptr, GS_DYNAMIC);
			textureW = img.width();
			textureH = img.height();
		}
		if (texture)
			gs_texture_set_image(texture, img.constBits(), uint32_t(img.bytesPerLine()), false);
	}
	if (!texture || w < 4 || h < 4)
		return;
	const double s = std::min(double(w) / textureW, double(h) / textureH);
	const int dw = int(textureW * s), dh = int(textureH * s);
	gs_viewport_push();
	gs_projection_push();
	gs_set_viewport(x + (w - dw) / 2, y + (h - dh) / 2, dw, dh);
	gs_ortho(0.0f, float(textureW), 0.0f, float(textureH), -100.0f, 100.0f);
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), texture);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(texture, 0, uint32_t(textureW), uint32_t(textureH));
	gs_projection_pop();
	gs_viewport_pop();
}
