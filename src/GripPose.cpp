#include "GripPose.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>
#include <QJsonDocument>
#include <cmath>
#include <algorithm>
#include <stdexcept>

namespace animationmaker {
void gripRequire(bool ok,const QString& why){if(!ok)throw std::runtime_error(why.toStdString());}
QVector3D GripFrame::point(QVector3D p)const{return position+rotation.rotatedVector(p*scale);}
GripFrame compose(const GripFrame& a,const GripFrame& b){return {a.point(b.position),a.rotation*b.rotation,a.scale*b.scale};}
GripFrame inverse(const GripFrame& f){auto q=f.rotation.conjugated();return {-q.rotatedVector(f.position)/f.scale,q,1/f.scale};}
QJsonArray vectorJson(QVector3D p){return {p.x(),p.y(),p.z()};}
QVector3D readVector(const QJsonValue& v){auto a=v.toArray();gripRequire(a.size()==3,"Expected a three-component vector");for(auto n:a)gripRequire(n.isDouble()&&std::isfinite(n.toDouble())&&std::abs(n.toDouble())<1e6,"Invalid vector component");return {float(a[0].toDouble()),float(a[1].toDouble()),float(a[2].toDouble())};}
QJsonArray rotationJson(QQuaternion q){return {q.x(),q.y(),q.z(),q.scalar()};}
QQuaternion readRotation(const QJsonValue& v){auto a=v.toArray();gripRequire(a.size()==4,"Expected quaternion xyzw");for(auto n:a)gripRequire(n.isDouble()&&std::isfinite(n.toDouble()),"Invalid quaternion");QQuaternion q(a[3].toDouble(),a[0].toDouble(),a[1].toDouble(),a[2].toDouble());gripRequire(std::abs(q.length()-1)<.001f,"Rotation must be normalized");return q.normalized();}
QJsonObject frameJson(const GripFrame& f){return {{"position",vectorJson(f.position)},{"rotation",rotationJson(f.rotation)},{"scale",f.scale}};}
GripFrame readFrameJson(const QJsonObject& j){auto scale=j["scale"].toDouble(-1);gripRequire(std::isfinite(scale)&&scale>=.01&&scale<=100,"Invalid uniform scale");return {readVector(j["position"]),readRotation(j["rotation"]),float(scale)};}
QQuaternion readRows(const QJsonValue& value,int stride,bool transpose){auto a=value.toArray();gripRequire(a.size()==stride*3,"Invalid rotation matrix size");QMatrix3x3 m;for(int r=0;r<3;++r)for(int c=0;c<3;++c){auto v=a[r*stride+c];gripRequire(v.isDouble()&&std::isfinite(v.toDouble()),"Invalid rotation component");if(transpose)m(c,r)=float(v.toDouble());else m(r,c)=float(v.toDouble());}for(int r=0;r<3;++r)for(int c=0;c<3;++c){float d=0;for(int k=0;k<3;++k)d+=m(r,k)*m(c,k);gripRequire(std::abs(d-(r==c?1.f:0.f))<.005f,"Non-orthonormal finger rotation");}QVector3D x(m(0,0),m(1,0),m(2,0)),y(m(0,1),m(1,1),m(2,1)),z(m(0,2),m(1,2),m(2,2));gripRequire(QVector3D::dotProduct(QVector3D::crossProduct(x,y),z)>.995f,"Reflected rotation is not a hand basis");return QQuaternion::fromRotationMatrix(m).normalized();}
QQuaternion extendedSlerp(QQuaternion a,QQuaternion b,float t){gripRequire(std::isfinite(t)&&t>=0&&t<=2,"Curl must be between 0 and 2");a.normalize();b.normalize();float dot=QQuaternion::dotProduct(a,b);if(dot<0){b=-b;dot=-dot;}dot=std::clamp(dot,-1.f,1.f);if(dot>.9995f)return (a*(1-t)+b*t).normalized();float angle=std::acos(dot);return (a*(std::sin((1-t)*angle)/std::sin(angle))+b*(std::sin(t*angle)/std::sin(angle))).normalized();}
QJsonObject readGripJson(const QString& path){QFile f(path);gripRequire(f.open(QIODevice::ReadOnly),"Cannot read "+path);gripRequire(f.size()<=512*1024,"Grip document too large");QJsonParseError e;auto d=QJsonDocument::fromJson(f.readAll(),&e);gripRequire(e.error==QJsonParseError::NoError&&d.isObject(),"Invalid grip JSON");return d.object();}
void writeGripJson(const QString& path,const QJsonObject& j){QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile f(path);f.setDirectWriteFallback(false);gripRequire(f.open(QIODevice::WriteOnly),"Cannot save "+path);auto bytes=QJsonDocument(j).toJson();gripRequire(f.write(bytes)==bytes.size()&&f.commit(),"Cannot finish saving "+path);}
QString fingerName(int hand,int i){return QString(hand?"LArm_Finger%1%2":"RArm_Finger%1%2").arg(i/3+1).arg(i%3+1);}
void GripRig::load(const QString& path){auto j=readGripJson(path);gripRequire(j["profile"]=="frik-normal-authored-v1","Unsupported hand profile");hash=j["sourceHash"].toString();auto refs=j["bones"].toArray();gripRequire(refs.size()==30,"Incomplete normal hand rig");for(int h=0;h<2;++h)for(int i=0;i<15;++i){bool found=false;for(auto v:refs){auto b=v.toObject();if(b["name"]!=fingerName(h,i))continue;gripRequire(!found,"Duplicate rig joint");found=true;bones[h][i]={readVector(b["translate"]),readRows(b["closed"],4,true),readRows(b["open"],4,true)};}gripRequire(found,"Missing finger "+fingerName(h,i));}}
std::array<GripFrame,15> fingerFrames(const GripRig& rig,const PartGripDraft& pose,int hand){std::array<GripFrame,15> result;for(int i=0;i<15;++i){GripFrame local{rig.bones[hand][i].position,pose.fingers[i],1};result[i]=i%3?compose(result[i-1],local):local;}return result;}
QVector3D palmReference(const GripRig& rig,int hand){QVector3D p;for(int i=0;i<15;i+=3)p+=rig.bones[hand][i].position;p/=6.f;p.setY(-.25f);return p;}
bool pointerRay(const QMatrix4x4& m,QSizeF size,QPointF p,GripRay& ray){if(size.width()<=0||size.height()<=0)return false;bool ok;auto inv=m.inverted(&ok);if(!ok)return false;QVector3D v[2];for(int i=0;i<2;++i){auto a=inv*QVector4D(float(p.x()/size.width()*2-1),float(1-p.y()/size.height()*2),i?1:-1,1);if(std::abs(a.w())<1e-8f)return false;v[i]=a.toVector3DAffine();}if((v[1]-v[0]).lengthSquared()<1e-10f)return false;ray={v[0],(v[1]-v[0]).normalized()};return true;}
bool planePoint(const GripRay& ray,QVector3D origin,QVector3D normal,QVector3D& result){float d=QVector3D::dotProduct(ray.direction,normal);if(std::abs(d)<1e-4f)return false;float t=QVector3D::dotProduct(origin-ray.origin,normal)/d;if(t<0||!std::isfinite(t))return false;result=ray.origin+ray.direction*t;return true;}
bool screenPoint(const QMatrix4x4& m,QSizeF size,QVector3D p,QPointF& out){auto v=m*QVector4D(p,1);if(v.w()<=1e-6f)return false;auto n=v.toVector3DAffine();if(n.z()< -1||n.z()>1)return false;out={(n.x()+1)*size.width()/2,(1-n.y())*size.height()/2};return true;}
float hingeIncrement(QVector3D a,QVector3D b,QVector3D axis){a-=axis*QVector3D::dotProduct(a,axis);b-=axis*QVector3D::dotProduct(b,axis);gripRequire(a.lengthSquared()>.01f&&b.lengthSquared()>.01f,"Input is too close to the hinge axis");a.normalize();b.normalize();return std::atan2(QVector3D::dotProduct(axis,QVector3D::crossProduct(a,b)),QVector3D::dotProduct(a,b))*180.f/3.14159265358979323846f;}
}
