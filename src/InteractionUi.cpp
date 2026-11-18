#include "InteractionUi.h"
#include "AnimationDocument.h"
#include "InteractionDocument.h"
#include <QVBoxLayout>
#include <QFormLayout>
#include <QLabel>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QLineEdit>
#include <QCheckBox>
#include <QGroupBox>
#include <QFileDialog>
#include <QScrollArea>

namespace animationmaker {
InteractionUi::InteractionUi(AnimationDocument* document,QWidget* parent):QWidget(parent),_document(document){
    auto* layout=new QVBoxLayout(this);_mode=new QComboBox;_mode->addItems({"Animation reference","Pose & interact"});layout->addWidget(_mode);
    _status=new QLabel;_status->setWordWrap(true);layout->addWidget(_status);
    auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);_editor=new QWidget;auto* body=new QVBoxLayout(_editor);scroll->setWidget(_editor);layout->addWidget(scroll,1);
    auto* select=new QFormLayout;_hand=new QComboBox;_hand->addItems({"Right hand","Left hand"});select->addRow("Hand",_hand);_angle=new QDoubleSpinBox;_angle->setRange(0,165);_angle->setDecimals(2);_angle->setSuffix("° open");_angle->setSingleStep(5);_angle->setKeyboardTracking(false);select->addRow("Lever",_angle);body->addLayout(select);
    _pick=new QPushButton("Pick crossbar contact");body->addWidget(_pick);auto* import=new QPushButton("Import fingers from a saved pose…");body->addWidget(import);
    const auto triple=[&](QString title,std::array<QDoubleSpinBox*,3>& controls,float lo,float hi,float step){auto* group=new QGroupBox(title);auto* row=new QHBoxLayout(group);for(int i=0;i<3;++i){auto* c=new QDoubleSpinBox;c->setRange(lo,hi);c->setDecimals(2);c->setSingleStep(step);c->setPrefix(QStringList{"X ","Y ","Z "}[i]);c->setKeyboardTracking(false);c->setMinimumWidth(78);controls[i]=c;row->addWidget(c);}body->addWidget(group);};
    triple("Wrist position in handle",_position,-1000,1000,.1f);triple("Wrist rotation",_rotation,-180,180,2);
    _joint=new QComboBox;for(auto finger:QStringList{"Thumb","Index","Middle","Ring","Pinky"})for(auto joint:QStringList{"base","middle","tip"})_joint->addItem(finger+" / "+joint);body->addWidget(_joint);
    auto* curls=new QFormLayout;_curl=new QDoubleSpinBox;_curl->setRange(0,2);_curl->setDecimals(3);_curl->setSingleStep(.025);_curl->setKeyboardTracking(false);curls->addRow("Curl (0–2)",_curl);body->addLayout(curls);triple("Exact joint rotation",_finger,-180,180,2);
    auto* options=new QFormLayout;_radius=new QDoubleSpinBox;_radius->setRange(.1,16);_radius->setSingleStep(.25);_radius->setKeyboardTracking(false);options->addRow("Grab radius",_radius);body->addLayout(options);
    _guides=new QCheckBox("Show hand and contact references");body->addWidget(_guides);_test=new QPushButton("TEST GRAB");_test->setObjectName("Primary");body->addWidget(_test);auto* reset=new QPushButton("Release & reset lever");body->addWidget(reset);
    _name=new QLineEdit;_name->setPlaceholderText("Grip name");body->addWidget(_name);_notes=new QLineEdit;_notes->setPlaceholderText("Review notes / intended use");body->addWidget(_notes);
    auto* save=new QPushButton("Save grip draft");body->addWidget(save);auto* approve=new QPushButton("Approve & save grip");body->addWidget(approve);auto* load=new QPushButton("Open saved grip…");body->addWidget(load);body->addStretch();
    connect(_mode,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int i){command("interaction_mode",{{"active",i==1}});});
    connect(_hand,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int i){command("grip_hand",{{"hand",i?"left":"right"}});});
    connect(_angle,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){command("interaction_angle",{{"degrees",-value}});});
    connect(_pick,&QPushButton::clicked,this,[this]{command("grip_pick",{{"enabled",!_document->interaction()->picking()}});});
    connect(import,&QPushButton::clicked,this,[this]{auto path=QFileDialog::getOpenFileName(this,"Import finger shape",_document->root()+"/../reload_maker/workspace/hand-poses","Pose JSON (*.json)");if(!path.isEmpty())command("grip_import",{{"path",path}});});
    const auto connectTriple=[&](auto& controls,const QString& method,const QString& key,bool joint){for(auto* c:controls)connect(c,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,&controls,method,key,joint](double){QJsonArray v;for(auto* c:controls)v.append(c->value());QJsonObject p{{key,v}};if(joint)p["joint"]=_joint->currentIndex();command(method,p);});};
    connectTriple(_position,"grip_placement","position",false);connectTriple(_rotation,"grip_placement","euler",false);connectTriple(_finger,"grip_finger","euler",true);
    connect(_joint,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{if(!_updating)refresh();});
    connect(_curl,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){command("grip_finger",{{"joint",_joint->currentIndex()},{"curl",value}});});
    connect(_radius,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){command("grip_placement",{{"radius",value}});});
    connect(_guides,&QCheckBox::toggled,this,[this](bool value){command("interaction_guides",{{"enabled",value}});});
    connect(_test,&QPushButton::clicked,this,[this]{command("interaction_test",{{"enabled",!_document->interaction()->testing()}});});
    connect(reset,&QPushButton::clicked,this,[this]{command("interaction_reset",{});});
    for(auto* b:{save,approve})connect(b,&QPushButton::clicked,this,[this,b,approve]{command("grip_save",{{"name",_name->text()},{"notes",_notes->text()},{"approve",b==approve}});});
    for(auto* edit:{_name,_notes})connect(edit,&QLineEdit::editingFinished,this,[this]{command("grip_metadata",{{"name",_name->text()},{"notes",_notes->text()}});});
    connect(load,&QPushButton::clicked,this,[this]{auto path=QFileDialog::getOpenFileName(this,"Open lever grip",_document->root()+"/workspace/grips","Grip JSON (*.json)");if(!path.isEmpty())command("grip_load",{{"path",path}});});
    connect(document,&AnimationDocument::changed,this,&InteractionUi::refresh);refresh();
}
void InteractionUi::command(const QString& method,const QJsonObject& p){if(_updating)return;try{auto r=_document->execute({{"method",method},{"params",p}});if(r.contains("path"))_status->setText("Saved · "+r["path"].toString());}catch(const std::exception& e){refresh();_status->setText(QString::fromUtf8(e.what()));}}
void InteractionUi::refresh(){
    _updating=true;auto* i=_document->interaction();auto state=i->state();const auto& d=i->draft();_mode->setCurrentIndex(i->active()?1:0);_mode->setEnabled(i->supported());_editor->setEnabled(i->active());_status->setText(state["message"].toString());_hand->setCurrentIndex(i->hand());_angle->setValue(-state["angleDegrees"].toDouble());_angle->setEnabled(!i->held());_pick->setText(i->picking()?"Cancel contact pick":"Pick crossbar contact");_pick->setEnabled(!i->testing());
    const auto rotation=d.handInPart.rotation.toEulerAngles();for(int k=0;k<3;++k){_position[k]->setValue(d.handInPart.position[k]);_rotation[k]->setValue(rotation[k]);_position[k]->setEnabled(!i->testing());_rotation[k]->setEnabled(!i->testing());}
    int joint=_joint->currentIndex();auto e=d.fingers[joint].toEulerAngles();for(int k=0;k<3;++k){_finger[k]->setValue(e[k]);_finger[k]->setEnabled(!i->testing());}_curl->setValue(std::max(0.f,d.curls[joint]));_curl->setToolTip(d.curls[joint]<0?"Exact rotation active; changing curl replaces it":"0 closed, 1 open, up to 2 extended");_curl->setEnabled(!i->testing());_radius->setValue(d.radius);_radius->setEnabled(!i->testing());_guides->setChecked(i->guides());_test->setText(i->testing()?"RETURN TO POSE EDITING":"TEST GRAB");if(!_name->hasFocus())_name->setText(d.name);if(!_notes->hasFocus())_notes->setText(d.notes);_updating=false;
}
}
