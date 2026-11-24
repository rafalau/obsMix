#pragma once

#include <QDialog>
#include <QIcon>
#include <QWidget>

class QCheckBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;

// The look of windows (Settings, Input Settings, Audio Settings, Input Select): a dark menu
// on the left, the chosen page on a white panel, a dark footer with the buttons. docs/13.
class PageDialog : public QDialog {
	Q_OBJECT

public:
	// The shared look (dark menu, page, footer), for windows built without this class.
	static const char *styleSheet();

	explicit PageDialog(QWidget *parent = nullptr);

	int addPage(const QString &title, QWidget *page, const QIcon &icon = {});
	void setPage(int index);
	int page() const;
	// Footer: left to right; callers add their widgets and a stretch where they want it.
	QHBoxLayout *footerLayout() const { return footerRow; }
	QPushButton *addFooterButton(const QString &text);

signals:
	void pageChanged(int index);

protected:
	QListWidget *menu = nullptr;
	QStackedWidget *pages = nullptr;

private:
	QWidget *footer = nullptr;
	QHBoxLayout *footerRow = nullptr;
};

// A settings page laid out: labels right-aligned in a column, fields beside them.
class FormPage : public QWidget {
	Q_OBJECT

public:
	explicit FormPage(QWidget *parent = nullptr);

	// Label (bold for the main settings) + field. Returns the label.
	QLabel *addRow(const QString &label, QWidget *field, bool bold = false);
	QLabel *addRow(const QString &label, QHBoxLayout *fields, bool bold = false);
	void addField(QWidget *field); // in the field column, no label (check boxes...)
	void addWide(QWidget *widget); // across both columns
	void addSpacing(int pixels = 14);
	QLabel *addNote(const QString &text); // grey hint under the fields

private:
	QGridLayout *grid;
	int row = 0;
};
