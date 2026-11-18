#pragma once
#include "UiCommon.h"
#include <QWidget>
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTreeWidget;

namespace animationmaker {
class AnimationDocument;

// What the object is, how it behaves in game, and the user's request for it.
class OverviewPage final : public QWidget {
public:
    OverviewPage(AnimationDocument*, ui::Names*, QWidget* parent = nullptr);
    void refresh();
private:
    QString howItWorks(const QJsonObject& profile) const;
    AnimationDocument* _document;
    ui::Names* _names;
    QLabel* _title;
    QLabel* _path;
    QCheckBox* _mark;
    QPlainTextEdit* _request;
    QPushButton* _saveRequest;
    QLabel* _requestStatus;
    QCheckBox* _include;
    QLabel* _includeNote;
    QLabel* _how;
    QLabel* _facts;
    QLabel* _warnings;
    QString _shown;
    QString _physics; // Door dynamics read from the mod's source.
};

// The motion the mod drives, the vanilla clips it comes from, and phases.
class MotionPage final : public QWidget {
public:
    explicit MotionPage(AnimationDocument*, QWidget* parent = nullptr);
    void refresh();
private:
    AnimationDocument* _document;
    QRadioButton* _path;
    QRadioButton* _clip;
    QListWidget* _clips;
    QTreeWidget* _phases;
    QTreeWidget* _targets;
    QTreeWidget* _events;
    QLabel* _source;
    QLabel* _intro;
    QString _shown;
    bool _updating{false};
};

// Vanilla collision, generated hulls and the Elric export.
class CollisionPage final : public QWidget {
public:
    explicit CollisionPage(AnimationDocument*, QWidget* parent = nullptr);
    void refresh();
private:
    AnimationDocument* _document;
    QComboBox* _view;
    QLabel* _vanilla;
    QTreeWidget* _parts;
    QLabel* _partTitle;
    QComboBox* _layer;
    QDoubleSpinBox* _mass;
    QString _currentNode;
    QSpinBox* _pieces;
    QDoubleSpinBox* _concavity;
    QDoubleSpinBox* _tolerance;
    QPushButton* _generate;
    QPushButton* _export;
    QLabel* _result;
    QLabel* _exportStatus;
    QPlainTextEdit* _log;
    QLabel* _status;
    QString _shownParts;
    bool _updating{false};
};

// Where every deliverable goes and how it reaches the game.
class ExportPage final : public QWidget {
public:
    explicit ExportPage(AnimationDocument*, QWidget* parent = nullptr);
    void refresh();
private:
    AnimationDocument* _document;
    QLabel* _grab;
    QLabel* _collision;
    QLabel* _marks;
    QLabel* _choices;
    QLabel* _status;
    QString _shown;
};
}
