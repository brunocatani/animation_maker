#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QQuaternion>
#include <QMatrix4x4>
#include <QSizeF>
#include <QPointF>
#include <array>

namespace animationmaker {
struct GripFrame {
    QVector3D position{};
    QQuaternion rotation{};
    float scale{1};
    QVector3D point(QVector3D p) const;
};
GripFrame compose(const GripFrame&,const GripFrame&);
GripFrame inverse(const GripFrame&);
QJsonObject frameJson(const GripFrame&);
GripFrame readFrameJson(const QJsonObject&);
QJsonArray vectorJson(QVector3D);
QVector3D readVector(const QJsonValue&);
QJsonArray rotationJson(QQuaternion);
QQuaternion readRotation(const QJsonValue&);
QQuaternion readRows(const QJsonValue&,int stride=3,bool transpose=false);
QQuaternion extendedSlerp(QQuaternion,QQuaternion,float);
void gripRequire(bool,const QString&);
QJsonObject readGripJson(const QString&);
void writeGripJson(const QString&,const QJsonObject&);
QString fingerName(int hand,int joint);
struct GripBone {QVector3D position;QQuaternion closed,open;};
struct GripRig {
    QString hash;
    std::array<std::array<GripBone,15>,2> bones;
    void load(const QString& path);
};
struct PartGripDraft {
    QString name{"Cryopod crossbar"},review{"draft"},notes;
    GripFrame handInPart;
    QVector3D contact{0,-2,-5.1f};
    float radius{3};
    std::array<QQuaternion,15> fingers;
    std::array<float,15> curls{};
};
std::array<GripFrame,15> fingerFrames(const GripRig&,const PartGripDraft&,int hand);
QVector3D palmReference(const GripRig&,int hand);
struct GripRay {QVector3D origin,direction;};
bool pointerRay(const QMatrix4x4&,QSizeF,QPointF,GripRay&);
bool planePoint(const GripRay&,QVector3D origin,QVector3D normal,QVector3D& result);
bool screenPoint(const QMatrix4x4&,QSizeF,QVector3D,QPointF&);
float hingeIncrement(QVector3D before,QVector3D after,QVector3D axis);
}
