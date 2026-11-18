#pragma once
#include <QJsonObject>
#include <QWidget>
#include <QVector>
#include <array>
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;

namespace animationmaker {
class AnimationDocument;
// Grab point editor for the selected interactive object. Points are placed
// and posed in the 3D view (surface drag, arrows, gimbal rings) and from the
// pose library; fingers use sliders. Typed numbers only fine-tune.
class GrabPointUi final : public QWidget {
public:
    explicit GrabPointUi(AnimationDocument*, QWidget* parent = nullptr);
private:
    void refresh();
    void command(const QString& method, const QJsonObject& params = {});
    void edit(const QJsonObject& changes);
    QSlider* fingerSlider(const QString& tip);
    void nudge(int axis, float degrees);
    AnimationDocument* _document;
    bool _updating{false};
    QLabel* _status;
    QLabel* _part;
    QListWidget* _points;
    QPushButton* _add;
    QPushButton* _move;
    QPushButton* _remove;
    QComboBox* _hand;
    QCheckBox* _showHand;
    QLineEdit* _name;
    QLineEdit* _notes;
    QWidget* _poseGrid;
    QVector<QPushButton*> _poseButtons;
    QString _userPose; // Applied pose when it is a saved one (deletable).
    QLineEdit* _poseName;
    QPushButton* _savePose;
    QPushButton* _deletePose;
    QSlider* _allFingers;
    std::array<QSlider*, 5> _fingers{};
    QGroupBox* _fine;
    QWidget* _fineBody;
    std::array<QDoubleSpinBox*, 3> _contact{};
    QWidget* _editor;
    QString _shownPoints, _shownPoses;
};
}
