#pragma once
#include "GripPose.h"
#include "data/niftypes.h"
#include <QHash>
#include <QPersistentModelIndex>
class StudioWindow;
namespace animationmaker {
class InteractionDocument final {
public:
    InteractionDocument(StudioWindow*,QString root);
    void sourceChanged(QString model,QString hash,int sourceBlocks);
    QJsonObject state() const;
    QJsonObject execute(const QString& method,const QJsonObject& params);
    void preview(const QJsonObject& params);
    // Shows the native hand for a library grab point; wrist in model-root space.
    void showLibraryHand(int hand,const GripFrame& wristInRoot,const std::array<QQuaternion,15>& fingers);
    void hideLibraryHand(){_libraryHand=false;}
    bool handReady()const{return _handRoot>=0;}
    QHash<int,Transform> overrides() const;
    QJsonObject session() const;
    void restoreSession(const QJsonObject&);
    bool active()const{return _active;}
    bool supported()const{return _supported;}
    bool testing()const{return _testing;}
    bool held()const{return _held;}
    bool picking()const{return _picking;}
    bool guides()const{return _guides;}
    int sourceBlocks()const{return _sourceBlocks;}
    int hand()const{return _hand;}
    float angleDegrees()const{return _angle;}
    GripFrame partFrame()const;
    GripFrame handFrame()const;
    QVector3D contactWorld()const;
    QVector3D pivotInObject()const{return {90.5571136475f,-80.4283905029f,100.596183777f};}
    QVector3D pivot()const{return _instance.point(pivotInObject());}
    QVector3D axis()const{return _instance.rotation.rotatedVector({1,0,0});}
    const PartGripDraft& draft()const{return _drafts[_hand];}
    const GripRig& rig()const{return _rig;}
private:
    void prepareHand();
    void resetDrafts();
    QJsonObject encode(int hand)const;
    PartGripDraft decode(const QJsonObject&,int& hand)const;
    QString outputPath(const QString&)const;
    void importFingers(const QString&);
    StudioWindow* _window;
    QString _root,_model,_hash;
    GripRig _rig;
    std::array<PartGripDraft,2> _drafts;
    int _sourceBlocks{0},_handRoot{-1},_hand{0},_leverBlock{-1};
    QHash<QString,int> _boneIds;
    QHash<QString,GripFrame> _boneRest;
    bool _supported{false},_active{false},_testing{false},_held{false},_picking{false},_guides{false};
    float _angle{0},_grabAngle{0};
    QVector3D _input{},_lastRadial{};
    GripFrame _instance;
    bool _preview{false};
    bool _libraryHand{false};int _libraryHandSide{0};GripFrame _libraryWrist;std::array<QQuaternion,15> _libraryFingers;
    GripFrame _previewWrist;
    QHash<int,Transform> _previewParts;
};
}
