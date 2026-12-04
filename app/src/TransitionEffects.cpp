#include "TransitionEffects.hpp"

namespace {

QString key(const QString &name)
{
	QString k = name.toLower();
	k.remove(QLatin1Char(' '));
	return k;
}

} // namespace

const std::vector<TransitionEffect> &TransitionEffects::list()
{
	static const std::vector<TransitionEffect> effects = {
		{"Fade", "Fade", "", "fade_transition"},
		{"Merge", "Merge", "", "obsmix_merge_transition"},
		{"Cut", "Cut", "", "cut_transition"},
		{"FadeToBlack", "Fade to Black", "", "fade_to_color_transition"},
		{"Stinger", "Stinger", "", "obs_stinger_transition"},

		{"Zoom", "Zoom", "3D", "obsmix_zoom_transition"},
		{"CrossZoom", "Cross Zoom", "3D", "obsmix_cross_zoom_transition"},
		{"Fly", "Fly", "3D", "obsmix_fly_transition"},
		{"FlyRotate", "Fly Rotate", "3D", "obsmix_fly_rotate_transition"},
		{"Cube", "Cube", "3D", "obsmix_cube_transition"},
		{"CubeZoom", "Cube Zoom", "3D", "obsmix_cube_zoom_transition"},

		{"Wipe", "Wipe", "Wipe", "wipe_transition", "linear-h.png"},
		{"WipeReverse", "Wipe Reverse", "Wipe", "wipe_transition", "linear-h.png", true},
		{"VerticalWipe", "Vertical Wipe", "Wipe", "wipe_transition", "linear-v.png"},
		{"VerticalWipeReverse", "Vertical Wipe Reverse", "Wipe", "wipe_transition", "linear-v.png", true},
		{"DiagonalWipe", "Diagonal Wipe", "Wipe", "wipe_transition", "linear-topleft.png"},
		{"DiagonalWipeReverse", "Diagonal Wipe Reverse", "Wipe", "wipe_transition", "linear-topright.png"},
		{"BarnDoor", "Barn Door", "Wipe", "wipe_transition", "barndoor-v.png"},
		{"BarnDoorHorizontal", "Barn Door Horizontal", "Wipe", "wipe_transition", "barndoor-h.png"},
		{"BarnDoorDiagonal", "Barn Door Diagonal", "Wipe", "wipe_transition", "barndoor-topleft.png"},
		{"Box", "Box", "Wipe", "wipe_transition", "box-topleft.png"},
		{"Iris", "Iris", "Wipe", "wipe_transition", "iris.png"},
		{"Square", "Square", "Wipe", "wipe_transition", "square.png"},
		{"Clock", "Clock", "Wipe", "wipe_transition", "clock.png"},
		{"Fan", "Fan", "Wipe", "wipe_transition", "fan.png"},
		{"Spiral", "Spiral", "Wipe", "wipe_transition", "spiral.png"},
		{"Burst", "Burst", "Wipe", "wipe_transition", "burst.png"},
		{"Blinds", "Blinds", "Wipe", "wipe_transition", "blinds-h.png"},
		{"Strips", "Strips", "Wipe", "wipe_transition", "strips-v.png"},
		{"Stripes", "Stripes", "Wipe", "wipe_transition", "stripes.png"},
		{"Curtain", "Curtain", "Wipe", "wipe_transition", "curtain.png"},
		{"Checkerboard", "Checkerboard", "Wipe", "wipe_transition", "checkerboard-small.png"},
		{"Squares", "Squares", "Wipe", "wipe_transition", "squares.png"},
		{"Circles", "Circles", "Wipe", "wipe_transition", "circles.png"},
		{"Zigzag", "Zigzag", "Wipe", "wipe_transition", "zigzag-h.png"},
		{"ParallelZigzag", "Parallel Zigzag", "Wipe", "wipe_transition", "parallel-zigzag-h.png"},
		{"Waves", "Waves", "Wipe", "wipe_transition", "sinus9.png"},
		{"Cloud", "Cloud", "Wipe", "wipe_transition", "cloud.png"},
		{"Watercolor", "Watercolor", "Wipe", "wipe_transition", "watercolor.png"},
		{"Fractal", "Fractal", "Wipe", "wipe_transition", "fractal.png"},

		{"Slide", "Slide", "Slide", "slide_transition", nullptr, false, "left"},
		{"SlideReverse", "Slide Reverse", "Slide", "slide_transition", nullptr, false, "right"},
		{"VerticalSlide", "Vertical Slide", "Slide", "slide_transition", nullptr, false, "up"},
		{"VerticalSlideReverse", "Vertical Slide Reverse", "Slide", "slide_transition", nullptr, false, "down"},

		{"Swipe", "Swipe", "Swipe", "swipe_transition", nullptr, false, "left"},
		{"SwipeReverse", "Swipe Reverse", "Swipe", "swipe_transition", nullptr, false, "right"},
		{"VerticalSwipe", "Vertical Swipe", "Swipe", "swipe_transition", nullptr, false, "up"},
		{"VerticalSwipeReverse", "Vertical Swipe Reverse", "Swipe", "swipe_transition", nullptr, false, "down"},
	};
	return effects;
}

const TransitionEffect *TransitionEffects::find(const QString &name)
{
	const QString k = key(name);
	for (const TransitionEffect &e : list())
		if (k == key(QString::fromLatin1(e.name)))
			return &e;
	// Projects saved before the effects had names kept the libobs id: its first effect.
	for (const TransitionEffect &e : list())
		if (name == QLatin1String(e.id))
			return &e;
	return nullptr;
}

bool TransitionEffects::isStinger(const TransitionEffect &effect)
{
	return qstrcmp(effect.id, "obs_stinger_transition") == 0;
}

OBSSourceAutoRelease TransitionEffects::create(const TransitionEffect &effect, const QString &sourceName,
					       const StingerSettings &stinger)
{
	OBSDataAutoRelease settings = obs_data_create();
	if (effect.luma) {
		obs_data_set_string(settings, "luma_image", effect.luma);
		obs_data_set_bool(settings, "luma_invert", effect.invert);
	}
	if (effect.direction)
		obs_data_set_string(settings, "direction", effect.direction);
	if (isStinger(effect)) {
		obs_data_set_string(settings, "path", stinger.path.toUtf8().constData());
		obs_data_set_int(settings, "tp_type", 0); // the switch point in milliseconds
		obs_data_set_int(settings, "transition_point", stinger.pointMs);
		obs_data_set_bool(settings, "hw_decode", true);
		obs_data_set_bool(settings, "preload", true); // in memory: nothing read from disk on air
	}
	return obs_source_create_private(effect.id, sourceName.toUtf8().constData(), settings);
}
