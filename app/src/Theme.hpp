#pragma once

#include <QColor>
#include <QString>

// "Novo visual" (branch novo-visual): graphite with a violet accent, rounded, broadcast tally colours
// (Preview green, Program red). The names stay as before so the code does not change.
namespace Theme {

inline const QColor Background{0x11, 0x13, 0x18};
inline const QColor Bar{0x0B, 0x0D, 0x11};
inline const QColor Button{0x22, 0x27, 0x33};
inline const QColor TransitionButton{0x26, 0x2C, 0x38};
inline const QColor PreviewOrange{0x22, 0xC5, 0x5E}; // Preview: green
inline const QColor ProgramGreen{0xEF, 0x44, 0x44};  // Program (on air): red
inline const QColor InputBlue{0x2C, 0x32, 0x40};     // an input that is neither: neutral
inline const QColor InputButtons{0x23, 0x29, 0x35};
inline const QColor OutputsTab{0x7C, 0x5C, 0xFF};
inline const QColor TBar{0x7C, 0x5C, 0xFF};
inline const QColor StatusGreen{0x4A, 0xDE, 0x80};
inline const QColor Accent{0x7C, 0x5C, 0xFF};

inline const QColor CategoryColors[] = {
	{0x8B, 0x00, 0x00}, {0x00, 0x64, 0x00}, {0xFF, 0x8C, 0x00},
	{0x80, 0x00, 0x80}, {0x00, 0x87, 0xFF}, {0x26, 0x26, 0xA8},
};

inline QString styleSheet()
{
	return QStringLiteral(R"(
QWidget { background: #111318; color: #E7EAF0; font-family: "Inter", "Cantarell", "Segoe UI", "Helvetica Neue", Arial, sans-serif; font-size: 10pt; }
QWidget#bar { background: #0B0D11; }
QPushButton { background: #222733; border: 1px solid #2C3240; border-radius: 6px; padding: 4px 10px; color: #E7EAF0; }
QPushButton:hover { background: #2B3140; border-color: #3A4152; }
QPushButton:pressed { background: #1A1E26; }
QPushButton:checked { background: #7C5CFF; border-color: #9B82FF; color: #FFFFFF; }
QPushButton:disabled { color: #5B6373; background: #1A1E26; border-color: #222733; }
QPushButton#transition { background: #1F2430; border: 1px solid #2E3545; border-radius: 8px; font-size: 10pt; font-weight: 600; }
QPushButton#transition:hover { background: #2A3040; border-color: #7C5CFF; }
QPushButton#transition:pressed { background: #7C5CFF; }
QPushButton#cutButton { background: #7C5CFF; border: 1px solid #9B82FF; border-radius: 8px; font-weight: 700; color: #FFFFFF; }
QPushButton#cutButton:hover { background: #8E72FF; }
QPushButton#cutButton:pressed { background: #6346E6; }
QPushButton#overlayButton { background: #1F2430; border: 1px solid #2E3545; border-radius: 8px; padding: 0; font-weight: 600; }
QPushButton#overlayButton:hover { border-color: #7C5CFF; }
QPushButton#overlayButton:checked { background: #F59E0B; border-color: #FBBF24; color: #111318; }
QWidget#bar QPushButton#barButton { background: transparent; border: 1px solid transparent; border-radius: 6px; font-weight: 600; color: #C9CFDA; }
QWidget#bar QPushButton#barButton:hover { background: #1F2430; border-color: #2E3545; color: #FFFFFF; }
QWidget#bar QPushButton#barButton:checked { background: #7C5CFF; color: #FFFFFF; }
QPushButton#category { padding: 2px 12px; font-weight: 600; border-radius: 11px; }
QLabel#monitorHeader { font-size: 10pt; font-weight: 600; padding-left: 10px; }
QLabel#timecode { background: transparent; color: #FFFFFF; font-family: "JetBrains Mono", "Cascadia Mono", "DejaVu Sans Mono", monospace; font-size: 12pt; qproperty-alignment: AlignCenter; }
QLabel#status { background: #0B0D11; color: #8A93A3; padding-left: 10px; }
QMenu { background: #1A1E26; border: 1px solid #2C3240; border-radius: 8px; padding: 4px; }
QMenu::item { padding: 6px 18px; border-radius: 5px; }
QMenu::item:selected { background: #7C5CFF; }
QMenu::item:disabled { color: #5B6373; }
QMenu::separator { height: 1px; background: #2C3240; margin: 4px 8px; }
QScrollArea { border: none; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: #2F3542; min-height: 30px; border-radius: 3px; }
QScrollBar::handle:vertical:hover { background: #4A5263; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: #2F3542; min-width: 30px; border-radius: 3px; }
QSlider::groove:horizontal { height: 4px; background: #2C3240; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #7C5CFF; border-radius: 2px; }
QSlider::handle:horizontal { background: #FFFFFF; width: 12px; margin: -5px 0; border-radius: 6px; }
QSlider::groove:vertical { width: 4px; background: #2C3240; border-radius: 2px; }
QSlider::handle:vertical { background: #FFFFFF; height: 12px; margin: 0 -5px; border-radius: 6px; }
QSlider#tbar::groove:horizontal { height: 10px; background: #0B0D11; border: 1px solid #2C3240; border-radius: 5px; }
QSlider#tbar::sub-page:horizontal { background: #7C5CFF; border-radius: 5px; }
QSlider#tbar::handle:horizontal { background: #E7EAF0; width: 18px; margin: -12px 0; border-radius: 6px; border: 2px solid #7C5CFF; }
QSlider#tbar::groove:vertical { width: 10px; background: #0B0D11; border-radius: 5px; }
QSlider#tbar::handle:vertical { background: #E7EAF0; height: 40px; margin: 0 -16px; border-radius: 6px; }
QLineEdit, QComboBox, QSpinBox { background: #0B0D11; border: 1px solid #2C3240; border-radius: 6px; padding: 4px 8px; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: #7C5CFF; }
QCheckBox, QRadioButton { spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 16px; height: 16px; border: 2px solid #8A93A3; background: #0B0D11; }
QCheckBox::indicator { border-radius: 4px; }
QRadioButton::indicator { border-radius: 9px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: #7C5CFF; }
QCheckBox::indicator:checked { background: #7C5CFF; border-color: #7C5CFF; image: url(:/obsmix/check.svg); }
QRadioButton::indicator:checked { background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5, stop:0 #FFFFFF, stop:0.35 #FFFFFF, stop:0.45 #7C5CFF, stop:1 #7C5CFF); border-color: #7C5CFF; }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { border-color: #3A4152; background: #15181E; }
QCheckBox::indicator:checked:disabled { background: #463A80; border-color: #463A80; }
QCheckBox:disabled, QRadioButton:disabled { color: #5B6373; }
QDialog { background: #111318; }
QSplitter::handle { background: #0B0D11; image: none; }
QSplitter::handle:hover { background: #7C5CFF; }
)");
}

} // namespace Theme
