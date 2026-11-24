#pragma once

#include "Title.hpp"

#include <QVector>
#include <QWidget>

#include <functional>

class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class TitleCanvas;
class TitleProperties;
class TitleAnimationPanel;

// Where an element is in the title: the index at each level (top level first).
using ElementPath = QVector<int>;

namespace TitleModel {
Title::Element *at(Title::Document &doc, const ElementPath &path);
const Title::Element *at(const Title::Document &doc, const ElementPath &path);
QVector<Title::Element> *siblings(Title::Document &doc, const ElementPath &path); // the list holding it
void move(Title::Element &e, double dx, double dy); // a group moves with everything in it
ElementPath find(const Title::Document &doc, const QString &name);
} // namespace TitleModel

// Title Designer (docs/14): obsMix's own GC designer, opened from the red menu, laid out like
// Photoshop: top bar (file, undo, preview), options bar of the selected item, tool column with
// icons and names on the left, the title in the middle (drag, resize, turn, draw with a tool,
// zoom) over the animation timeline, properties and layers on the right. Opens .obstitle and
// .gtzip, saves .obstitle (JSON). One window for the whole app.
class TitleDesigner : public QWidget {
	Q_OBJECT

public:
	static void showWindow(QWidget *parent, const QString &file = QString());
	// Closes the window if open (asks about unsaved changes); false if the operator kept it.
	static bool closeWindow();

	const Title::Document &document() const { return doc; }
	// The selection: one item (the one Properties and the options bar show) and, with Shift / Ctrl,
	// more (TitleDesignerSelection.cpp). select() makes it just that one item.
	const ElementPath &selection() const { return current; }
	const Title::Element *selected() const { return TitleModel::at(doc, current); }
	void select(const ElementPath &path);
	QVector<ElementPath> selectedPaths() const; // all of them (an item inside a selected group: only the group)
	bool isSelected(const ElementPath &path) const;
	void toggleSelected(const ElementPath &path); // Shift / Ctrl + click
	void setSelection(const ElementPath &primary, const QVector<ElementPath> &all); // from the layers list
	void moveSelected(double dx, double dy, const QString &mergeKey); // every selected item that is not locked
	enum class Align { Left, HCentre, Right, Top, VCentre, Bottom, DistributeH, DistributeV };
	// Two or more items: to each other (the box around them); one: to the title.
	void align(Align how);

	// Every change goes through here: kept for undo, then the window redraws. Edits with the same
	// non-empty `mergeKey` in a row (a drag, typing) are one undo step.
	void change(const std::function<void(Title::Document &)> &edit, const QString &mergeKey = QString());
	// Changes the selected element.
	void changeSelected(const std::function<void(Title::Element &)> &edit, const QString &mergeKey = QString());
	QString uniqueName(const QString &base) const;
	void endMerge() { mergeKey.clear(); }
	void deleteSelected();
	void duplicateSelected();

signals:
	void documentChanged();
	void selectionChanged();

protected:
	void closeEvent(QCloseEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;

private:
	explicit TitleDesigner(QWidget *parent);
	QWidget *buildTools();
	QWidget *buildLayers();
	QWidget *buildStatus();
	QWidget *panel(const QString &title, QWidget *content);
	void chooseTool(int kind);
	void addElement(Title::Element::Kind kind, const QRectF &drawn);
	void addImage();
	void undo();
	void redo();
	void newTitle();
	void openTitle();
	void openFile(const QString &path);
	void save(bool askName);
	bool confirmDiscard();
	void refreshLayers();      // rebuilds the list (the document changed)
	void markCurrentLayer();   // only marks the selected item (selection changed)
	void layersDropped(const QString &dragged);
	void updateTitle();

	Title::Document doc;
	QString path;     // .obstitle being edited; empty: new
	bool dirty = false;
	ElementPath current;
	QVector<ElementPath> others; // more selected items (Shift / Ctrl), besides `current`
	void dropStaleSelection();   // after a change: paths that no longer exist go
	QVector<Title::Document> undoStack, redoStack;
	QString mergeKey;
	bool rebuilding = false;

	TitleCanvas *canvas = nullptr;
	TitleProperties *properties = nullptr;
	TitleAnimationPanel *animations = nullptr;
	QTreeWidget *layers = nullptr;
	class QButtonGroup *toolGroup = nullptr;
	QPushButton *undoButton = nullptr;
	QPushButton *redoButton = nullptr;
	QLabel *sizeLabel = nullptr;
};
