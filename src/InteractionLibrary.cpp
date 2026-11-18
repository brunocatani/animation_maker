#include "InteractionLibrary.h"
#include "StudioWindow.h"
#include "glview.h"
#include "model/nifmodel.h"
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <cmath>
#include <algorithm>
namespace animationmaker {
namespace {
QJsonObject read(const QString& path){QFile f(path);gripRequire(f.open(QIODevice::ReadOnly),"Cannot read interaction library: "+path);gripRequire(f.size()<64*1024*1024,"Interaction library too large");QJsonParseError e;auto d=QJsonDocument::fromJson(f.readAll(),&e);gripRequire(e.error==QJsonParseError::NoError&&d.isObject(),"Invalid interaction library JSON");return d.object();}
GripFrame sample(QJsonArray frames,double t){gripRequire(!frames.isEmpty(),"Missing authored motion");const double x=std::clamp(t,0.,1.)*(frames.size()-1);int i=int(x);auto a=readFrameJson(frames[i].toObject()),b=readFrameJson(frames[std::min(i+1,int(frames.size()-1))].toObject());float f=float(x-i);return {a.position*(1-f)+b.position*f,QQuaternion::slerp(a.rotation,b.rotation,f),a.scale*(1-f)+b.scale*f};}
Transform native(const GripFrame& f){Transform t;t.translation=Vector3(f.position.x(),f.position.y(),f.position.z());t.rotation.fromQuat(Quat(f.rotation.scalar(),f.rotation.x(),f.rotation.y(),f.rotation.z()));t.scale=f.scale;return t;}
GripFrame nativeFrame(const Transform& t){auto q=t.rotation.toQuat();return {{t.translation[0],t.translation[1],t.translation[2]},{q[0],q[1],q[2],q[3]},t.scale};}
// Object family for browsing, from the kind and the model name.
QString categoryOf(const QJsonObject& p){
 const auto kind=p["kind"].toString();if(kind=="Press"||kind=="CoveredButton")return "Buttons";
 const auto name=QFileInfo(p["model"].toString()).completeBaseName().toLower()+" "+p["id"].toString().toLower();
 for(const char* w:{"lever","switch"})if(name.contains(w))return "Levers & switches";
 for(const char* w:{"fridge","refrigerator","safe","locker","case","box","cabinet","bureau","curio","lid","container","console","shower"})if(name.contains(w))return "Containers & lids";
 for(const char* w:{"door","gate","hatch","shutter","elevator","shelter"})if(name.contains(w))return "Doors & gates";
 return "Other";
}
QJsonObject summary(QJsonObject p,const QJsonObject& reviews){QString id=p["id"].toString();bool enabled=p["enabled"].toBool(true)&&(!p["bases"].toArray().isEmpty()||p.contains("special"));return {{"id",id},{"model",p["model"]},{"kind",p["kind"]},{"enabled",enabled},{"reason",p["disabledReason"].toString(enabled?"Implemented; current-build in-game verification pending":"Reference only; no placed base record")},{"part",p["pushNode"]},{"radius",p["radius"]},{"requestedEnabled",reviews[id].toObject()["requestedEnabled"].toBool(enabled)},{"reviewed",reviews.contains(id)},{"review",reviews[id].toObject()},{"category",categoryOf(p)},{"bases",p["bases"]},{"leaves",std::max<int>(1,int(p["leaves"].toArray().size()))},{"sites",int(p["grabSites"].toArray().size())},{"duration",p["sourceDuration"].toDouble()},{"special",p["special"].toString()}};}
}
namespace {
// Validation instances keep their saved poses away from the shipped library.
QString posePath(const QString& root,const QString& reviewRoot){
 const auto shipped=root+"/data/grab-poses.json";if(qEnvironmentVariable("ANIMATION_MAKER_VALIDATION")!="1")return shipped;
 const auto copy=reviewRoot+"/grab-poses.json";if(!QFile::exists(copy)){QDir().mkpath(reviewRoot);QFile::copy(shipped,copy);QFile(copy).setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner);}return copy;}
}
QString InteractionLibrary::modRoot(){const auto root=qEnvironmentVariable("ROCK_INTERACTIVE_OBJECTS_DIR");gripRequire(!root.isEmpty(),"Set ROCK_INTERACTIVE_OBJECTS_DIR to the ROCK Interactive Objects checkout");return root;}
InteractionLibrary::InteractionLibrary(StudioWindow* w,QString root):_window(w),_root(std::move(root)),_reviewRoot(_root+(qEnvironmentVariable("ANIMATION_MAKER_VALIDATION")=="1"?"/local/validation-reviews":"/review/interactive_objects")),_grabStore(_reviewRoot+"/grab-points.json"),_poses(posePath(_root,_reviewRoot)){_rig.load(_root+"/data/normal-hand-rig.json");_poses.load();}
void InteractionLibrary::reload(){
 auto data=read(modRoot()+"/data/world-profiles.json");gripRequire(data["format"]=="rock-world-profiles","Unexpected runtime profile format");auto items=data["profiles"].toArray();
 auto cryo=read(modRoot()+"/data/cryo-lever-grip.json");QJsonArray frames;auto mechanism=cryo["mechanism"].toObject();
 for(int i=0;i<=80;++i)frames.append(frameJson({readVector(mechanism["pivot"]),QQuaternion::fromAxisAndAngle(1,0,0,float(-165.*i/80)),1}));
 items.append(QJsonObject{{"id","vault111-spouse-pod-lever"},{"model",cryo["model"]},{"kind","Grab"},{"special","cryo"},{"pushNode","Lever"},{"radius",cryo["radius"]},{"contact",cryo["contact"]},{"contactFrames",frames},{"tracks",QJsonObject{{"Lever",frames}}},{"instructions","Vault 111 spouse pod only. Grab the crossbar; release past halfway to open or close."}});
 _entries=items;++_entriesRevision;const auto path=_reviewRoot+"/reviews.json";_reviews=QFile::exists(path)?read(path):QJsonObject{};_grabStore.load();
 if(!_selected.isEmpty()){auto id=_selected["id"].toString();auto updated=entry(id);if(updated["model"]==_selected["model"])_selected=updated;else clear();}
}
QJsonArray InteractionLibrary::entries()const{QJsonArray out;for(auto v:_entries){auto row=summary(v.toObject(),_reviews);row["grabPoints"]=int(_grabStore.points(row["id"].toString()).size());out.append(row);}return out;}
QJsonObject InteractionLibrary::entry(const QString& id)const{for(auto v:_entries)if(v.toObject()["id"]==id)return v.toObject();throw std::runtime_error("Interaction is not in the library");}
void InteractionLibrary::select(const QString& id){bind(id);_active=true;}
QStringList InteractionLibrary::movingParts()const{QStringList out;for(auto i=_blocks.cbegin();i!=_blocks.cend();++i)if(_selected["tracks"].toObject().contains(i.key())&&moving(i.key()))out.append(i.key());return out;}
double InteractionLibrary::duration()const{const double d=_selected["sourceDuration"].toDouble();return std::isfinite(d)&&d>.05?d:1.5;}
void InteractionLibrary::bind(const QString& id){_selected=entry(id);_progress=0;_active=false;_warnings.clear();_blocks.clear();auto* m=_window->model();for(int b=0;b<m->getBlockCount();++b){auto n=m->getBlockIndex(b);if(m->blockInherits(n,"NiAVObject")){auto name=m->get<QString>(n,"Name");if(!_blocks.contains(name))_blocks[name]=b;}}
 auto tracks=_selected["tracks"].toObject();for(auto i=tracks.begin();i!=tracks.end();++i)if(!_blocks.contains(i.key()))_warnings.append("Missing part: "+i.key());
 _trackLeaves.clear();_leafDriven=false;_leafProgress={};
 const auto leaves=_selected["leaves"].toArray();for(int l=0;l<std::min<int>(int(leaves.size()),kMaxLibraryLeaves);++l)for(const auto& t:leaves[l].toObject()["tracks"].toArray())_trackLeaves[t.toString()]=l;
 _grabs.clear();_grabIndex=-1;_placing=_replacing=false;
 for(const auto& point:_grabStore.points(id)){if(_blocks.contains(point.part)&&tracks.contains(point.part))_grabs.append(point);else _warnings.append("Grab point on missing part: "+point.part);}
 if(!_grabs.isEmpty())_grabIndex=0;
}
void InteractionLibrary::seek(double value){gripRequire(_active&&!_selected.isEmpty(),"Select a library interaction first");gripRequire(std::isfinite(value)&&value>=0&&value<=1,"Interaction progress must be between 0 and 1");_progress=value;_leafDriven=false;}
int InteractionLibrary::leafCount()const{const int n=int(_selected["leaves"].toArray().size());return n<1?1:std::min(n,kMaxLibraryLeaves);}
LibraryLeaf InteractionLibrary::leaf(int index)const{
 // Same defaults as WorldControl::leaf(): one implicit latched leaf whose
 // handle phase ends at startingEnd.
 const auto leaves=_selected["leaves"].toArray();if(leaves.isEmpty()||index<0||index>=leafCount())return {_selected["startingEnd"].toDouble(0),true,-1};
 const auto l=leaves[index].toObject();return {l["start"].toDouble(),l["latched"].toBool(true),l["referenceSite"].toInt(-1)};}
int InteractionLibrary::trackLeaf(const QString& track)const{return _trackLeaves.value(track,0);}
void InteractionLibrary::setLeafProgress(const std::array<double,kMaxLibraryLeaves>& values){gripRequire(_active&&!_selected.isEmpty(),"Select a library interaction first");for(double v:values)gripRequire(std::isfinite(v)&&v>=0&&v<=1,"Leaf progress must be between 0 and 1");_leafProgress=values;_leafDriven=true;_progress=values[0];}
double InteractionLibrary::leafProgress(int index)const{return _leafDriven&&index>=0&&index<kMaxLibraryLeaves?_leafProgress[index]:_progress;}
double InteractionLibrary::trackProgress(const QString& track)const{return leafProgress(trackLeaf(track));}
QHash<int,Transform> InteractionLibrary::overrides()const{
 QHash<int,Transform> out;if(!_active||_selected.isEmpty())return out;
 auto tracks=_selected["tracks"].toObject();for(auto i=tracks.begin();i!=tracks.end();++i)if(_blocks.contains(i.key()))out[_blocks[i.key()]]=native(sample(i.value().toArray(),trackProgress(i.key())));
 return out;
}
QJsonArray InteractionLibrary::markers()const{
 QJsonArray out;if(_selected.isEmpty())return out;
 auto* scene=_window->getGLView()->getScene();GripFrame root;for(auto* n:scene->getNodes())if(n&&n->id()==0){root=nativeFrame(n->worldTrans());break;}
 const auto add=[&](QVector3D p,QString label){out.append(QJsonObject{{"point",vectorJson(p)},{"label",label},{"enabled",summary(_selected,_reviews)["enabled"]}});};
 if(_active&&!_selected["contactFrames"].toArray().isEmpty()){
  const auto part=sample(_selected["contactFrames"].toArray(),_progress);const auto sites=_selected["grabSites"].toArray();
  if(sites.isEmpty())add(root.point(part.point(readVector(_selected["contact"]))),_selected["kind"]=="Press"?"PRESS here":"GRAB here");
  else for(int i=0;i<sites.size();++i){const auto site=sites[i].toObject();const auto frames=site["frames"].toArray();const double at=leafProgress(site["leaf"].toInt(0));const auto handle=frames.isEmpty()?sample(_selected["contactFrames"].toArray(),at):sample(frames,at);add(root.point(handle.point(readVector(site["contact"]))),(_selected["kind"]=="CoveredButton"?QString("GRAB cover lip"):QString("GRAB - side %1").arg(i+1)));}
  if(_selected["kind"]=="CoveredButton"&&_progress>=_selected["coverClearance"].toDouble(1))add(root.point(sample(_selected["buttonFrames"].toArray(),0).point(readVector(_selected["buttonContact"]))),"PRESS exposed button");
 }
 for(auto v:grabMarkers())out.append(v);
 return out;
}
QJsonObject InteractionLibrary::state()const{auto result=summary(_selected,_reviews);result["active"]=_active;result["progress"]=_progress;result["markers"]=markers();result["instructions"]=_selected["instructions"].toString(_selected["kind"]=="Press"?"Press with a fingertip or palm. Native scripts handle the action.":"Grab the marked surface and pull along the source motion.");result["warnings"]=QJsonArray::fromStringList(_warnings);QJsonObject bindings;for(auto i=_blocks.begin();i!=_blocks.end();++i)bindings[i.key()]=i.value();result["bindings"]=bindings;result["overrideCount"]=overrides().size();result["count"]=_entries.size();result["reviewFolder"]=_reviewRoot;result["grab"]=grabState();return result;}
void InteractionLibrary::review(const QString& requestedId,const QString& choice,const QString& notes){auto id=requestedId.isEmpty()?_selected["id"].toString():requestedId;gripRequire(!id.isEmpty(),"Select an interaction first");auto item=entry(id);gripRequire(QStringList{"unreviewed","keep","exclude","adjust"}.contains(choice),"Unknown review choice");auto updated=_reviews;bool desired=choice=="keep"?true:choice=="exclude"?false:summary(item,_reviews)["requestedEnabled"].toBool();updated[id]=QJsonObject{{"choice",choice},{"requestedEnabled",desired},{"notes",notes}};if(choice=="unreviewed")updated.remove(id);const auto path=_reviewRoot+"/reviews.json";QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile f(path);gripRequire(f.open(QIODevice::WriteOnly),"Cannot save review");auto bytes=QJsonDocument(updated).toJson();gripRequire(f.write(bytes)==bytes.size()&&f.commit(),"Review write failed");_reviews=updated;++_entriesRevision;}
}
