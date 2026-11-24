#pragma once

#include <QColor>
#include <QString>

// Palette sampled from the reference screenshot (docs/02-layout-janela-principal.md).
namespace Theme {

inline const QColor Background{0x1E, 0x23, 0x28};
inline const QColor Bar{0x0A, 0x0F, 0x14};
inline const QColor Button{0x29, 0x30, 0x38};
inline const QColor TransitionButton{0x40, 0x4B, 0x56};
inline const QColor PreviewOrange{0xFF, 0x8C, 0x00};
inline const QColor ProgramGreen{0x00, 0x64, 0x00};
inline const QColor InputBlue{0x1A, 0x3C, 0x75};
inline const QColor InputButtons{0x18, 0x30, 0x5E};
inline const QColor OutputsTab{0x00, 0x6B, 0xB7};
inline const QColor TBar{0x65, 0x65, 0x65};
inline const QColor StatusGreen{0x00, 0xFF, 0x00};

inline const QColor CategoryColors[] = {
	{0x8B, 0x00, 0x00}, {0x00, 0x64, 0x00}, {0xFF, 0x8C, 0x00},
	{0x80, 0x00, 0x80}, {0x00, 0x87, 0xFF}, {0x26, 0x26, 0xA8},
};

inline QString styleSheet()
{
	return QStringLiteral(R"(
QWidget { background: #1E2328; color: #FFFFFF; font-family: "Segoe UI", "Helvetica Neue", Arial, sans-serif; font-size: 10pt; }
QWidget#bar { background: #0A0F14; }
QPushButton { background: #293038; border: none; padding: 4px 10px; color: #FFFFFF; }
QPushButton:hover { background: #36404A; }
QPushButton:pressed { background: #1A2027; }
QPushButton:checked { background: #006400; }
QPushButton#transition { background: #404B56; border: 1px solid #56616C; font-size: 10pt; font-weight: 600; }
QPushButton#transition:hover { background: #4C5966; }
QPushButton#transition:pressed { background: #36404A; }
QPushButton#overlayButton { background: #404B56; border: 1px solid #56616C; padding: 0; font-weight: 600; }
QPushButton#overlayButton:hover { background: #4C5966; }
QPushButton#overlayButton:checked { background: #FF8C00; border-color: #FFB04D; }
QWidget#bar QPushButton#barButton { border: 1px solid #3A434C; font-weight: 600; }
QWidget#bar QPushButton#barButton:hover { background: #36404A; }
QPushButton#category { padding: 2px 6px; font-weight: 600; }
QLabel#monitorHeader { font-size: 11pt; padding-left: 10px; }
QLabel#timecode { background: #14181C; color: #FFFFFF; font-family: "Cascadia Mono", "Consolas", "Menlo", monospace; font-size: 12pt; qproperty-alignment: AlignCenter; }
QLabel#status { background: #0A0F14; padding-left: 8px; }
QMenu { background: #293038; border: 1px solid #0A0F14; }
QMenu::item:selected { background: #1A3C75; }
QMenu::item:disabled { color: #5F6873; }
QScrollArea { border: none; }
QScrollBar:vertical { background: #0A0F14; width: 12px; }
QScrollBar::handle:vertical { background: #404B56; min-height: 30px; }
QSlider::groove:horizontal { height: 4px; background: #404B56; }
QSlider::handle:horizontal { background: #C8C8C8; width: 10px; margin: -8px 0; }
QSlider::groove:vertical { width: 4px; background: #404B56; }
QSlider::handle:vertical { background: #C8C8C8; height: 12px; margin: 0 -8px; }
QSlider#tbar::groove:vertical { width: 10px; background: #0A0F14; }
QSlider#tbar::handle:vertical { background: #656565; height: 40px; margin: 0 -16px; }
QLineEdit, QComboBox, QSpinBox { background: #0A0F14; border: 1px solid #404B56; padding: 3px; }
QCheckBox, QRadioButton { spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 16px; height: 16px; border: 2px solid #AEB7C2; background: #0A0F14; }
QCheckBox::indicator { border-radius: 3px; }
QRadioButton::indicator { border-radius: 9px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: #3B8EF0; }
QCheckBox::indicator:checked { background: #3B8EF0; border-color: #3B8EF0; image: url(:/obsmix/check.svg); }
QRadioButton::indicator:checked { background: qradialgradient(cx:0.5, cy:0.5, radius:0.5, fx:0.5, fy:0.5, stop:0 #FFFFFF, stop:0.35 #FFFFFF, stop:0.45 #3B8EF0, stop:1 #3B8EF0); border-color: #3B8EF0; }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { border-color: #4A5560; background: #161A1F; }
QCheckBox::indicator:checked:disabled { background: #2C4A70; border-color: #2C4A70; }
QCheckBox:disabled, QRadioButton:disabled { color: #6F7A85; }
QDialog { background: #1E2328; }
/* Splitter between the monitors and the inputs: a dark, barely visible gap (no white line). */
QSplitter::handle { background: #14181C; image: none; }
QSplitter::handle:hover { background: #2A323B; }
)");
}

} // namespace Theme
