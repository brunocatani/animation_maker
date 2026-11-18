#include "AnimationDocument.h"
#include "InteractionDocument.h"
#include "InteractionLibrary.h"
#include "Collision.h"
#include "PhysicsTest.h"
#include "StudioWindow.h"
#include "glview.h"
#include "gl/glshape.h"
#include "gl/glcontroller.h"
#include "gl/controllers.h"
#include "model/nifmodel.h"
#include "gamemanager.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSettings>
#include <QCryptographicHash>
#include <QSet>
#include <QCoreApplication>
#include <QMouseEvent>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace animationmaker {
namespace {
void require(bool ok,const QString& message){if(!ok)throw std::runtime_error(message.toStdString());}
QJsonObject read(const QString& path){QFile f(path);require(f.open(QIODevice::ReadOnly),"Cannot read "+path);require(f.size()<128*1024*1024,"JSON file too large");QJsonParseError error;auto doc=QJsonDocument::fromJson(f.readAll(),&error);require(error.error==QJsonParseError::NoError&&doc.isObject(),"Invalid JSON: "+path);return doc.object();}
QString key(QString value){return value.replace('\\','/').toLower();}
QJsonObject transform(const Transform& t){QJsonArray r;for(int i=0;i<3;++i)for(int j=0;j<3;++j)r.append(t.rotation(i,j));return {{"translation",QJsonArray{t.translation[0],t.translation[1],t.translation[2]}},{"rotation",r},{"scale",t.scale}};}
QString nodePath(Node* node){QStringList names;for(int i=0;node&&i<256;++i,node=node->parentNode())names.prepend(node->getName());return names.join('/');}
}
AnimationDocument::AnimationDocument(StudioWindow* window,QString root,QString gameData):QObject(window),_window(window),_root(std::move(root)),_gameData(std::move(gameData)),_workList(QDir(_root).filePath(qEnvironmentVariable("ANIMATION_MAKER_VALIDATION")=="1"?"local/validation-work-list.json":"workspace/work-list.json")) {
    Game::GameManager::close_resources();
    Game::GameManager::update_folders(Game::FALLOUT_4,{QDir(_root).filePath("local/assets"),_gameData});
    Game::GameManager::update_status(Game::FALLOUT_4,true);Game::GameManager::update_other_games_fallback(false);
    _timer.setInterval(16);_timer.setTimerType(Qt::PreciseTimer);connect(&_timer,&QTimer::timeout,this,&AnimationDocument::tick);
    _interaction=std::make_unique<InteractionDocument>(_window,_root);
    _library=std::make_unique<InteractionLibrary>(_window,_root);
    _collision=std::make_unique<CollisionModel>(_window,_root);
    _physics=std::make_unique<PhysicsTest>(_library.get(),_collision.get());
    connect(_collision.get(),&CollisionModel::changed,this,[this]{++_revision;emit changed();});
    try{_workList.load();}catch(const std::exception& e){_diagnostics.append(QString("Work list not loaded: ")+e.what());}
}
AnimationDocument::~AnimationDocument()=default;
bool AnimationDocument::busy()const{return _playing||_physics->active();}
void AnimationDocument::stopPhysics(){if(!_physics->active())return;_physics->stop();if(!_playing)_timer.stop();}
QString AnimationDocument::libraryIdFor(const QString& model)const{for(const auto& v:_library->entries()){const auto e=v.toObject();if(key(e["model"].toString())==key(model))return e["id"].toString();}return {};}
bool AnimationDocument::marked(const QString& model,const QString& interaction)const{for(const auto& v:_workList.items()){const auto item=v.toObject();if(key(item["model"].toString())==key(model)&&item["interaction"].toString()==interaction)return true;}return false;}
void AnimationDocument::reloadCatalog(){
    const auto value=read(QDir(_root).filePath("local/catalog.json"));
    require(value["format"]=="animation-maker-catalog"&&value["version"].toInt()==1&&value["models"].isArray(),"Unsupported catalog");
    _catalog=value["models"].toArray();_counts=value["counts"].toObject();++_revision;emit catalogChanged();emit changed();
}
void AnimationDocument::selectObject(const QString& wanted){
    stopPhysics();
    QJsonObject object;for(const auto& v:_catalog)if(key(v.toObject()["model"].toString())==key(wanted)){object=v.toObject();break;}
    require(!object.isEmpty(),"Object is not in the catalog");
    const auto relative=object["asset"].toString();const auto asset=QDir(_root).absoluteFilePath(relative);
    require(relative.startsWith("local/assets/")&&QDir::cleanPath(asset).startsWith(QDir(_root).absolutePath()+"/",Qt::CaseInsensitive)&&QFileInfo::exists(asset),"Model is not prepared: "+wanted);
    // Parse the candidate before changing the displayed document.
    auto* candidate=new NifModel(_window);
    if(!candidate->loadFromFile(asset)){delete candidate;throw std::runtime_error("Native model load failed");}
    play(false);_library->clear();_window->getGLView()->animationSetOverrides({});_window->replaceModel(candidate);_object=object;_key=object["model"].toString();_asset=asset;
    QFile file(asset);require(file.open(QIODevice::ReadOnly),"Cannot hash model");_hash=QString::fromLatin1(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256).toHex());
    _interaction->sourceChanged(_key,_hash,candidate->getBlockCount());
    _clip=-1;_clips.clear();_graphs={};_diagnostics.clear();_seconds=0;
    _window->getGLView()->animationEvaluate({},0,true);inspect();
    // A model with an interactive-object entry keeps its grab points visible
    // in every mode.
    if(const auto id=libraryIdFor(_key);!id.isEmpty()){try{_library->bind(id);}catch(const std::exception& e){_diagnostics.append(QString("Interaction not bound: ")+e.what());}}
    _collision->sourceChanged(_key,_asset,candidate->getBlockCount(),_library->hasSelection()?_library->movingParts():QStringList{});
    if(!_clips.isEmpty())selectClip(0);else render(true);
    fit();++_revision;emit changed();
}
void AnimationDocument::inspect(){
    auto* model=_window->model();QSet<int> managed;QSet<QString> names;
    for(int b=0;b<model->getBlockCount();++b){const auto block=model->getBlockIndex(b);
        if(model->isNiBlock(block,"NiControllerManager"))for(int seq:model->getLinkArray(block,"Controller Sequences"))managed.insert(seq);
        if(model->isNiBlock(block,"BSBehaviorGraphExtraData"))_graphs.append(model->get<QString>(block,"Behaviour Graph File"));
    }
    for(int b=0;b<model->getBlockCount();++b){const auto block=model->getBlockIndex(b);const auto type=model->itemName(block);
        if(type=="NiControllerSequence"){
            Clip clip;clip.block=b;clip.name=model->get<QString>(block,"Name");clip.start=model->get<float>(block,"Start Time");clip.stop=model->get<float>(block,"Stop Time");clip.frequency=model->get<float>(block,"Frequency");clip.cycle=model->get<int>(block,"Cycle Type");
            if(!managed.contains(b))clip.diagnostics.append("Sequence is not linked to a controller manager.");
            if(names.contains(clip.name))clip.diagnostics.append("Duplicate sequence name: native managers may select more than one sequence.");
            names.insert(clip.name);
            if(!std::isfinite(clip.start)||!std::isfinite(clip.stop)||clip.stop<clip.start||std::abs(clip.start)>86400||std::abs(clip.stop)>86400){clip.diagnostics.append("Invalid or unbounded authored time range.");clip.start=clip.stop=0;}
            if(!std::isfinite(clip.frequency)||std::abs(clip.frequency-1)>1e-6)clip.diagnostics.append("Source frequency differs from 1; timeline shows controller input seconds.");
            auto controls=model->getIndex(block,"Controlled Blocks");
            for(int i=0;i<model->rowCount(controls);++i){auto c=model->getIndex(controls,i);int interp=model->getLink(c,"Interpolator"),controller=model->getLink(c,"Controller");
                QString target=model->get<QString>(c,"Node Name"),controllerType=model->get<QString>(c,"Controller Type"),property=model->get<QString>(c,"Property Type");
                if(controllerType.isEmpty())controllerType=model->itemName(model->getBlockIndex(controller));
                QString warning;QVector<Node*> matches;for(auto* n:_window->getGLView()->getScene()->getNodes())if(n->getName()==target)matches.append(n);
                if(matches.size()!=1)warning=matches.isEmpty()?"Target is absent from the rendered hierarchy":"Target name is ambiguous";
                else if(controllerType!="NiTransformController") {
                    auto* resolved=property.isEmpty()?matches[0]->IControllable::findController(model->getBlockIndex(controller)):matches[0]->findController(property,model->getBlockIndex(controller));
                    if(!resolved)warning="Controller is not implemented by this renderer";
                }
                const QString interpolation=model->itemName(model->getBlockIndex(interp));
                if(controllerType=="NiTransformController"&&interpolation!="NiTransformInterpolator"&&interpolation!="NiBSplineCompTransformInterpolator")warning="Transform interpolator is not implemented by this renderer";
                if(!warning.isEmpty())clip.diagnostics.append(target+" / "+controllerType+": "+warning);
                clip.targets.append(QJsonObject{{"node",target},{"controller",controllerType},{"controllerBlock",controller},{"interpolator",interpolation},{"interpolatorBlock",interp},{"property",property},{"diagnostic",warning}});
            }
            const auto text=model->getBlockIndex(model->getLink(block,"Text Keys"));const auto events=model->getIndex(text,"Text Keys");
            for(int i=0;i<model->rowCount(events);++i){auto e=model->getIndex(events,i);clip.events.append(QJsonObject{{"seconds",model->get<float>(e,"Time")},{"text",model->get<QString>(e,"Value")}});}
            _clips.append(clip);
        }
        if(type.startsWith("NiPSys")||type=="NiParticleSystem")if(!_diagnostics.contains("Particle emission is not replayed by the offline renderer."))_diagnostics.append("Particle emission is not replayed by the offline renderer.");
    }
    if(!_graphs.isEmpty())_diagnostics.append("External behavior graph is recorded as source metadata; graph transitions and gameplay events do not execute offline.");
    if(_clips.isEmpty()){
        double lo=0,hi=0;bool found=false;
        for(int b=0;b<model->getBlockCount();++b){auto block=model->getBlockIndex(b);if(!model->blockInherits(block,"NiTimeController"))continue;
            auto a=model->get<float>(block,"Start Time"),z=model->get<float>(block,"Stop Time");
            if(std::isfinite(a)&&std::isfinite(z)&&z>=a&&std::abs(a)<86400&&std::abs(z)<86400){lo=found?std::min(lo,double(a)):a;hi=std::max(hi,double(z));found=true;}
        }
        if(found){Clip ambient;ambient.name="Ambient controllers";ambient.start=lo;ambient.stop=hi;_clips.append(ambient);}
        else _diagnostics.append("No embedded playback sequence or bounded controller was found. This model may be static or a separate scene component.");
    }
}
void AnimationDocument::selectClip(int index){require(index>=0&&index<_clips.size(),"Choose a listed animation");stopPhysics();_library->setActive(false);play(false);_interaction->execute("interaction_mode",{{"active",false}});_clip=index;_seconds=_clips[index].start;render(true);++_revision;emit changed();}
void AnimationDocument::seek(double seconds){require(!_library->active(),"Switch to Animation reference before seeking source time");require(!_interaction->active(),"Switch to Animation reference before seeking source time");const auto* c=clip();require(c&&std::isfinite(seconds)&&seconds>=c->start-1e-6&&seconds<=c->stop+1e-6,"Time is outside the selected animation");_seconds=std::clamp(seconds,c->start,c->stop);render();++_revision;emit changed();}
void AnimationDocument::render(bool reset){const auto* c=clip();
    QHash<int,Transform> overrides;
    if(_library->active()){
        overrides=_library->overrides();
        // The selected grab point shows the native hand at its pose. A missing
        // hand mesh or part only removes the preview, not the library view.
        std::optional<LibraryHand> hand;if(_showHand)try{hand=_library->handPreview();}catch(const std::exception& e){emit error(QString::fromUtf8(e.what()));}
        const bool before=_interaction->handReady();
        try{if(hand)_interaction->showLibraryHand(hand->hand,hand->wristInRoot,hand->fingers);else _interaction->hideLibraryHand();}catch(const std::exception& e){_interaction->hideLibraryHand();emit error(QString::fromUtf8(e.what()));}
        if(!before&&_interaction->handReady())reset=true;
        const auto hands=_interaction->overrides();for(auto i=hands.cbegin();i!=hands.cend();++i)overrides.insert(i.key(),i.value());
    }else{_interaction->hideLibraryHand();overrides=_interaction->overrides();}
    _window->getGLView()->animationSetOverrides(overrides);_window->getGLView()->animationEvaluate(c&&c->block>=0?c->name:QString(),float(_seconds),reset);}
void AnimationDocument::play(bool enabled){
    if(enabled){require(!_interaction->active(),"Leave the lever test to play the motion");require(!_physics->active(),"Stop the physics test to play the motion");if(!_library->active())require(clip()&&clip()->stop>clip()->start,"This is a static state with no playback duration");}
    _playing=enabled;
    if(enabled){if(_library->active()){if(_library->progress()>=1)_library->seek(0);}else if(_seconds>=clip()->stop)_seconds=clip()->start;_clock.restart();_timer.start();}else _timer.stop();
    ++_revision;emit changed();}
void AnimationDocument::setSpeed(double value){require(std::isfinite(value)&&value>=.05&&value<=4,"Speed must be 0.05–4x");_speed=value;_clock.restart();++_revision;emit changed();}
void AnimationDocument::setLoop(bool value){_loop=value;++_revision;emit changed();}
void AnimationDocument::tick(){
    if(_physics->active()){
        // The physics test owns the leaves; render only while something moves.
        if(_physics->step(_clock.restart()/1000.)){render();++_revision;emit changed();}
        return;
    }
    if(_playing&&_library->active()){
        // The interaction path plays at the vanilla clip's speed.
        double next=_library->progress()+_clock.restart()/1000.*_speed/_library->duration();
        if(next>=1){if(_loop)next=std::fmod(next,1.);else{next=1;_playing=false;_timer.stop();}}
        _library->seek(next);render();++_revision;emit changed();return;
    }
    if(!_playing||!clip())return;double next=_seconds+_clock.restart()/1000.*_speed;if(next>=clip()->stop){if(_loop)next=clip()->start+std::fmod(next-clip()->start,clip()->stop-clip()->start);else{next=clip()->stop;_playing=false;_timer.stop();}}seek(next);}
void AnimationDocument::fit(){QVector<int> blocks;for(auto* shape:_window->getGLView()->getScene()->shapes)if(shape&&shape->id()<_interaction->sourceBlocks())blocks.append(shape->id());auto points=_window->getGLView()->studioGeometryBounds(blocks);if(!points.isEmpty())_window->getGLView()->studioFitBounds(points);}
QJsonObject AnimationDocument::state()const{
    QJsonArray clips;for(const auto& c:_clips)clips.append(QJsonObject{{"block",c.block},{"name",c.name},{"start",c.start},{"stop",c.stop},{"frequency",c.frequency},{"cycle",c.cycle},{"targets",c.targets},{"events",c.events},{"diagnostics",QJsonArray::fromStringList(c.diagnostics)}});
    return {{"revision",double(_revision)},{"model",_key},{"asset",_asset},{"sha256",_hash},{"records",_object["records"]},{"catalogCounts",_counts},{"catalogModels",_catalog.size()},
        {"clips",clips},{"clip",_clip},{"seconds",_seconds},{"playing",_playing},{"speed",_speed},{"loop",_loop},{"graphs",_graphs},{"diagnostics",QJsonArray::fromStringList(_diagnostics)},
        {"session",_sessionPath},{"camera",_window->getGLView()->studioCameraState()},{"interaction",_interaction->state()},{"library",_library->state()},{"workList",_workList.items()},{"workListFile",_workList.path()},{"collision",_collision->state()},
        {"viewOptions",QJsonObject{{"grabPoints",_showGrab},{"hand",_showHand}}},{"libraryDuration",_library->hasSelection()?_library->duration():0.},{"physics",_physics->state()}};
}
QJsonObject AnimationDocument::pose(){
    render();QJsonArray nodes,materials;
    for(auto* node:_window->getGLView()->getScene()->getNodes())if(node){
        nodes.append(QJsonObject{{"block",node->id()},{"name",node->getName()},{"path",nodePath(node)},{"visible",node->isVisible()},{"local",transform(node->localTrans())},{"world",transform(node->worldTrans())}});
        // Both subclasses share the native ShaderLighting property enum.
        // Resolve their common base first, then check the actual subtype.
        auto* shader=node->findProperty<BSShaderLightingProperty>();
        if(auto* p=dynamic_cast<BSLightingShaderProperty*>(shader))materials.append(QJsonObject{{"node",node->id()},{"kind","lighting"},{"emission",QJsonArray{p->emissiveColor[0],p->emissiveColor[1],p->emissiveColor[2]}},{"multiplier",p->emissiveMult},{"alpha",p->alpha}});
        if(auto* p=dynamic_cast<BSEffectShaderProperty*>(shader))materials.append(QJsonObject{{"node",node->id()},{"kind","effect"},{"emission",QJsonArray{p->emissiveColor[0],p->emissiveColor[1],p->emissiveColor[2]}},{"multiplier",p->emissiveMult},{"alpha",p->getAlpha()}});
    }
    return {{"model",_key},{"clip",_clip},{"seconds",_seconds},{"nodes",nodes},{"materials",materials}};
}
QJsonObject AnimationDocument::workListCommand(const QString& method,const QJsonObject& p){
    if(method=="worklist_add"){
        auto model=p["model"].toString(_key);require(!model.isEmpty(),"Open an object first");
        QJsonObject row;for(const auto& v:_catalog)if(key(v.toObject()["model"].toString())==key(model)){row=v.toObject();break;}
        require(!row.isEmpty(),"Object is not in the catalog");model=row["model"].toString();
        QString interaction=p["interaction"].toString();
        const auto library=_library->state();
        if(!p.contains("interaction")&&_library->active()&&library["model"].toString()==model)interaction=library["id"].toString();
        if(!interaction.isEmpty())require(key(_library->entry(interaction)["model"].toString())==key(model),"Interaction belongs to another object");
        const auto title=QFileInfo(row["asset"].toString().isEmpty()?model:row["asset"].toString()).completeBaseName();
        const int index=_workList.add(model,interaction,title,p["note"].toString());
        return {{"index",index},{"items",_workList.items()},{"path",_workList.path()}};
    }
    if(method=="worklist_toggle"){
        const auto model=p["model"].toString(),interaction=p["interaction"].toString();
        const auto items=_workList.items();int found=-1;
        for(int i=0;i<items.size();++i){const auto item=items[i].toObject();if(key(item["model"].toString())==key(model)&&item["interaction"].toString()==interaction){found=i;break;}}
        if(p["marked"].toBool()&&found<0)return workListCommand("worklist_add",QJsonObject{{"model",model},{"interaction",interaction},{"note",p["note"].toString()}});
        if(!p["marked"].toBool()&&found>=0)_workList.remove(found);
    }
    else if(method=="worklist_remove")_workList.remove(p["index"].toInt(-1));
    else if(method=="worklist_note")_workList.setNote(p["index"].toInt(-1),p["note"].toString());
    else if(method=="worklist_clear")_workList.clear();
    else if(method=="worklist_open"){
        const int index=p["index"].toInt(-1);require(index>=0&&index<_workList.items().size(),"Choose a work list entry");
        const auto item=_workList.items()[index].toObject();
        if(!item["interaction"].toString().isEmpty())return execute({{"method","library_select"},{"params",QJsonObject{{"id",item["interaction"]}}}});
        selectObject(item["model"].toString());
    }
    else require(method=="worklist","Unknown work list command: "+method);
    return {{"items",_workList.items()},{"path",_workList.path()}};
}
QString AnimationDocument::outputPath(const QString& name,const QString& folder)const{auto path=QDir::cleanPath(name.isEmpty()?QDir(_root).filePath(folder):QFileInfo(name).isAbsolute()?name:QDir(_root).filePath(name));require(path.startsWith(QDir(_root).absolutePath()+"/",Qt::CaseInsensitive),"Save outputs inside Animation Maker");return path;}
void AnimationDocument::write(const QString& path,const QJsonObject& object)const{QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile file(path);const auto data=QJsonDocument(object).toJson();require(file.open(QIODevice::WriteOnly)&&file.write(data)==data.size()&&file.commit(),"Cannot save "+path);}
bool AnimationDocument::saveSession(const QString& requested){if(_key.isEmpty())return true;const auto path=outputPath(requested.isEmpty()?_sessionPath:requested,"workspace/current.session.json");auto data=state();data["format"]="animation-maker-session";data["version"]=1;data["interactionSession"]=_interaction->session();data.remove("clips");write(path,data);_sessionPath=path;QSettings().setValue("lastSession",path);++_revision;emit changed();return true;}
void AnimationDocument::openSession(const QString& path){
    const auto destination=outputPath(path,"workspace/current.session.json");const auto data=read(path);
    require(data["format"]=="animation-maker-session"&&data["version"].toInt()==1,"Unsupported session");
    const auto model=data["model"].toString();require(!model.isEmpty(),"Session has no object");
    QJsonObject row;for(const auto& v:_catalog)if(v.toObject()["model"]==model){row=v.toObject();break;}
    require(!row.isEmpty()&&!row["asset"].toString().isEmpty(),"Saved object is unavailable in the catalog");
    QFile source(QDir(_root).filePath(row["asset"].toString()));require(source.open(QIODevice::ReadOnly),"Saved model is unavailable");
    const auto prior=state();const auto priorInteraction=_interaction->session();
    try{
        selectObject(model);const int index=data["clip"].toInt(-1);if(index>=0){selectClip(index);require(data["seconds"].isDouble(),"Saved time is missing");seek(data["seconds"].toDouble());}
        setSpeed(data["speed"].toDouble(1));setLoop(data["loop"].toBool());require(_window->getGLView()->studioRestoreCamera(data["camera"].toObject()),"Invalid saved camera");
        _interaction->restoreSession(data["interactionSession"].toObject());
        if(data["workList"].isArray())_workList.replace(data["workList"].toArray());
        const auto savedLibrary=data["library"].toObject();if(savedLibrary["active"].toBool()&&!savedLibrary["id"].toString().isEmpty()){
            require(_library->entry(savedLibrary["id"].toString())["model"]==model,"Library session belongs to another object");_library->select(savedLibrary["id"].toString());_library->seek(savedLibrary["progress"].toDouble());
        }
        render(true);
    }catch(...){
        if(!prior["model"].toString().isEmpty()){
            selectObject(prior["model"].toString());if(prior["clip"].toInt()>=0){selectClip(prior["clip"].toInt());seek(prior["seconds"].toDouble());}
            setSpeed(prior["speed"].toDouble());setLoop(prior["loop"].toBool());_window->getGLView()->studioRestoreCamera(prior["camera"].toObject());if(prior["playing"].toBool())play(true);
            _interaction->restoreSession(priorInteraction);
            const auto oldLibrary=prior["library"].toObject();if(oldLibrary["active"].toBool()&&!oldLibrary["id"].toString().isEmpty()){_library->select(oldLibrary["id"].toString());_library->seek(oldLibrary["progress"].toDouble());}
            render(true);
        }
        throw;
    }
    _sessionPath=destination;QSettings().setValue("lastSession",_sessionPath);++_revision;emit changed();
}
QJsonObject AnimationDocument::execute(const QJsonObject& request){
    const auto method=request["method"].toString();const auto p=request["params"].toObject();
    if(method=="state")return state();
    if(method=="pose")return pose();
    if(method=="library_catalog")return {{"items",_library->entries()}};
    if(method.startsWith("library_")&&request.contains("expectedRevision"))require(request["expectedRevision"].toDouble()==double(_revision),"Document changed; read the current revision");
    if(method=="library_reload"){_library->reload();++_revision;emit changed();return {{"items",_library->entries()}};}
    if(method=="library_select"){
        const auto id=p["id"].toString();const auto item=_library->entry(id);selectObject(item["model"].toString());
        for(int i=0;i<_clips.size();++i)if(_clips[i].name.compare(item["clip"].toString("Open"),Qt::CaseInsensitive)==0){selectClip(i);break;}
        _library->select(id);_collision->sourceChanged(_key,_asset,_interaction->sourceBlocks(),_library->movingParts());render(true);fit();++_revision;emit changed();return state();
    }
    if(method=="library_mode"){require(!p["active"].toBool()||_library->hasSelection(),"This model has no interaction in the mod");if(!p["active"].toBool())stopPhysics();play(false);_interaction->execute("interaction_mode",{{"active",false}});_library->setActive(p["active"].toBool());render(true);++_revision;emit changed();return state();}
    if(method=="view_options"){if(p.contains("grabPoints"))_showGrab=p["grabPoints"].toBool();if(p.contains("hand"))_showHand=p["hand"].toBool();render(true);++_revision;emit changed();return state();}
    if(method.startsWith("collision")){auto r=_collision->execute(method,p);return r;}
    if(method=="library_seek"){play(false);if(_physics->active())_physics->reset(p["progress"].toDouble());else _library->seek(p["progress"].toDouble());render(true);++_revision;emit changed();return state();}
    if(method.startsWith("physics")){
        if(method=="physics"){
            if(p["active"].toBool()){
                require(_library->hasSelection(),"Choose an interactive object first");play(false);_interaction->execute("interaction_mode",{{"active",false}});
                _library->setActive(true);_physics->start();_clock.restart();_timer.start();
            }else stopPhysics();
        }else if(method=="physics_state")return _physics->state();
        else{
            require(_physics->active(),"Start the physics test first");
            if(method=="physics_tool")_physics->setTool(p["tool"].toString()=="push"?PhysicsTest::Tool::Push:PhysicsTest::Tool::Grab);
            else if(method=="physics_reset")_physics->reset(p["progress"].toDouble(0));
            else if(method=="physics_begin"){require(p["block"].isDouble(),"Supply the picked block");_physics->begin(readVector(p["point"]),readVector(p["normal"]),p["block"].toInt());}
            // Pointer moves are frequent: the next tick renders them.
            else if(method=="physics_move"){_physics->move(readVector(p["point"]));return {{"ok",true}};}
            else if(method=="physics_end")_physics->end();
            else require(false,"Unknown physics command: "+method);
        }
        render(true);++_revision;emit changed();return state();
    }
    if(method=="library_pose_apply"||method=="library_pose_save"||method=="library_pose_remove"){
        if(method=="library_pose_apply")_library->applyPose(p["name"].toString());
        else if(method=="library_pose_save")_library->savePose(p["name"].toString(),p["description"].toString());
        else _library->removePose(p["name"].toString());
        render(true);++_revision;emit changed();return state();
    }
    if(method.startsWith("library_grab_")){
        if(method=="library_grab_mode")_library->setPlacing(p["enabled"].toBool(),p["replace"].toBool());
        else if(method=="library_grab_place"){require(p["block"].isDouble(),"Supply the picked block");_library->placeGrab(readVector(p["point"]),readVector(p["normal"]),readVector(p["direction"]),p["block"].toInt());}
        else if(method=="library_grab_select")_library->selectGrab(p["index"].toInt(-1));
        else if(method=="library_grab_edit")_library->editGrab(p);
        else if(method=="library_grab_gizmo")_library->gizmoEdit(p);
        else if(method=="library_grab_commit")_library->commitGrabs();
        else if(method=="library_grab_remove")_library->removeGrab(p["index"].toInt(-1));
        else if(method=="library_grab_hand")_library->setPreviewHand(p["hand"].toString()=="left"?1:0);
        else require(false,"Unknown grab point command: "+method);
        render(true);++_revision;emit changed();return state();
    }
    if(method.startsWith("worklist")){auto r=workListCommand(method,p);++_revision;emit changed();return r;}
    if(method=="library_review"){_library->review(p["id"].toString(),p["choice"].toString(),p["notes"].toString());++_revision;emit changed();return {{"items",_library->entries()},{"library",_library->state()}};}

    if(method=="interaction_mode"&&p["active"].toBool()){stopPhysics();_library->setActive(false);}
    if(method=="pose_preview"){require(qEnvironmentVariable("ANIMATION_MAKER_VALIDATION")=="1","Authored profile preview requires the separate validation instance");play(false);_interaction->preview(p);render(true);++_revision;emit changed();return state();}
    if(method=="grip_library")return _interaction->execute(method,p);
    if(method=="diagnostics")return _window->getGLView()->studioDiagnostics();
    // The whole window's widgets (the 3D view is captured by render).
    if(method=="capture_window"){const auto path=outputPath(p["path"].toString(),"evidence/window-"+QString::number(_revision)+".png");QDir().mkpath(QFileInfo(path).absolutePath());const auto img=_window->grab().toImage();require(!img.isNull()&&img.save(path),"Cannot capture the window");return {{"path",path},{"width",img.width()},{"height",img.height()}};}
    if(method=="project_point"){QPointF screen;auto* view=_window->getGLView();require(screenPoint(view->animationWorldToClip(),QSizeF(view->width(),view->height()),readVector(p["point"]),screen),"Point is outside the camera");const auto clip=view->animationWorldToClip()*QVector4D(readVector(p["point"]),1);return {{"x",screen.x()},{"y",screen.y()},{"depth",clip.z()/clip.w()},{"width",view->width()},{"height",view->height()}};}
    if(method=="catalog"){QJsonArray rows;const auto search=p["search"].toString();int offset=std::max(0,p["offset"].toInt()),limit=std::clamp(p["limit"].toInt(100),1,1000),matched=0;for(const auto& row:_catalog){auto object=row.toObject();if(!search.isEmpty()&&!QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)).contains(search,Qt::CaseInsensitive))continue;if(matched++>=offset&&rows.size()<limit)rows.append(row);}return {{"total",matched},{"rows",rows},{"counts",_counts}};}
    if(request.contains("expectedRevision"))require(request["expectedRevision"].toDouble()==double(_revision),"Document changed; read the current revision");
    if(method=="validation_pointer"){
        require(qEnvironmentVariable("ANIMATION_MAKER_VALIDATION")=="1","Pointer injection is only available in the hidden validation instance");
        const auto action=p["action"].toString();require(action=="press"||action=="move"||action=="release","Unknown pointer action");
        QPointF point(p["x"].toDouble(),p["y"].toDouble());QMouseEvent event(action=="press"?QEvent::MouseButtonPress:action=="release"?QEvent::MouseButtonRelease:QEvent::MouseMove,point,point,action=="move"?Qt::NoButton:Qt::LeftButton,action=="release"?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(_window->getGLView(),&event);return state();
    }
    if(method.startsWith("interaction_")||method.startsWith("grip_")||method.startsWith("grab_")){
        if(method=="interaction_mode"){_playing=false;_timer.stop();}
        auto response=_interaction->execute(method,p);render(method=="interaction_mode"||method=="grip_load");++_revision;emit changed();return response.isEmpty()?state():response;
    }
    if(method=="select_object")selectObject(p["model"].toString());
    else if(method=="select_clip")selectClip(p["index"].toInt(-1));
    else if(method=="seek"){play(false);require(p["seconds"].isDouble(),"Supply seconds");seek(p["seconds"].toDouble());}
    else if(method=="playback"){if(p.contains("speed"))setSpeed(p["speed"].toDouble());if(p.contains("loop"))setLoop(p["loop"].toBool());if(p.contains("playing"))play(p["playing"].toBool());}
    else if(method=="reload_catalog")reloadCatalog();
    else if(method=="save_session")saveSession(p["path"].toString());
    else if(method=="open_session")openSession(p["path"].toString());
    else if(method=="focus"){_window->showNormal();_window->raise();_window->activateWindow();}
    else if(method=="view"||method=="render"){
        auto* view=_window->getGLView();const auto camera=view->studioCameraState();const auto orientation=p["view"].toString("current");
        if(p.contains("camera"))require(view->studioRestoreCamera(p["camera"].toObject()),"Invalid camera");
        if(orientation=="front")view->setOrientation(GLView::ViewFront,false);else if(orientation=="side")view->setOrientation(GLView::ViewRight,false);else if(orientation=="top")view->setOrientation(GLView::ViewTop,false);else if(orientation=="iso")view->setRotation(-65,0,135);else require(orientation=="current","Unknown view");
        if(p["fit"].toBool())fit();
        if(p.contains("zoom")){auto z=p["zoom"].toDouble();require(std::isfinite(z)&&z>=.05&&z<=20,"Invalid zoom");view->setZoom(z);}
        if(method=="render"){const auto path=outputPath(p["path"].toString(),"evidence/frame-"+QString::number(_revision)+".png");QDir().mkpath(QFileInfo(path).absolutePath());const auto img=view->studioCaptureFrame();require(!img.isNull()&&img.save(path),"Cannot capture viewport");if(p["preserveCamera"].toBool())view->studioRestoreCamera(camera);return {{"path",path},{"seconds",_seconds},{"width",img.width()},{"height",img.height()}};}
    }else if(method=="export"){
        require(!_key.isEmpty(),"Load an object first");auto data=state();data["format"]="animation-maker-inspection";data["version"]=1;data["pose"]=pose();data["gameplayExecuted"]=false;const auto path=outputPath(p["path"].toString(),"exports/"+QFileInfo(_asset).completeBaseName()+".json");write(path,data);return {{"path",path},{"deployed",false}};
    }else require(false,"Unknown command: "+method);
    ++_revision;emit changed();return state();
}
}
