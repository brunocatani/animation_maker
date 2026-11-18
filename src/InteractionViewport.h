#pragma once
#include <QObject>
#include <QPointF>
#include "GripPose.h"
class StudioWindow;
class GLView;
class QPainter;
namespace animationmaker {
class AnimationDocument;
class InteractionViewport final:public QObject {
public:
    InteractionViewport(StudioWindow*,AnimationDocument*);
protected:
    bool eventFilter(QObject*,QEvent*)override;
private:
    // Grab point gizmo: centre dot slides over the surface, world arrows
    // translate, rings turn the hand about its own axes through the contact.
    enum class Handle { None, Surface, Axis, Ring };
    struct GizmoShape { QVector3D contact; QVector3D axes[3]; QVector3D rings[3]; float arrow{}, ring{}; };
    bool gizmoShape(GizmoShape&) const;
    Handle gizmoHit(QPointF, int& axis) const;
    bool gizmoEvent(QEvent*);
    void paintGizmo(QPainter&);
    bool physicsEvent(QEvent*);
    void paintPhysics(QPainter&);
    bool surface(QPointF,QVector3D&,int&,QVector3D* normal=nullptr,QVector3D* direction=nullptr);
    bool libraryEvent(QEvent*);
    bool command(const QString&,const QJsonObject& = {});
    void paint();
    StudioWindow* _window;AnimationDocument* _document;GLView* _view;
    QMatrix4x4 _dragCamera;QSizeF _dragSize;QVector3D _dragPlane;
    Handle _drag{Handle::None};int _dragAxis{-1};QVector3D _dragVector;float _dragParam{};QPointF _lastMouse;
    bool _physicsDrag{};QVector3D _physicsOrigin,_physicsNormal;
};
}
