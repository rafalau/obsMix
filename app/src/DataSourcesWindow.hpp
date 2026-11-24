#pragma once

#include "DataSource.hpp"

#include <QDialog>
#include <QPointer>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;

// "Data Sources" window: "+" to add (Excel/CSV, JSON), a tab per source, the source's
// address and errors, its rows (click one to select it: every title bound to the source takes
// it), and at the bottom ⏮ ⏭, Auto Next + seconds, Loop, pause and "Update data every N ms".
// Non-modal, one for the whole app. docs/14.
class DataSourcesWindow : public QDialog {
	Q_OBJECT

public:
	DataSourcesWindow(DataSources *sources, QWidget *parent = nullptr);

	// Shows the window (one for the whole app; brought forward if already open).
	static void showWindow(DataSources *sources, QWidget *parent);
	// Add / edit dialog ("Edit Data Source"). Returns false on Cancel.
	static bool editSettings(QWidget *parent, DataSource::Settings *settings, bool adding);

private:
	void rebuildTabs();
	void showSource(DataSource *source);
	void refreshTable();
	void refreshSelection();
	void refreshStatus();
	void addSource(DataSource::Type type);

	DataSources *sources;
	QPointer<DataSource> current;
	QHBoxLayout *tabRow = nullptr;
	QButtonGroup *tabGroup = nullptr;
	QLabel *location = nullptr;
	QLabel *error = nullptr;
	QComboBox *tableBox = nullptr;
	QTableWidget *grid = nullptr;
	QPushButton *autoNext = nullptr;
	QSpinBox *seconds = nullptr;
	QPushButton *loop = nullptr;
	QPushButton *pause = nullptr;
	QSpinBox *refreshMs = nullptr;
	QList<QMetaObject::Connection> sourceConnections;
	bool updating = false;
};
