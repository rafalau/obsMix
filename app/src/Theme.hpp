#pragma once

#include <QColor>
#include <QString>

// "Novo visual" (branch novo-visual): graphite with a violet accent, rounded, broadcast tally colours
// (Preview green, Program red). The names stay as before so the code does not change.
namespace Theme {

inline const QColor Background{0x23, 0x26, 0x2E};
inline const QColor Bar{0x1B, 0x1D, 0x23};
inline const QColor Button{0x3A, 0x40, 0x50};
inline const QColor TransitionButton{0x3A, 0x40, 0x50};
inline const QColor PreviewOrange{0x16, 0xA3, 0x4A}; // Preview: green
inline const QColor ProgramGreen{0xDC, 0x26, 0x26};  // Program (on air): red
inline const QColor InputBlue{0x4A, 0x51, 0x63};     // an input that is neither: neutral
inline const QColor InputButtons{0x3F, 0x45, 0x53};
inline const QColor OutputsTab{0x8B, 0x6C, 0xFF};
inline const QColor TBar{0x8B, 0x6C, 0xFF};
inline const QColor StatusGreen{0x4A, 0xDE, 0x80};
inline const QColor Accent{0x8B, 0x6C, 0xFF};

inline const QColor CategoryColors[] = {
	{0x8B, 0x00, 0x00}, {0x00, 0x64, 0x00}, {0xFF, 0x8C, 0x00},
	{0x80, 0x00, 0x80}, {0x00, 0x87, 0xFF}, {0x26, 0x26, 0xA8},
};

inline QString styleSheet()
{
	return QStringLiteral(R"(
QWidget { background: #23262E; color: #E7EAF0; font-family: "Inter", "Cantarell", "Segoe UI", "Helvetica Neue", Arial, sans-serif; font-size: 10pt; }
QWidget#bar { background: #1B1D23; }
QPushButton { background: #3A4050; border: 1px solid #4A5163; border-radius: 6px; padding: 4px 10px; color: #E7EAF0; }
QPushButton:hover { background: #464C5C; border-color: #565D6E; }
QPushButton:pressed { background: #343945; }
QPushButton:checked { background: #8B6CFF; border-color: #A994FF; color: #FFFFFF; }
QPushButton:disabled { color: #7A8292; background: #343945; border-color: #3A4050; }
QPushButton#transition { background: #3A4050; border: 1px solid #4A5163; border-radius: 8px; font-size: 10pt; font-weight: 600; }
QPushButton#transition:hover { background: #464C5C; border-color: #8B6CFF; }
QPushButton#transition:pressed { background: #8B6CFF; }
QPushButton#cutButton { background: #8B6CFF; border: 1px solid #A994FF; border-radius: 8px; font-weight: 700; color: #FFFFFF; }
QPushButton#cutButton:hover { background: #9C80FF; }
QPushButton#cutButton:pressed { background: #7458F0; }
QPushButton#overlayButton { background: #3A4050; border: 1px solid #4A5163; border-radius: 8px; padding: 0; font-weight: 600; }
QPushButton#overlayButton:hover { border-color: #8B6CFF; }
QPushButton#overlayButton:checked { background: #F59E0B; border-color: #FBBF24; color: #23262E; }
QWidget#bar QPushButton#barButton { background: transparent; border: 1px solid transparent; border-radius: 6px; font-weight: 600; color: #E9ECF2; }
QWidget#bar QPushButton#barButton:hover { background: #3A4050; border-color: #4A5163; color: #FFFFFF; }
QWidget#bar QPushButton#barButton:checked { background: #8B6CFF; color: #FFFFFF; }
QPushButton#category { padding: 2px 14px; font-weight: 600; border: none; border-top-left-radius: 8px; border-top-right-radius: 8px; border-bottom-left-radius: 0; border-bottom-right-radius: 0; }
QLabel#monitorHeader { font-size: 10pt; font-weight: 600; padding-left: 10px; }
QLabel#timecode { background: transparent; color: #FFFFFF; font-family: "JetBrains Mono", "Cascadia Mono", "DejaVu Sans Mono", monospace; font-size: 12pt; qproperty-alignment: AlignCenter; }
QLabel#status { background: #1B1D23; color: #A3ABBA; padding-left: 10px; }
QMenu { background: #343945; border: 1px solid #4A5163; border-radius: 8px; padding: 4px; }
QMenu::item { padding: 6px 18px; border-radius: 5px; }
QMenu::item:selected { background: #8B6CFF; }
QMenu::item:disabled { color: #7A8292; }
QMenu::separator { height: 1px; background: #4A5163; margin: 4px 8px; }
QScrollArea { border: none; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: #565D6E; min-height: 30px; border-radius: 3px; }
QScrollBar::handle:vertical:hover { background: #6A7285; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: #565D6E; min-width: 30px; border-radius: 3px; }
QSlider::groove:horizontal { height: 4px; background: #4A5163; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #8B6CFF; border-radius: 2px; }
QSlider::handle:horizontal { background: #FFFFFF; width: 12px; margin: -5px 0; border-radius: 6px; }
QSlider::groove:vertical { width: 4px; background: #4A5163; border-radius: 2px; }
QSlider::handle:vertical { background: #FFFFFF; height: 12px; margin: 0 -5px; border-radius: 6px; }
QSlider#tbar::groove:horizontal { height: 10px; background: #1B1D23; border: 1px solid #4A5163; border-radius: 5px; }
QSlider#tbar::sub-page:horizontal { background: #8B6CFF; border-radius: 5px; }
QSlider#tbar::handle:horizontal { background: #E7EAF0; width: 18px; margin: -12px 0; border-radius: 6px; border: 2px solid #8B6CFF; }
QSlider#tbar::groove:vertical { width: 10px; background: #1B1D23; border-radius: 5px; }
QSlider#tbar::handle:vertical { background: #E7EAF0; height: 40px; margin: 0 -16px; border-radius: 6px; }
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { background: #1B1D23; border: 1px solid #4A5163; border-radius: 6px; padding: 4px 8px; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus { border-color: #8B6CFF; }
/* the list opens under the select, as a list (Fusion put it over the select, the chosen item on the field: far outside it) */
QComboBox { combobox-popup: 0; }
QComboBox:hover { border-color: #6A7285; }
QComboBox:focus, QComboBox:on { border-color: #8B6CFF; }
/* a thin chevron inside the field, instead of the system's button over the rounded border */
QComboBox::drop-down { border: none; background: transparent; width: 26px; }
QComboBox::down-arrow { image: url(:/obsmix/chevron.svg); width: 14px; height: 14px; }
QComboBox QLineEdit { background: transparent; border: none; padding: 0; }
QComboBox QAbstractItemView { background: #1B1D23; border: 1px solid #4A5163; outline: 0; padding: 4px; selection-background-color: #8B6CFF; selection-color: #FFFFFF; }
QComboBox QAbstractItemView::item { min-height: 24px; padding: 2px 8px; border-radius: 4px; }
QComboBox QAbstractItemView::item:hover { background: #3A4050; }
QComboBox QAbstractItemView::item:selected { background: #8B6CFF; color: #FFFFFF; }
QAbstractSpinBox::up-button, QAbstractSpinBox::down-button { border: none; background: transparent; width: 22px; }
QAbstractSpinBox::up-arrow { image: url(:/obsmix/chevron-up.svg); width: 10px; height: 10px; }
QAbstractSpinBox::down-arrow { image: url(:/obsmix/chevron.svg); width: 10px; height: 10px; }
QCheckBox, QRadioButton { spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 16px; height: 16px; border: 2px solid #A3ABBA; background: #1B1D23; }
QCheckBox::indicator { border-radius: 4px; }
QRadioButton::indicator { border-radius: 9px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: #8B6CFF; }
QCheckBox::indicator:checked { background: #8B6CFF; border-color: #8B6CFF; image: url(:/obsmix/check.svg); }
QRadioButton::indicator:checked { background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5, stop:0 #FFFFFF, stop:0.35 #FFFFFF, stop:0.45 #8B6CFF, stop:1 #8B6CFF); border-color: #8B6CFF; }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { border-color: #565D6E; background: #2C3039; }
QCheckBox::indicator:checked:disabled { background: #5A4C99; border-color: #5A4C99; }
QCheckBox:disabled, QRadioButton:disabled { color: #7A8292; }
QDialog { background: #23262E; }
QSplitter::handle { background: #1B1D23; image: none; }
QSplitter::handle:hover { background: #8B6CFF; }
)");
}

} // namespace Theme
