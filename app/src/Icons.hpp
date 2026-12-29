#pragma once

#include <QColor>
#include <QIcon>

// Flat vector icons drawn with QPainter in one style (solid white glyphs), so they look
// the same on every platform instead of depending on emoji fonts.
class QPainter;
class QRectF;

namespace Icons {

enum class Glyph {
	Play,
	Pause,
	Previous,
	Next,
	Loop,
	Gear,
	Monitor,
	Search,
	Speaker,
	SpeakerMuted,
	Headphones,
	Close,
	Follow,
	Menu,
	Stats,
	Grid,
	Camera,
	Lock,
	Unlock,
	ColourBars,
	Layout,
	Pin,      // panel docked in the main window
	Unpinned, // panel floating in its own window
	// Add Input types
	Video,
	List,
	Image,
	Photos, // two pictures stacked (Photos input)
	Stream, // an antenna sending waves (Stream / SRT input)
	Microphone, // Audio Input
	Colour,
	Browser,
	Raffle, // a ticket (Raffle input)
	// Title Editor: what fills a field
	Database,
	Clock,
	Stopwatch,
	// Small arrows: menus (caret) and moving items (up / down)
	Plus,
	Minus,
	CaretDown,
	CaretUp,
	ArrowUp,
	ArrowDown,
	// Title Designer (IconsDesigner.cpp)
	Pointer,
	TextTool,
	Square,
	Circle,
	TriangleShape,
	QrCode,
	Folder,
	Copy,
	Trash,
	Eye,
	EyeOff,
	Undo,
	Redo,
	FileNew,
	FolderOpen,
	Save,
	Fit,
	AlignLeft,
	AlignCentre,
	AlignRight,
	AlignJustify,
	Bold,
	Italic,
	TextColour, // the letter A over a free strip (the caller paints the colour there)
	Hand,
	// Aligning items to each other (Title Designer): a reference line and two blocks.
	ObjAlignLeft,
	ObjAlignHCentre,
	ObjAlignRight,
	ObjAlignTop,
	ObjAlignVCentre,
	ObjAlignBottom,
	DistributeH,
	DistributeV,
};

QIcon icon(Glyph glyph, const QColor &colour = Qt::white);
// The Title Designer glyphs (IconsDesigner.cpp), drawn in the 24x24 box like the others.
void drawDesignerGlyph(QPainter &painter, Glyph glyph, const QColor &colour);
// Draws a glyph into `rect` (any size) with a painter already set up.
void paint(QPainter &painter, Glyph glyph, const QRectF &rect, const QColor &colour = Qt::white);

} // namespace Icons
