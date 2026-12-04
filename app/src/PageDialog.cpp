#include "PageDialog.hpp"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

// Structure (menu, page, footer) with a modern dark look that matches the main window:
// rounded fields, a blue accent for focus/selection, the default button as the primary action.
const char *StyleSheet = R"(
QDialog { background: #1B1D23; }
QListWidget#menu { background: #1B1D23; border: none; border-right: 1px solid #2C3039; outline: 0;
	font-size: 10pt; padding: 10px 8px; }
QListWidget#menu::item { height: 34px; padding-left: 10px; color: #A3ABBA; border: none; border-radius: 6px; margin: 1px 0; }
QListWidget#menu::item:hover:!selected { background: #1F252C; color: #FFFFFF; }
QListWidget#menu::item:selected { background: #3A2F6B; color: #FFFFFF; border-left: 3px solid #8B6CFF; }
QStackedWidget#pages, QStackedWidget#pages QWidget { background: #23262E; color: #E7EAF0; }
QStackedWidget#pages QLabel#info { background: #2C3039; color: #FFFFFF; padding: 9px 10px; font-size: 10pt; border-radius: 6px; }
QStackedWidget#pages QLabel#machine { color: #B9A8FF; font-weight: 600; }
QStackedWidget#pages QLabel#ndiLogo { font-size: 24pt; font-weight: 900; color: #FFFFFF; }
QStackedWidget#pages QLabel#hint { color: #8A949F; }
QStackedWidget#pages QLabel#heading { font-weight: 600; color: #FFFFFF; }
QStackedWidget#pages QCheckBox, QStackedWidget#pages QRadioButton { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border: 2px solid #A3ABBA; border-radius: 3px; background: #1B1D23; }
QCheckBox::indicator:hover { border-color: #8B6CFF; }
QCheckBox::indicator:checked { background: #8B6CFF; border-color: #8B6CFF; image: url(:/obsmix/check.svg); }
QCheckBox::indicator:disabled { background: #1F2228; border-color: #343945; }
QCheckBox::indicator:checked:disabled { background: #4B3A99; border-color: #4B3A99; }
QStackedWidget#pages QCheckBox:disabled, QStackedWidget#pages QLabel:disabled { color: #6A7285; }
QStackedWidget#pages QPushButton { background: #3A4050; border: 1px solid #4A5163; border-radius: 6px; color: #FFFFFF;
	padding: 5px 14px; min-width: 90px; min-height: 18px; }
QStackedWidget#pages QPushButton:hover { background: #3F4553; border-color: #565D6E; }
QStackedWidget#pages QPushButton:pressed { background: #2A2E37; }
QStackedWidget#pages QPushButton:checked { background: #3A2F6B; border-color: #8B6CFF; }
QStackedWidget#pages QPushButton:disabled { color: #6A7285; background: #2A2E37; border-color: #343945; }
QStackedWidget#pages QPushButton#tab { background: #8B6CFF; color: #FFFFFF; border: none; font-weight: 600; min-width: 150px; min-height: 24px; }
QStackedWidget#pages QPushButton#swatch { border-radius: 6px; min-width: 40px; max-width: 40px; min-height: 36px; padding: 0; }
QStackedWidget#pages QLineEdit, QStackedWidget#pages QComboBox, QStackedWidget#pages QSpinBox, QStackedWidget#pages QDoubleSpinBox {
	background: #1B1D23; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 4px 8px; min-height: 18px;
	selection-background-color: #8B6CFF; }
QStackedWidget#pages QLineEdit:focus, QStackedWidget#pages QComboBox:focus, QStackedWidget#pages QSpinBox:focus,
QStackedWidget#pages QDoubleSpinBox:focus { border-color: #8B6CFF; }
QStackedWidget#pages QLineEdit:disabled, QStackedWidget#pages QComboBox:disabled, QStackedWidget#pages QSpinBox:disabled { background: #1F2228; color: #6A7285; }
QComboBox::drop-down { border: none; width: 26px; }
QComboBox::down-arrow { image: url(:/obsmix/chevron.svg); width: 12px; height: 12px; }
QAbstractSpinBox::up-button, QAbstractSpinBox::down-button { border: none; width: 22px; background: transparent; }
QAbstractSpinBox::up-arrow { image: url(:/obsmix/chevron-up.svg); width: 10px; height: 10px; }
QAbstractSpinBox::down-arrow { image: url(:/obsmix/chevron.svg); width: 10px; height: 10px; }
QStackedWidget#pages QComboBox QAbstractItemView { background: #23262E; color: #FFFFFF; border: 1px solid #4A5163;
	selection-background-color: #3A2F6B; outline: 0; }
QStackedWidget#pages QListWidget { background: #1B1D23; color: #E7EAF0; border: 1px solid #343945; border-radius: 6px; outline: 0; padding: 4px; }
QStackedWidget#pages QListWidget::item { padding: 4px 6px; border-radius: 4px; }
QStackedWidget#pages QListWidget::item:hover:!selected { background: #222930; }
QStackedWidget#pages QListWidget::item:selected { background: #3A2F6B; color: #FFFFFF; }
QStackedWidget#pages QScrollArea { border: 1px solid #343945; border-radius: 6px; }
QStackedWidget#pages QToolButton#source { background: transparent; color: #E7EAF0; border: 2px solid transparent; border-radius: 8px; padding: 3px; }
QStackedWidget#pages QToolButton#source:hover { background: #2C3039; }
QStackedWidget#pages QToolButton#source:checked { border-color: #8B6CFF; background: #3A2F6B; }
QStackedWidget#pages QSlider::groove:horizontal { height: 4px; background: #4A5163; border-radius: 2px; }
QStackedWidget#pages QSlider::sub-page:horizontal { background: #8B6CFF; border-radius: 2px; }
QStackedWidget#pages QSlider::handle:horizontal { background: #FFFFFF; width: 14px; margin: -5px 0; border-radius: 7px; }
QStackedWidget#pages QSlider::groove:vertical { width: 4px; background: #4A5163; border-radius: 2px; }
QStackedWidget#pages QSlider::add-page:vertical { background: #8B6CFF; border-radius: 2px; }
QStackedWidget#pages QSlider::handle:vertical { background: #FFFFFF; height: 14px; margin: 0 -5px; border-radius: 7px; }
QStackedWidget#pages QScrollBar:vertical { background: transparent; width: 10px; }
QStackedWidget#pages QScrollBar::handle:vertical { background: #3A444E; border-radius: 4px; min-height: 30px; margin: 2px; }
QStackedWidget#pages QScrollBar::add-line, QStackedWidget#pages QScrollBar::sub-line { height: 0; }
QStackedWidget#pages QTabBar::tab { background: transparent; color: #A3ABBA; padding: 6px 12px; border: none;
	border-bottom: 2px solid transparent; }
QStackedWidget#pages QTabBar::tab:hover { color: #FFFFFF; }
QStackedWidget#pages QTabBar::tab:selected { color: #FFFFFF; border-bottom-color: #8B6CFF; }
QWidget#footer { background: #1F2228; border-top: 1px solid #2C3039; }
QWidget#footer QLabel, QWidget#footer QCheckBox { background: transparent; color: #A3ABBA; }
QWidget#footer QComboBox { background: #1B1D23; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 3px 8px; min-width: 64px; }
QWidget#footer QComboBox QAbstractItemView { background: #23262E; color: #FFFFFF; selection-background-color: #3A2F6B; }
QWidget#footer QPushButton { background: #3A4050; border: 1px solid #4A5163; border-radius: 6px; font-weight: 600;
	min-width: 96px; min-height: 30px; }
QWidget#footer QPushButton:hover { background: #3F4553; }
QWidget#footer QPushButton:default { background: #8B6CFF; border-color: #8B6CFF; }
QWidget#footer QPushButton:default:hover { background: #A994FF; }
)";

} // namespace

const char *PageDialog::styleSheet()
{
	return StyleSheet;
}

PageDialog::PageDialog(QWidget *parent) : QDialog(parent)
{
#if !defined(_WIN32) && !defined(__APPLE__)
	// GNOME attaches a modal dialog to its parent: moving it moved the main window too, and it could not
	// go to another monitor. As a utility window it still stays over the main window and is still modal
	// (Qt blocks the other windows), but moves on its own.
	setWindowFlags((windowFlags() & ~Qt::WindowType_Mask) | Qt::Tool);
#endif
	setStyleSheet(StyleSheet);

	menu = new QListWidget(this);
	menu->setObjectName("menu");
	menu->setFixedWidth(210);
	menu->setIconSize(QSize(22, 22));
	menu->setFocusPolicy(Qt::NoFocus);
	menu->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

	pages = new QStackedWidget(this);
	pages->setObjectName("pages");

	footer = new QWidget(this);
	footer->setObjectName("footer");
	footer->setAttribute(Qt::WA_StyledBackground);
	footer->setFixedHeight(58);
	footerRow = new QHBoxLayout(footer);
	footerRow->setContentsMargins(16, 0, 16, 0);
	footerRow->setSpacing(12);

	auto *right = new QVBoxLayout;
	right->setContentsMargins(0, 0, 0, 0);
	right->setSpacing(0);
	right->addWidget(pages, 1);
	right->addWidget(footer);
	auto *layout = new QHBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(menu);
	layout->addLayout(right, 1);

	connect(menu, &QListWidget::currentRowChanged, this, [this](int index) {
		if (index < 0)
			return;
		pages->setCurrentIndex(index);
		emit pageChanged(index);
	});
}

int PageDialog::addPage(const QString &title, QWidget *page, const QIcon &icon)
{
	new QListWidgetItem(icon, title, menu);
	return pages->addWidget(page);
}

void PageDialog::setPage(int index)
{
	menu->setCurrentRow(qBound(0, index, menu->count() - 1));
}

int PageDialog::page() const
{
	return pages->currentIndex();
}

QPushButton *PageDialog::addFooterButton(const QString &text)
{
	auto *button = new QPushButton(text, footer);
	footerRow->addWidget(button);
	return button;
}

FormPage::FormPage(QWidget *parent) : QWidget(parent)
{
	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(28, 24, 28, 20);
	grid = new QGridLayout;
	grid->setHorizontalSpacing(14);
	grid->setVerticalSpacing(11);
	grid->setColumnMinimumWidth(0, 210);
	grid->setColumnStretch(2, 1);
	outer->addLayout(grid);
	outer->addStretch(1);
}

QLabel *FormPage::addRow(const QString &label, QWidget *field, bool bold)
{
	auto *l = new QLabel(label, this);
	l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	if (bold)
		l->setObjectName("heading");
	field->setMinimumWidth(qMax(field->minimumWidth(), 160));
	grid->addWidget(l, row, 0);
	grid->addWidget(field, row, 1);
	row++;
	return l;
}

QLabel *FormPage::addRow(const QString &label, QHBoxLayout *fields, bool bold)
{
	auto *holder = new QWidget(this);
	fields->setContentsMargins(0, 0, 0, 0);
	holder->setLayout(fields);
	return addRow(label, holder, bold);
}

void FormPage::addField(QWidget *field)
{
	grid->addWidget(field, row++, 1, 1, 2);
}

void FormPage::addWide(QWidget *widget)
{
	grid->addWidget(widget, row++, 0, 1, 3);
}

void FormPage::addSpacing(int pixels)
{
	grid->setRowMinimumHeight(row++, pixels);
}

QLabel *FormPage::addNote(const QString &text)
{
	auto *note = new QLabel(text, this);
	note->setObjectName("hint");
	note->setWordWrap(true);
	addField(note);
	return note;
}
