#include "OpenPresetDialog.hpp"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

const char *Style = R"(
QDialog { background: #1B1D23; }
QLabel { color: #E7EAF0; background: transparent; }
QLabel#name { font-weight: 700; font-size: 11pt; }
QLabel#missing { color: #FF5A5A; font-weight: 700; }
QPushButton { background: #3A4050; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 6px; padding: 7px 18px;
	font-weight: 600; min-width: 90px; }
QPushButton:hover { background: #3F4553; }
QPushButton:disabled { color: #6B7580; }
QPushButton#open { background: #8B6CFF; border: none; }
QPushButton#open:hover { background: #A994FF; }
QTreeWidget { background: #FFFFFF; color: #111111; border: 1px solid #343945; outline: none; }
QTreeWidget::item { padding: 2px; }
QTreeWidget::item:selected { background: #E4DCFF; color: #111111; }
QHeaderView::section { background: #F2F4F6; color: #111111; border: none; border-right: 1px solid #DADDE1; padding: 3px 6px; }
)";

const QColor MissingColour(200, 0, 0);

// "video" -> "Video", as shown in the list.
QString typeLabel(const QString &type)
{
	static const QHash<QString, QString> names = {
		{"video", "Video"}, {"image", "Image"},   {"list", "List"},     {"colour", "Colour"}, {"title", "Title"},
		{"browser", "Web Browser"}, {"camera", "Camera"}, {"ndi", "NDI"},
	};
	return names.value(type, type.isEmpty() ? QString() : type.left(1).toUpper() + type.mid(1));
}

// The settings key that holds an input's file ("" when it has none: camera, colour, NDI...).
QString fileKey(const QJsonObject &input)
{
	const QString type = input["type"].toString();
	const QJsonObject s = input["settings"].toObject();
	if (type == QLatin1String("video"))
		return QStringLiteral("local_file");
	if (type == QLatin1String("image") || type == QLatin1String("title"))
		return QStringLiteral("file");
	if (type == QLatin1String("browser") && s["is_local_file"].toBool())
		return QStringLiteral("local_file");
	return {};
}

bool missing(const QString &path)
{
	return !path.isEmpty() && !QFileInfo(path).isFile();
}

} // namespace

OpenPresetDialog::OpenPresetDialog(const QString &path, const QJsonObject &project, QWidget *parent)
	: QDialog(parent), edited(project)
{
	setWindowTitle(tr("Open Preset - %1").arg(QFileInfo(path).fileName()));
	setStyleSheet(QString::fromLatin1(Style));
	resize(1040, 560);

	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(14, 12, 14, 12);
	outer->setSpacing(8);
	auto *header = new QHBoxLayout;
	auto *name = new QLabel(QFileInfo(path).completeBaseName(), this);
	name->setObjectName("name");
	message = new QLabel(this);
	message->setObjectName("missing");
	message->setWordWrap(true);
	header->addWidget(name);
	header->addSpacing(30);
	header->addWidget(message, 1);
	outer->addLayout(header);

	list = new QTreeWidget(this);
	list->setColumnCount(3);
	list->setHeaderLabels({tr("Type"), tr("Title"), tr("Path")});
	list->setRootIsDecorated(false);
	list->setUniformRowHeights(true);
	list->setTextElideMode(Qt::ElideMiddle); // long paths keep the file name visible
	list->header()->setStretchLastSection(true);
	outer->addWidget(list, 1);

	auto *buttons = new QHBoxLayout;
	selectButton = new QPushButton(tr("Unselect All"), this);
	locateButton = new QPushButton(tr("Locate File"), this);
	auto *open = new QPushButton(tr("Open"), this);
	open->setObjectName("open");
	auto *appendButton = new QPushButton(tr("Append"), this);
	auto *cancel = new QPushButton(tr("Cancel"), this);
	buttons->addWidget(selectButton);
	buttons->addWidget(locateButton);
	buttons->addStretch(1);
	buttons->addWidget(open);
	buttons->addWidget(appendButton);
	buttons->addWidget(cancel);
	outer->addLayout(buttons);
	for (QPushButton *b : findChildren<QPushButton *>())
		b->setAutoDefault(false);
	open->setDefault(true);

	connect(selectButton, &QPushButton::clicked, this, [this] {
		bool anyTicked = false;
		for (int i = 0; i < list->topLevelItemCount(); i++)
			anyTicked |= list->topLevelItem(i)->checkState(0) == Qt::Checked;
		for (int i = 0; i < list->topLevelItemCount(); i++)
			list->topLevelItem(i)->setCheckState(0, anyTicked ? Qt::Unchecked : Qt::Checked);
		updateButtons();
	});
	connect(locateButton, &QPushButton::clicked, this, &OpenPresetDialog::locate);
	connect(list, &QTreeWidget::itemSelectionChanged, this, &OpenPresetDialog::updateButtons);
	connect(list, &QTreeWidget::itemChanged, this, &OpenPresetDialog::updateButtons);
	auto finish = [this](bool append) {
		appendChosen = append;
		// Unticked inputs are left out (their numbers stay, so layers and Output still match).
		QJsonArray inputs = edited["inputs"].toArray();
		for (int i = 0; i < list->topLevelItemCount() && i < inputs.size(); i++) {
			QJsonObject o = inputs[i].toObject();
			if (list->topLevelItem(i)->checkState(0) != Qt::Checked)
				o["skip"] = true;
			else
				o.remove("skip");
			inputs[i] = o;
		}
		edited["inputs"] = inputs;
		accept();
	};
	connect(open, &QPushButton::clicked, this, [finish] { finish(false); });
	connect(appendButton, &QPushButton::clicked, this, [finish] { finish(true); });
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	fill();
}

void OpenPresetDialog::fill()
{
	// Keep the ticks and the selection across a refill (after Locate File).
	std::vector<bool> ticked;
	for (int i = 0; i < list->topLevelItemCount(); i++)
		ticked.push_back(list->topLevelItem(i)->checkState(0) == Qt::Checked);
	const int selected = list->currentItem() ? list->indexOfTopLevelItem(list->currentItem()) : -1;

	const QSignalBlocker block(list);
	list->clear();
	bool anyMissing = false;
	const QJsonArray inputs = edited["inputs"].toArray();
	for (int i = 0; i < inputs.size(); i++) {
		const QJsonObject o = inputs[i].toObject();
		QString path;
		bool gone = false;
		if (o["type"].toString() == QLatin1String("list")) {
			const QJsonArray items = o["items"].toArray();
			int lost = 0;
			for (const QJsonValue &v : items)
				lost += missing(v.toObject()["path"].toString()) ? 1 : 0;
			path = tr("%n item(s)", nullptr, int(items.size()));
			if (lost) {
				path += QStringLiteral(", ") + tr("%n missing", nullptr, lost);
				gone = true;
			}
		} else {
			const QString key = fileKey(o);
			path = key.isEmpty() ? QString() : o["settings"].toObject()[key].toString();
			gone = missing(path);
			path = QDir::toNativeSeparators(path);
		}
		anyMissing |= gone;
		auto *item = new QTreeWidgetItem(list, {typeLabel(o["type"].toString()), o["name"].toString(), path});
		item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
		item->setCheckState(0, size_t(i) < ticked.size() && !ticked[size_t(i)] ? Qt::Unchecked : Qt::Checked);
		item->setData(0, Qt::UserRole, gone);
		if (gone)
			for (int c = 0; c < 3; c++) {
				item->setForeground(c, MissingColour);
			}
		if (i == selected)
			list->setCurrentItem(item);
	}
	list->header()->resizeSection(0, 120);
	list->header()->resizeSection(1, 280);
	message->setText(anyMissing ? tr("One or more files are missing, click Locate File for each item") : QString());
	updateButtons();
}

void OpenPresetDialog::updateButtons()
{
	QTreeWidgetItem *item = list->currentItem();
	locateButton->setEnabled(item && item->data(0, Qt::UserRole).toBool());
	bool anyTicked = false;
	for (int i = 0; i < list->topLevelItemCount(); i++)
		anyTicked |= list->topLevelItem(i)->checkState(0) == Qt::Checked;
	selectButton->setText(anyTicked ? tr("Unselect All") : tr("Select All"));
}

void OpenPresetDialog::locate()
{
	QTreeWidgetItem *item = list->currentItem();
	if (!item)
		return;
	const int row = list->indexOfTopLevelItem(item);
	QJsonArray inputs = edited["inputs"].toArray();
	if (row < 0 || row >= inputs.size())
		return;
	QJsonObject input = inputs[row].toObject();
	const bool isList = input["type"].toString() == QLatin1String("list");

	// The file it was: for a List, its first missing item.
	QString old;
	if (isList) {
		for (const QJsonValue &v : input["items"].toArray())
			if (missing(v.toObject()["path"].toString())) {
				old = v.toObject()["path"].toString();
				break;
			}
	} else {
		old = input["settings"].toObject()[fileKey(input)].toString();
	}
	if (old.isEmpty())
		return;
	const QString found = QFileDialog::getOpenFileName(
		this, tr("Locate %1").arg(QFileInfo(old).fileName()), QFileInfo(old).absolutePath(),
		tr("%1 (%1);;All (*)").arg(QFileInfo(old).fileName()));
	if (found.isEmpty())
		return;
	const QDir folder = QFileInfo(found).absoluteDir();

	// The chosen file replaces the old one; every other missing file whose name is in that same
	// folder is moved there too (a renamed or moved folder is fixed in one go).
	auto relocate = [&](const QString &path) -> QString {
		if (!missing(path))
			return path;
		if (QDir::cleanPath(path) == QDir::cleanPath(old))
			return found;
		const QString candidate = folder.filePath(QFileInfo(path).fileName());
		return QFileInfo(candidate).isFile() ? candidate : path;
	};
	for (int i = 0; i < inputs.size(); i++) {
		QJsonObject o = inputs[i].toObject();
		if (o["type"].toString() == QLatin1String("list")) {
			QJsonArray items = o["items"].toArray();
			for (int j = 0; j < items.size(); j++) {
				QJsonObject it = items[j].toObject();
				it["path"] = relocate(it["path"].toString());
				items[j] = it;
			}
			o["items"] = items;
		} else if (const QString key = fileKey(o); !key.isEmpty()) {
			QJsonObject s = o["settings"].toObject();
			s[key] = relocate(s[key].toString());
			o["settings"] = s;
		}
		inputs[i] = o;
	}
	edited["inputs"] = inputs;
	fill();
}
