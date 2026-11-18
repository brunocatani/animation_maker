#include "StudioWindow.h"
#include "glview.h"
#include "gl/glshape.h"
#include "gl/renderer.h"
#include "model/nifmodel.h"
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>

QMatrix4x4 GLView::animationWorldToClip()const {
    QMatrix4x4 projection,viewMatrix;
    if(!scene||!glContext||!glContext->globalUniforms){projection.fill(0);return projection;}
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)projection(r,c)=glContext->globalUniforms->projectionMatrix[c][r];
    const auto origin=scene->view*Vector3(0,0,0);
    const Vector3 basis[]{scene->view*Vector3(1,0,0)-origin,scene->view*Vector3(0,1,0)-origin,scene->view*Vector3(0,0,1)-origin};
    for(int r=0;r<3;++r){for(int c=0;c<3;++c)viewMatrix(r,c)=basis[c][r];viewMatrix(r,3)=origin[r];}
    return projection*viewMatrix;
}
void GLView::animationSetOverrides(const QHash<int,Transform>& values){scene->animationOverrides=values;}

QVector<QVector3D> GLView::studioGeometryBounds(const QVector<int>& blocks) {
    if(!scene||!isValid()||blocks.isEmpty())return {};
    makeCurrent();paintGL();doneCurrent();
    const QSet<int> allowed(blocks.cbegin(),blocks.cend());
    QVector3D low(std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max()),high=-low;
    bool any=false;
    const auto include=[&](const Vector3& p) {
        if(!std::isfinite(p[0])||!std::isfinite(p[1])||!std::isfinite(p[2]))return;
        for(int axis=0;axis<3;++axis){low[axis]=std::min(low[axis],p[axis]);high[axis]=std::max(high[axis],p[axis]);}any=true;
    };
    for(const auto* shape:scene->shapes) {
        if(!shape||!allowed.contains(shape->id())||shape->isHidden())continue;
        for(const auto& p:shape->animationWorldVertices())include(p);
    }
    if(!any||(high-low).lengthSquared()<1e-8f)return {};
    // Native pan/right-drag sensitivity uses this same physical reference.
    axis=(high-low).length()*.5f;
    QVector<QVector3D> points;for(float x:{low.x(),high.x()})for(float y:{low.y(),high.y()})for(float z:{low.z(),high.z()})points.append({x,y,z});
    return points;
}

bool GLView::studioFitBounds(const QVector<QVector3D>& points) {
    if(points.isEmpty()||!scene||!isValid()||width()<1||height()<1)return false;
    // Finish renderer updates before reading camera orientation. Fitting is
    // synchronous: a later paint must not reset a subsequent zoom request.
    makeCurrent();paintGL();doneCurrent();
    QVector3D center;for(const auto& p:points)center+=p;center/=float(points.size());
    const float tanY=std::tan(float(cfg.fov)*float(M_PI)/360.f)*.78f;
    const float tanX=tanY*float(width())/float(height());
    float distance=.1f,halfExtent=.1f;
    for(const auto& p:points) {
        const auto d=p-center;const auto q=scene->view.rotation*Vector3(d.x(),d.y(),d.z());
        distance=std::max(distance,q[2]+std::max(std::abs(q[0])/tanX,std::abs(q[1])/tanY));
        halfExtent=std::max(halfExtent,std::max(std::abs(q[0])*float(height())/float(width()),std::abs(q[1])));
    }
    if(!std::isfinite(distance)||distance<=0)return false;
    Pos=Vector3(-center.x(),-center.y(),-center.z());Zoom=1.f;
    if(view==ViewWalk)view=ViewUser;
    Dist=perspectiveMode?distance*.5f:halfExtent/.78f;
    doCenter=false;updateViewpoint();update();
    makeCurrent();paintGL();doneCurrent();return true;
}

QJsonObject GLView::studioCameraState()const {
    return {{"position",QJsonArray{Pos[0],Pos[1],Pos[2]}},{"rotation",QJsonArray{Rot[0],Rot[1],Rot[2]}},
        {"distance",Dist},{"zoom",Zoom},{"perspective",perspectiveMode},{"view",int(view)}};
}
bool GLView::studioRestoreCamera(const QJsonObject& value) {
    const auto p=value["position"].toArray(),r=value["rotation"].toArray();
    const double d=value["distance"].toDouble(-1),z=value["zoom"].toDouble(-1);const int v=value["view"].toInt(-1);
    if(p.size()!=3||r.size()!=3||!std::isfinite(d)||!std::isfinite(z)||d<=0||d>1e8||z<.05||z>20||v<int(ViewDefault)||v>int(ViewUser))return false;
    for(int i=0;i<3;++i)if(!p[i].isDouble()||!r[i].isDouble()||!std::isfinite(p[i].toDouble())||!std::isfinite(r[i].toDouble())||std::abs(p[i].toDouble())>1e8)return false;
    Pos=Vector3(p[0].toDouble(),p[1].toDouble(),p[2].toDouble());Rot=Vector3(r[0].toDouble(),r[1].toDouble(),r[2].toDouble());
    Dist=float(d);Zoom=float(z);view=ViewState(v);perspectiveMode=value["perspective"].toBool(true);doCenter=false;updateViewpoint();update();
    if(isValid()){makeCurrent();paintGL();doneCurrent();}return true;
}


void GLView::animationEvaluate(const QString& sequence,float seconds,bool rebuild) {
    if(!scene||!model)return;
    if(!isValid())return;
    makeCurrent();
    for(int pass=0;doCompile&&pass<2;++pass)paintGL();
    if(rebuild){scene->animGroup.clear();scene->make(model,false);scene->setSequence(sequence);}
    scene->animate=true;time=seconds;doCenter=false;
    scene->transform(scene->view,time);
    paintGL();doneCurrent();update();
}

// Evaluated native skin matrices/weights, shared with Offset Maker.
QVector<Vector3> Shape::animationWorldVertices() const {
    QVector<Vector3> result;result.reserve(verts.size());
    for(qsizetype i=0;i<verts.size();++i){
        Vector3 p=verts[i];
        if(!transformRigid&&size_t(i)<boneWeights0.size()){
            Vector3 sum(0,0,0);float total=0;
            for(int j=0;j<8;++j){
                if(j>=4&&size_t(i)>=boneWeights1.size())break;
                const float encoded=(j<4?boneWeights0[i][j]:boneWeights1[i][j-4]);
                if(!(encoded>0))break;
                const int bone=int(encoded);const float w=encoded-bone;
                if(bone<0||size_t(bone*3+2)>=boneTransforms.size())continue;
                for(int r=0;r<3;++r){const auto& row=boneTransforms[bone*3+r];sum[r]+=w*(row[0]*p[0]+row[1]*p[1]+row[2]*p[2]+row[3]);}total+=w;
            }
            if(total>0)p=sum*(1.f/total);
        }result.append(worldTrans()*p);
    }return result;
}
