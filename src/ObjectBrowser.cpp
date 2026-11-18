#include "ObjectBrowser.h"
#include "AnimationDocument.h"
#include "InteractionLibrary.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace animationmaker {
class CatalogFilter final : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    QString text, status;
    bool markedOnly{false};
    void changed() { beginFilterChange(); endFilterChange(Direction::Rows); }
protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        const auto index = sourceModel()->index(row, 0, parent);
        if (markedOnly && index.data(Qt::CheckStateRole).toInt() != Qt::Checked) return false;
        if (!status.isEmpty() && index.data(Qt::UserRole + 2).toString() != status) return false;
        return text.isEmpty() || index.data(Qt::UserRole + 1).toString().contains(text, Qt::CaseInsensitive);
    }
};

namespace {
const QStringList kFamilies{"Doors & gates", "Containers & lids", "Buttons", "Levers & switches", "Other"};
enum Role { IdRole = Qt::UserRole, ModelRole, SearchRole, FamilyRole };
QString statusText(const QJsonObject& e) {
    if (!e["enabled"].toBool()) return "reference";
    return e["requestedEnabled"].toBool() ? "in mod" : "excluded";
}
// Name suffix for what makes an object stand out in the list.
QString badges(const QJsonObject& e) {
    QStringList parts;
    if (e["leaves"].toInt() > 1) parts.append(QString("%1 leaves").arg(e["leaves"].toInt()));
    if (e["grabPoints"].toInt() > 0) parts.append(QString("%1 pt%2").arg(e["grabPoints"].toInt()).arg(e["grabPoints"].toInt() == 1 ? "" : "s"));
    return parts.isEmpty() ? QString() : "  (" + parts.join(", ") + ")";
}
QColor statusColor(const QJsonObject& e) {
    if (!e["enabled"].toBool()) return QColor(ui::kMuted);
    return QColor(e["requestedEnabled"].toBool() ? ui::kOk : ui::kWarn);
}
}

ObjectBrowser::ObjectBrowser(AnimationDocument* document, ui::Names* names, QWidget* parent)
    : QWidget(parent), _document(document), _names(names) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    auto* switcher = new QHBoxLayout;
    _modes = new QButtonGroup(this);
    int id = 0;
    for (const auto& label : {QString("Interactive objects"), QString("All vanilla models")}) {
        auto* b = new QPushButton(label);
        b->setCheckable(true);
        b->setObjectName("Segment");
        switcher->addWidget(b);
        _modes->addButton(b, id++);
    }
    _modes->button(0)->setChecked(true);
    layout->addLayout(switcher);
    _pages = new QStackedWidget;
    layout->addWidget(_pages, 1);
    connect(_modes, &QButtonGroup::idClicked, _pages, &QStackedWidget::setCurrentIndex);

    // Interactive objects.
    auto* objects = new QWidget;
    auto* ol = new QVBoxLayout(objects);
    ol->setContentsMargins(0, 6, 0, 0);
    _search = new QLineEdit;
    _search->setPlaceholderText("Search name, FormID or file...");
    _search->setClearButtonEnabled(true);
    ol->addWidget(_search);
    auto* filters = new QHBoxLayout;
    _family = new QComboBox;
    _family->addItem("All types");
    _family->addItems(kFamilies);
    filters->addWidget(_family, 1);
    _markedOnly = new QCheckBox("Marked only");
    _markedOnly->setToolTip("Show only the objects you ticked for changes");
    filters->addWidget(_markedOnly);
    ol->addLayout(filters);
    _tree = new QTreeWidget;
    _tree->setColumnCount(2);
    _tree->setHeaderLabels({"Object", "Status"});
    _tree->header()->setStretchLastSection(false);
    _tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    _tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    _tree->setUniformRowHeights(true);
    _tree->setIndentation(10);
    _tree->setToolTip("Tick an object to mark it for changes; describe the change in Overview.");
    ol->addWidget(_tree, 1);
    auto* footer = new QHBoxLayout;
    _markCount = new QLabel;
    footer->addWidget(_markCount, 1);
    auto* clear = new QPushButton("Clear marks");
    clear->setToolTip("Untick every marked object");
    footer->addWidget(clear);
    ol->addLayout(footer);
    ol->addWidget(ui::note("Ticked objects and their notes are your request list; agents read it to know what to change."));
    _pages->addWidget(objects);
    connect(_search, &QLineEdit::textChanged, this, [this] { filterObjects(); });
    connect(_family, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { filterObjects(); });
    connect(_markedOnly, &QCheckBox::toggled, this, [this] { filterObjects(); });
    connect(clear, &QPushButton::clicked, this, [this] { ui::run(_document, "worklist_clear"); });
    connect(_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        const auto id = item->data(0, IdRole).toString();
        Q_UNUSED(column);
        if (_toggled) { _toggled = false; return; }
        if (id.isEmpty() || _updating) return;
        if (id != _document->library()->selectedId() || !_document->library()->active()) ui::run(_document, "library_select", {{"id", id}});
    });
    connect(_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (_updating || column != 0 || item->data(0, IdRole).toString().isEmpty()) return;
        _toggled = true;
        QTimer::singleShot(0, this, [this] { _toggled = false; });
        ui::run(_document, "worklist_toggle", {{"model", item->data(0, ModelRole).toString()}, {"interaction", item->data(0, IdRole).toString()},
            {"marked", item->checkState(0) == Qt::Checked}});
    });

    // Vanilla catalog.
    auto* vanilla = new QWidget;
    auto* vl = new QVBoxLayout(vanilla);
    vl->setContentsMargins(0, 6, 0, 0);
    vl->addWidget(ui::note("Every base-game model. Use it to look up a vanilla animation or to mark a model that has no interaction yet."));
    auto* search = new QLineEdit;
    search->setPlaceholderText("Search model, editor ID, FormID or animation...");
    search->setClearButtonEnabled(true);
    vl->addWidget(search);
    auto* row = new QHBoxLayout;
    auto* status = new QComboBox;
    status->addItem("With named animations", "sequences");
    status->addItem("With ambient controllers", "controllers");
    status->addItem("Static models", "static");
    status->addItem("External graph only", "external");
    status->addItem("All models", "");
    row->addWidget(status, 1);
    auto* markedOnly = new QCheckBox("Marked only");
    row->addWidget(markedOnly);
    vl->addLayout(row);
    _catalogCount = ui::note("");
    vl->addWidget(_catalogCount);
    _catalog = new QStandardItemModel(this);
    _filter = new CatalogFilter(this);
    _filter->setSourceModel(_catalog);
    _filter->status = "sequences";
    _catalogView = new QListView;
    _catalogView->setModel(_filter);
    _catalogView->setUniformItemSizes(true);
    vl->addWidget(_catalogView, 1);
    auto* reload = new QPushButton("Re-read prepared catalog");
    reload->setToolTip("Reload local/catalog.json after running PrepareCatalog.cmd");
    vl->addWidget(reload);
    _pages->addWidget(vanilla);
    connect(search, &QLineEdit::textChanged, this, [this](const QString& s) { _filter->text = s; _filter->changed(); });
    connect(status, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, status] { _filter->status = status->currentData().toString(); _filter->changed(); });
    connect(markedOnly, &QCheckBox::toggled, this, [this](bool v) { _filter->markedOnly = v; _filter->changed(); });
    connect(reload, &QPushButton::clicked, this, [this] { ui::run(_document, "reload_catalog"); });
    connect(_catalogView, &QListView::clicked, this, [this](const QModelIndex& index) {
        ui::run(_document, "select_object", {{"model", _filter->mapToSource(index).data(ModelRole).toString()}});
    });
    connect(_catalog, &QStandardItemModel::itemChanged, this, [this](QStandardItem* item) {
        if (_updating) return;
        ui::run(_document, "worklist_toggle", {{"model", item->data(ModelRole).toString()}, {"interaction", ""}, {"marked", item->checkState() == Qt::Checked}});
    });
}

void ObjectBrowser::catalogChanged() {
    _names->rebuild(_document->catalog());
    rebuildCatalog();
    _entriesRevision = -1;
    refresh();
}

void ObjectBrowser::rebuildCatalog() {
    _updating = true;
    _catalog->clear();
    for (const auto& value : _document->catalog()) {
        const auto row = value.toObject();
        const auto model = row["model"].toString();
        const auto status = row["status"].toString();
        auto* item = new QStandardItem(_names->title(model));
        item->setEditable(false);
        item->setCheckable(true);
        item->setCheckState(_document->marked(model, "") ? Qt::Checked : Qt::Unchecked);
        item->setData(model, ModelRole);
        item->setData(item->text() + " " + model + " " + _names->records(model).join(' ') + " " +
            QString::fromUtf8(QJsonDocument(row["sequences"].toArray()).toJson(QJsonDocument::Compact)), Qt::UserRole + 1);
        item->setData(status, Qt::UserRole + 2);
        item->setToolTip(model + "\n" + _names->records(model).join("\n"));
        _catalog->appendRow(item);
    }
    const auto counts = _document->state()["catalogCounts"].toObject();
    _catalogCount->setText(QString("%1 models, %2 with named animations. Source assets stay read-only.")
        .arg(_catalog->rowCount()).arg(counts["sequences"].toInt()));
    _updating = false;
}

void ObjectBrowser::rebuildObjects() {
    _updating = true;
    _tree->clear();
    QHash<QString, QTreeWidgetItem*> groups;
    for (const auto& family : kFamilies) {
        auto* group = new QTreeWidgetItem(_tree, {family});
        group->setFlags(Qt::ItemIsEnabled);
        auto font = group->font(0);
        font.setBold(true);
        group->setFont(0, font);
        group->setFirstColumnSpanned(false);
        groups[family] = group;
    }
    const auto entries = _document->library()->entries();
    QHash<QString, int> uses;
    for (const auto& value : entries) ++uses[value.toObject()["model"].toString().toLower()];
    for (const auto& value : entries) {
        const auto e = value.toObject();
        const auto model = e["model"].toString();
        const auto id = e["id"].toString();
        auto* parent = groups.value(e["category"].toString(), groups["Other"]);
        auto title = _names->title(model);
        if (id == "vault111-spouse-pod-lever") title = "Vault 111 spouse pod lever";
        // Several interactions on one mesh (a fridge body and its door) keep
        // their own names.
        else if (uses.value(model.toLower()) > 1) title += "  ·  " + id;
        auto* item = new QTreeWidgetItem(parent, {title + badges(e), statusText(e)});
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(0, _document->marked(model, id) ? Qt::Checked : Qt::Unchecked);
        item->setForeground(1, statusColor(e));
        item->setData(0, IdRole, id);
        item->setData(0, ModelRole, model);
        item->setData(0, FamilyRole, parent->text(0));
        QStringList bases;
        for (const auto& b : e["bases"].toArray()) bases.append(b.toString());
        item->setData(0, SearchRole, title + " " + id + " " + model + " " + bases.join(' ') + " " + _names->records(model).join(' '));
        item->setToolTip(0, QString("%1\n%2\nBase records: %3\n%4").arg(id, model, bases.isEmpty() ? QString("none") : bases.join(", "), e["reason"].toString()));
    }
    for (auto* group : groups) group->sortChildren(0, Qt::AscendingOrder);
    _tree->expandAll();
    _updating = false;
    filterObjects();
}

void ObjectBrowser::filterObjects() {
    const auto text = _search->text();
    const auto family = _family->currentIndex() > 0 ? _family->currentText() : QString();
    for (int g = 0; g < _tree->topLevelItemCount(); ++g) {
        auto* group = _tree->topLevelItem(g);
        int shown = 0;
        for (int i = 0; i < group->childCount(); ++i) {
            auto* item = group->child(i);
            const bool visible = (family.isEmpty() || item->data(0, FamilyRole).toString() == family) &&
                (!_markedOnly->isChecked() || item->checkState(0) == Qt::Checked) &&
                (text.isEmpty() || item->data(0, SearchRole).toString().contains(text, Qt::CaseInsensitive));
            item->setHidden(!visible);
            shown += visible;
        }
        group->setText(1, QString::number(shown));
        group->setHidden(shown == 0);
    }
}

void ObjectBrowser::syncMarks() {
    _updating = true;
    int marked = 0;
    for (int g = 0; g < _tree->topLevelItemCount(); ++g) {
        auto* group = _tree->topLevelItem(g);
        for (int i = 0; i < group->childCount(); ++i) {
            auto* item = group->child(i);
            const bool on = _document->marked(item->data(0, ModelRole).toString(), item->data(0, IdRole).toString());
            item->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
        }
    }
    for (int r = 0; r < _catalog->rowCount(); ++r) {
        auto* item = _catalog->item(r);
        const bool on = _document->marked(item->data(ModelRole).toString(), "");
        if ((item->checkState() == Qt::Checked) != on) item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    }
    marked = int(_document->workList().items().size());
    _markCount->setText(marked == 0 ? QString("Nothing marked") : QString("<b>%1</b> marked for changes").arg(marked));
    _updating = false;
    if (_markedOnly->isChecked()) filterObjects();
    if (_filter->markedOnly) _filter->changed();
}

void ObjectBrowser::refresh() {
    if (_document->busy()) return;
    if (_entriesRevision != _document->library()->entriesRevision()) {
        _entriesRevision = _document->library()->entriesRevision();
        rebuildObjects();
        _marks.clear();
        _selected.clear();
    }
    const auto marks = QString::fromUtf8(QJsonDocument(_document->workList().items()).toJson(QJsonDocument::Compact));
    if (marks != _marks) { _marks = marks; syncMarks(); }
    const auto selected = _document->library()->selectedId();
    if (selected != _selected) {
        _selected = selected;
        _updating = true;
        _tree->clearSelection();
        for (int g = 0; g < _tree->topLevelItemCount(); ++g) {
            auto* group = _tree->topLevelItem(g);
            for (int i = 0; i < group->childCount(); ++i)
                if (group->child(i)->data(0, IdRole).toString() == selected) { group->child(i)->setSelected(true); _tree->scrollToItem(group->child(i)); }
        }
        _updating = false;
    }
}
}
