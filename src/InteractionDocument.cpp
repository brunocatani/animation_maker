#include "InteractionDocument.h"
#include "StudioWindow.h"
#include "glview.h"
#include "model/nifmodel.h"
#include "spells/blocks.h"
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QScopeGuard>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace animationmaker {
namespace {
constexpr float travel=164.999994f;
const QString sourceKey="meshes/furniture/cryopod/cryopodlever01.nif";
Transform native(const GripFrame& f){Transform t;t.translation=Vector3(f.position.x(),f.position.y(),f.position.z());t.rotation.fromQuat(Quat(f.rotation.scalar(),f.rotation.x(),f.rotation.y(),f.rotation.z()));t.scale=f.scale;return t;}
GripFrame nativeFrame(NifModel* m,QModelIndex n){auto p=m->get<Vector3>(n,"Translation");auto q=m->get<Matrix>(n,"Rotation").toQuat();return {{p[0],p[1],p[2]},{q[0],q[1],q[2],q[3]},m->get<float>(n,"Scale")};}
float number(const QJsonValue& v,float lo,float hi){gripRequire(v.isDouble()&&std::isfinite(v.toDouble())&&v.toDouble()>=lo&&v.toDouble()<=hi,"Value outside supported range");return float(v.toDouble());}
}
InteractionDocument::InteractionDocument(StudioWindow* w,QString root):_window(w),_root(std::move(root)){_rig.load(_root+"/data/normal-hand-rig.json");resetDrafts();}
void InteractionDocument::resetDrafts(){for(int h=0;h<2;++h){auto& d=_drafts[h];d={};d.name=QString("Cryopod crossbar · %1").arg(h?"left":"right");for(int i=0;i<15;++i){d.curls[i]=.3f;d.fingers[i]=extendedSlerp(_rig.bones[h][i].closed,_rig.bones[h][i].open,d.curls[i]);}d.handInPart.rotation=QQuaternion::fromEulerAngles(180,-90,0);d.handInPart.position=d.contact+QVector3D(0,-.6f,0)-d.handInPart.rotation.rotatedVector(palmReference(_rig,h));}}
void InteractionDocument::sourceChanged(QString model,QString hash,int count){_model=std::move(model);_hash=std::move(hash);_sourceBlocks=count;_preview=false;_libraryHand=false;_previewParts.clear();_leverBlock=-1;
    if(_model==sourceKey){auto* m=_window->model();for(int b=0;b<count;++b){auto n=m->getBlockIndex(b);if(m->blockInherits(n,"NiNode")&&m->get<QString>(n,"Name")=="Lever"){if(_leverBlock>=0){_leverBlock=-1;break;}_leverBlock=b;}}
        if(_leverBlock>=0&&(nativeFrame(m,m->getBlockIndex(_leverBlock)).position-pivotInObject()).length()>.1f)_leverBlock=-1;
    }
    _supported=_model==sourceKey&&_leverBlock>=0;_active=_testing=_held=_picking=false;_handRoot=-1;_boneIds.clear();_boneRest.clear();_angle=0;_input={};_instance={};resetDrafts();if(_supported){int hand;auto pose=decode(readGripJson(_root+"/data/cryo-lever-right-draft.json"),hand);_drafts[hand]=pose;}}
GripFrame InteractionDocument::partFrame()const{return compose(_instance,GripFrame{pivotInObject(),QQuaternion::fromAxisAndAngle(1,0,0,_angle),1});}
GripFrame InteractionDocument::handFrame()const{
    auto frame=compose(partFrame(),draft().handInPart);
    // Reference scale changes the handle and contact position, not the user's
    // hand or finger lengths. Preserve the authored contact in wrist space.
    const auto contactInHand=inverse(draft().handInPart).point(draft().contact);
    frame.scale=1;frame.position=contactWorld()-frame.rotation.rotatedVector(contactInHand);
    return frame;
}
QVector3D InteractionDocument::contactWorld()const{return partFrame().point(draft().contact);}
void InteractionDocument::prepareHand(){
    if(_handRoot>=0)return;
    auto* model=_window->model();NifModel incoming;
    const QString path=_root+"/local/assets/Meshes/Actors/Character/CharacterAssets/MaleHands.nif";
    gripRequire(incoming.loadFromFile(path),"Prepare the native hand mesh with PrepareHands.cmd before posing");
    auto roots=incoming.getRootLinks();gripRequire(roots.size()==1,"Expected one native hand root");
    QHash<QString,int> original;QHash<QString,GripFrame> rest;
    for(int b=0;b<incoming.getBlockCount();++b){auto n=incoming.getBlockIndex(b);if(!incoming.blockInherits(n,"NiNode"))continue;auto name=incoming.get<QString>(n,"Name");if(name.startsWith("RArm_")||name.startsWith("LArm_")){gripRequire(!original.contains(name),"Duplicate hand bone");original[name]=b;rest[name]=nativeFrame(&incoming,n);}}
    for(int h=0;h<2;++h){gripRequire(original.contains(h?"LArm_Hand":"RArm_Hand"),"Native hand wrist missing");for(int i=0;i<15;++i)gripRequire(original.contains(fingerName(h,i)),"Native finger missing");}
    {const bool held=model->holdUpdates(true);model->setState(BaseModel::Processing);auto restore=qScopeGuard([&]{model->restoreState();model->holdUpdates(held);});auto map=incoming.moveAllNiBlocks(model);gripRequire(map.contains(roots[0]),"Hand transfer failed");_handRoot=map[roots[0]];blockLink(model,model->getBlockIndex(0),model->getBlockIndex(_handRoot));for(auto it=original.cbegin();it!=original.cend();++it)_boneIds[it.key()]=map[it.value()];_boneRest=rest;}
}
QHash<int,Transform> InteractionDocument::overrides()const{
    QHash<int,Transform> result=_preview?_previewParts:QHash<int,Transform>{};if(_handRoot<0)return result;
    const bool library=_libraryHand&&!_active&&!_preview;
    // A zero root scale makes the skinned hand bounds NaN and breaks the camera
    // projection; a tiny scale hides the hand without a singular transform.
    GripFrame handRoot;handRoot.scale=(_active||_preview||library)?1:1e-4f;result[_handRoot]=native(handRoot);
    if(!_active&&!_preview&&!library)return result;
    if(_active&&!_preview){result[0]=native(_instance);result[_leverBlock]=native(compose(inverse(_instance),partFrame()));}
    const int shown=library?_libraryHandSide:_hand;
    for(int h=0;h<2;++h){const QString prefix=h?"LArm_":"RArm_";const auto wristRest=_boneRest[prefix+"Hand"];
        const GripFrame base=h!=shown?GripFrame{{},QQuaternion(),0}:library?_libraryWrist:_preview?_previewWrist:compose(inverse(_instance),handFrame());
        for(auto it=_boneIds.cbegin();it!=_boneIds.cend();++it)if(it.key().startsWith(prefix))result[it.value()]=native(compose(base,compose(inverse(wristRest),_boneRest[it.key()])));
        if(h==shown){auto pose=draft();if(library)for(int i=0;i<15;++i)pose.fingers[i]=_libraryFingers[i];auto fingers=fingerFrames(_rig,pose,h);for(int i=0;i<15;++i)result[_boneIds[fingerName(h,i)]]=native(compose(base,fingers[i]));}
    }return result;
}
void InteractionDocument::showLibraryHand(int hand,const GripFrame& wrist,const std::array<QQuaternion,15>& fingers){
    gripRequire(hand==0||hand==1,"Hand must be right or left");prepareHand();_libraryHandSide=hand;_libraryWrist=wrist;_libraryFingers=fingers;_libraryHand=true;
}
void InteractionDocument::preview(const QJsonObject& p){
    if(!p["enabled"].toBool(true)){_preview=false;_previewParts.clear();return;}
    gripRequire(p["model"]==_model,"Preview source differs from loaded object");
    const int hand=p["hand"].toString()=="left"?1:0;
    const auto wrist=readFrameJson(p["wrist"].toObject());
    const auto rotations=p["fingers"].toArray();gripRequire(rotations.size()==15,"Preview needs fifteen exact local finger rotations");
    auto draft=_drafts[hand];for(int i=0;i<15;++i)draft.fingers[i]=readRotation(rotations[i]);
    QHash<int,Transform> parts;auto* model=_window->model();
    for(auto entry:p["parts"].toArray()){
        const auto object=entry.toObject();const auto name=object["name"].toString();int found=-1;
        for(int b=0;b<_sourceBlocks;++b){auto n=model->getBlockIndex(b);if(model->blockInherits(n,"NiAVObject")&&model->get<QString>(n,"Name")==name){gripRequire(found<0,"Ambiguous preview node");found=b;}}
        gripRequire(found>=0,"Preview node missing: "+name);parts[found]=native(readFrameJson(object["local"].toObject()));
    }
    prepareHand();_hand=hand;_drafts[hand]=draft;_previewWrist=wrist;_previewParts=parts;_preview=true;_active=_testing=_held=_picking=false;
}
QJsonObject InteractionDocument::encode(int h)const{
    const auto& d=_drafts[h];QJsonArray fingers,curls;
    for(int i=0;i<15;++i){fingers.append(QJsonObject{{"bone",fingerName(h,i)},{"parent",i%3?fingerName(h,i-1):QString(h?"LArm_Hand":"RArm_Hand")},{"position",vectorJson(_rig.bones[h][i].position)},{"rotation",rotationJson(d.fingers[i])}});curls.append(d.curls[i]);}
    return {{"format","animation-maker-part-grip"},{"version",1},{"model",_model},{"sourceHash",_hash},{"nodePath","CryoPodLever01/Lever"},{"rigHash",_rig.hash},{"hand",h?"left":"right"},{"name",d.name},{"review",d.review},{"notes",d.notes},{"handInPart",frameJson(d.handInPart)},{"contact",vectorJson(d.contact)},{"radius",d.radius},{"fingers",fingers},{"curlHints",curls},{"mechanism",QJsonObject{{"type","hinge"},{"pivot",vectorJson(pivotInObject())},{"axis",QJsonArray{1,0,0}},{"minimumDegrees",-travel},{"maximumDegrees",0},{"closedDegrees",0},{"release","hold"}}},{"units","fallout4-game-units"},{"gameplayExecuted",false}};
}
PartGripDraft InteractionDocument::decode(const QJsonObject& j,int& h)const{
    gripRequire(j["format"]=="animation-maker-part-grip"&&j["version"]==1,"Unsupported grip format");
    gripRequire(j["model"]==_model&&j["nodePath"]=="CryoPodLever01/Lever","Grip belongs to a different source or part");
    gripRequire(j["units"]=="fallout4-game-units","Grip hand profile or units do not match");
    gripRequire(j["hand"]=="left"||j["hand"]=="right","Invalid hand");h=j["hand"]=="left"?1:0;
    // This proof is qualified to one measured mechanism; a file cannot quietly redefine it.
    gripRequire(j["mechanism"]==encode(h)["mechanism"],"Grip mechanism differs from the verified lever");
    PartGripDraft d;d.name=j["name"].toString().trimmed();d.notes=j["notes"].toString();d.review=j["review"].toString();
    gripRequire(!d.name.isEmpty()&&d.name.size()<=128&&d.notes.size()<=4096,"Invalid grip name or notes");gripRequire(d.review=="draft"||d.review=="approved","Invalid review state");gripRequire(d.review!="approved"||d.notes.trimmed().size()>=10,"Approved grips need review notes");
    d.handInPart=readFrameJson(j["handInPart"].toObject());gripRequire(std::abs(d.handInPart.scale-1)<1e-5,"Hand bone scale must remain one");d.contact=readVector(j["contact"]);d.radius=number(j["radius"],.1f,16);
    auto f=j["fingers"].toArray(),c=j["curlHints"].toArray();gripRequire(f.size()==15&&c.size()==15,"Expected all 15 joints");
    for(int i=0;i<15;++i){auto b=f[i].toObject();gripRequire(b["bone"]==fingerName(h,i)&&b["parent"]==(i%3?fingerName(h,i-1):QString(h?"LArm_Hand":"RArm_Hand")),"Finger order or hierarchy differs");gripRequire((readVector(b["position"])-_rig.bones[h][i].position).length()<.001f,"Finger bone lengths differ");d.fingers[i]=readRotation(b["rotation"]);d.curls[i]=number(c[i],-1,2);}
    return d;
}
QJsonObject InteractionDocument::state()const{
    auto j=encode(_hand);j["instance"]=frameJson(_instance);j["supported"]=_supported;j["active"]=_active;j["testing"]=_testing;j["held"]=_held;j["picking"]=_picking;j["guides"]=_guides;j["angleDegrees"]=_angle;j["progress"]=-_angle/travel;j["partWorld"]=frameJson(partFrame());j["handWorld"]=frameJson(handFrame());j["contactWorld"]=vectorJson(contactWorld());j["inputWorld"]=_held?QJsonValue(vectorJson(_input)):QJsonValue();j["palmInHand"]=vectorJson(palmReference(_rig,_hand));j["sourceBlocks"]=_sourceBlocks;j["handRoot"]=_handRoot;
    QJsonArray joints;for(const auto& f:fingerFrames(_rig,draft(),_hand))joints.append(frameJson(compose(handFrame(),f)));j["jointWorld"]=joints;
    j["message"]=_supported?"Offline hinge and hand preview · no collision or quest execution":"Interaction proof supports the verified CryoPodLever01 source; other animations remain available in reference mode";return j;
}
QString InteractionDocument::outputPath(const QString& name)const{auto path=QDir::cleanPath(QFileInfo(name).isAbsolute()?name:_root+"/"+name);gripRequire(path.startsWith(_root+"/workspace/",Qt::CaseInsensitive),"Save grips inside Animation Maker/workspace");return path;}
void InteractionDocument::importFingers(const QString& path){
    const auto j=readGripJson(path);auto d=draft();const QString side=_hand?"left":"right";
    if(j["format"]=="reload-maker-hand-pose"){
        gripRequire(j["version"]==1&&j["hand"]==side&&j["units"]=="fallout4-game-units"&&j["rotationLayout"]=="row-major-3x3"&&j["convention"]=="fallout4-first-person-native-parent-local-v1"&&j["fingerLocalTransformMask"].toInt()==0x7fff,"Reload Maker pose convention or hand differs");auto f=j["fingerLocalTransforms"].toArray();gripRequire(f.size()==15,"Incomplete pose");
        for(int i=0;i<15;++i){auto b=f[i].toObject();gripRequire(b["bone"]==fingerName(_hand,i)&&b["parent"]==(i%3?fingerName(_hand,i-1):QString(_hand?"LArm_Hand":"RArm_Hand")),"Finger hierarchy differs");gripRequire((readVector(b["translate"])-_rig.bones[_hand][i].position).length()<.05f&&std::abs(b["scale"].toDouble()-1)<.001,"Different hand skeleton; retarget before importing");d.fingers[i]=readRows(b["rotate"]);d.curls[i]=-1;}
    }else if(j["format"]==1&&j.contains(side)){auto hand=j[side].toObject();auto f=hand["joints"].toArray();gripRequire(hand["present"].toBool()&&f.size()==15,"Offset Maker project has no complete pose for this hand");for(int i=0;i<15;++i){d.fingers[i]=readRotation(f[i]);d.curls[i]=-1;}}
    else gripRequire(false,"Import a matching Reload Maker hand pose or Offset Maker project");
    d.review="draft";d.notes="Finger shape imported from "+QFileInfo(path).fileName()+"; wrist placement retained for lever review.";_drafts[_hand]=d;
}
QJsonObject InteractionDocument::execute(const QString& method,const QJsonObject& p){
    if(method=="grip_library"){QJsonArray rows;QDir dir(_root+"/workspace/grips");for(const auto& f:dir.entryInfoList({"*.json"},QDir::Files,QDir::Name)){try{auto j=readGripJson(f.absoluteFilePath());rows.append(QJsonObject{{"path",f.absoluteFilePath()},{"name",j["name"]},{"hand",j["hand"]},{"review",j["review"]},{"model",j["model"]}});}catch(const std::exception& e){rows.append(QJsonObject{{"path",f.absoluteFilePath()},{"error",QString::fromUtf8(e.what())}});}}return {{"grips",rows}};}
    if(method=="interaction_mode"){
        bool enabled=p["active"].toBool();gripRequire(!enabled||_supported,"Select the verified cryopod lever for this proof");
        if(enabled&&!_active){float sampled=0;for(auto* node:_window->getGLView()->getScene()->getNodes())if(node&&node->id()==_leverBlock){const auto& r=node->localTrans().rotation;sampled=std::atan2(r(2,1),r(1,1))*180.f/3.14159265358979323846f;}prepareHand();_angle=std::clamp(sampled,-travel,0.f);}
        _active=enabled;_held=_testing=_picking=false;return {};
    }
    gripRequire(_supported&&_active,"Enter Pose & interact on the cryopod lever first");
    if(method=="interaction_test"){_testing=p["enabled"].toBool();_held=_picking=false;}
    else if(method=="interaction_guides")_guides=p["enabled"].toBool();
    else if(method=="interaction_instance"){gripRequire(!_held,"Release the grab before moving the object");_instance=readFrameJson(p["transform"].toObject());}
    else if(method=="interaction_angle"){gripRequire(!_held,"Release the current grab first");_angle=number(p["degrees"],-travel-.0001f,0);}
    else if(method=="interaction_reset"){_angle=0;_held=_picking=false;}
    else if(method=="grab_begin"){gripRequire(_testing&&!_held,"Enter Test grab before acquiring");auto input=readVector(p["point"]);gripRequire((input-contactWorld()).length()<=draft().radius*_instance.scale,"Grab the authored contact region on the crossbar");auto radial=input-pivot();(void)hingeIncrement(radial,radial,axis());_input=input;_lastRadial=radial;_grabAngle=_angle;_held=true;}
    else if(method=="grab_update"){gripRequire(_held,"No active grab");auto input=readVector(p["point"]);auto radial=input-pivot();float step=hingeIncrement(_lastRadial,radial,axis());_angle=std::clamp(_angle+step,-travel,0.f);_lastRadial=radial;_input=input;}
    else if(method=="grab_release"){if(p["cancel"].toBool()&&_held)_angle=_grabAngle;_held=false;}
    else if(method=="grip_pick"){gripRequire(!_testing,"Leave Test grab to edit");_picking=p["enabled"].toBool();}
    else if(method=="grip_hand"){gripRequire(!_held,"Release the grab before switching hands");gripRequire(p["hand"]=="left"||p["hand"]=="right","Choose left or right");_hand=p["hand"]=="left"?1:0;_picking=false;}
    else if(method=="grip_metadata"){auto d=draft();d.name=p["name"].toString().trimmed();d.notes=p["notes"].toString();gripRequire(!d.name.isEmpty()&&d.name.size()<=128&&d.notes.size()<=4096,"Invalid grip name or notes");_drafts[_hand]=d;}
    else if(method=="grip_contact"){
        gripRequire(!_testing,"Leave Test grab to edit");auto point=readVector(p["pointInPart"]);gripRequire(std::abs(point.x())<=4.3&&point.y()>=-2.7&&point.y()<=1.2&&point.z()>=-6.1&&point.z()<=1.4,"Contact is outside the lever surface bounds");auto d=draft();d.contact=point;d.handInPart.position=d.contact-d.handInPart.rotation.rotatedVector(palmReference(_rig,_hand));d.review="draft";_drafts[_hand]=d;_picking=false;
    }else if(method=="grip_placement"){
        gripRequire(!_testing,"Leave Test grab to edit");auto d=draft();if(p.contains("position"))d.handInPart.position=readVector(p["position"]);if(p.contains("rotation"))d.handInPart.rotation=readRotation(p["rotation"]);if(p.contains("euler"))d.handInPart.rotation=QQuaternion::fromEulerAngles(readVector(p["euler"]));if(p.contains("radius"))d.radius=number(p["radius"],.1,16);d.review="draft";_drafts[_hand]=d;
    }else if(method=="grip_finger"){
        gripRequire(!_testing,"Leave Test grab to edit");auto d=draft();int i=p["joint"].toInt(-1);gripRequire(i>=0&&i<15,"Choose one of the 15 joints");if(p.contains("curl")){d.curls[i]=number(p["curl"],0,2);d.fingers[i]=extendedSlerp(_rig.bones[_hand][i].closed,_rig.bones[_hand][i].open,d.curls[i]);}else{d.fingers[i]=p.contains("rotation")?readRotation(p["rotation"]):QQuaternion::fromEulerAngles(readVector(p["euler"]));d.curls[i]=-1;}d.review="draft";_drafts[_hand]=d;
    }else if(method=="grip_import"){gripRequire(!_testing,"Leave Test grab to import");importFingers(p["path"].toString());}
    else if(method=="grip_load"){gripRequire(!_held,"Release before loading a grip");int h;auto d=decode(readGripJson(p["path"].toString()),h);_hand=h;_drafts[h]=d;_testing=_picking=false;}
    else if(method=="grip_save"){
        auto d=draft();if(p.contains("name"))d.name=p["name"].toString().trimmed();if(p.contains("notes"))d.notes=p["notes"].toString();if(p["approve"].toBool())d.review="approved";auto old=_drafts[_hand];_drafts[_hand]=d;
        try{auto data=encode(_hand);int h;decode(data,h);auto name=p["path"].toString();if(name.isEmpty())name="workspace/grips/"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".json";const auto path=outputPath(name);gripRequire(!QFileInfo::exists(path),"Grip snapshots are immutable; save a new snapshot");writeGripJson(path,data);return {{"path",path},{"deployed",false}};}catch(...){_drafts[_hand]=old;throw;}
    }else gripRequire(false,"Unknown interaction command: "+method);
    return {};
}
QJsonObject InteractionDocument::session()const{return {{"instance",frameJson(_instance)},{"active",_active},{"hand",_hand},{"angleDegrees",_angle},{"guides",_guides},{"right",encode(0)},{"left",encode(1)}};}
void InteractionDocument::restoreSession(const QJsonObject& s){if(s.isEmpty()||!_supported)return;int h0,h1;auto right=decode(s["right"].toObject(),h0),left=decode(s["left"].toObject(),h1);gripRequire(h0==0&&h1==1,"Invalid session handedness");int h=s["hand"].toInt(-1);gripRequire(h>=0&&h<2,"Invalid session hand");float angle=number(s["angleDegrees"],-travel-.0001f,0);const auto instance=s.contains("instance")?readFrameJson(s["instance"].toObject()):GripFrame{};if(s["active"].toBool())prepareHand();_drafts={right,left};_instance=instance;_hand=h;_angle=angle;_active=s["active"].toBool();_guides=s["guides"].toBool();_held=_testing=_picking=false;}
}
