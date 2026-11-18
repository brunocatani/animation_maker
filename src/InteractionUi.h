#pragma once
#include <QWidget>
#include <QJsonObject>
#include <array>
class QComboBox;class QDoubleSpinBox;class QLabel;class QPushButton;class QLineEdit;class QCheckBox;
namespace animationmaker {
class AnimationDocument;
class InteractionUi final:public QWidget {
public:
    explicit InteractionUi(AnimationDocument*,QWidget* parent=nullptr);
private:
    void refresh();
    void command(const QString&,const QJsonObject&);
    AnimationDocument* _document;bool _updating{false};
    QLabel* _status;QComboBox* _mode;QComboBox* _hand;QComboBox* _joint;
    QDoubleSpinBox* _angle;QDoubleSpinBox* _curl;QDoubleSpinBox* _radius;
    std::array<QDoubleSpinBox*,3> _position,_rotation,_finger;
    QLineEdit* _name;QLineEdit* _notes;QCheckBox* _guides;QPushButton* _test;QPushButton* _pick;QWidget* _editor;
};
}
