#pragma once
#include "UiCommon.h"
#include <QWidget>
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListView;
class QStackedWidget;
class QStandardItemModel;
class QTreeWidget;
class QTreeWidgetItem;

namespace animationmaker {
class AnimationDocument;
class CatalogFilter;
// Left panel. "Interactive objects" lists the mod's objects by family, each
// with a checkbox that marks it for changes (the work list). "All vanilla
// models" is the full base-game catalog for looking up anything else.
class ObjectBrowser final : public QWidget {
public:
    ObjectBrowser(AnimationDocument*, ui::Names*, QWidget* parent = nullptr);
    void catalogChanged();
    void refresh();
private:
    void rebuildObjects();
    void rebuildCatalog();
    void filterObjects();
    void syncMarks();
    AnimationDocument* _document;
    ui::Names* _names;
    QStackedWidget* _pages;
    QButtonGroup* _modes;
    // Interactive objects.
    QLineEdit* _search;
    QComboBox* _family;
    QCheckBox* _markedOnly;
    QTreeWidget* _tree;
    QLabel* _markCount;
    // Vanilla catalog.
    QStandardItemModel* _catalog;
    CatalogFilter* _filter;
    QListView* _catalogView;
    QLabel* _catalogCount;
    int _entriesRevision{-1};
    QString _marks, _selected;
    bool _updating{false};
    // A checkbox click also emits itemClicked; it marks, it does not open.
    bool _toggled{false};
};
}
