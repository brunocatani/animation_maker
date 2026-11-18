#pragma once
#include "GripPose.h"
#include "GrabPoints.h"
#include <optional>
#include "data/niftypes.h"
#include <QHash>
#include <array>
#include <functional>
class StudioWindow;
namespace animationmaker {
struct LibraryHand { int hand{}; GripFrame wristInRoot; std::array<QQuaternion,15> fingers; };
// One independently moving door leaf (WorldControl::Leaf): below `start` a
// latched leaf plays its handle phase and opens only from a grab site.
struct LibraryLeaf { double start{}; bool latched{true}; int referenceSite{-1}; };
inline constexpr int kMaxLibraryLeaves=4;
// The selected grab point in world space, for the viewport gizmo.
struct GrabGizmo { int index{-1}; QVector3D contact,outward; QQuaternion wrist; float scale{1}; };
class InteractionLibrary final {
public:
    InteractionLibrary(StudioWindow*,QString root);
    void reload();
    QJsonArray entries()const;
    QJsonObject entry(const QString&)const;
    // Selects an interaction and shows its interaction path (active).
    void select(const QString&);
    // Binds an interaction to the loaded model without driving its parts, so
    // its grab points still show while the vanilla clip plays.
    void bind(const QString&);
    bool hasSelection()const{return !_selected.isEmpty();}
    QString selectedId()const{return _selected["id"].toString();}
    QStringList movingParts()const;
    double duration()const;
    void clear(){_active=false;_selected={};_blocks.clear();_grabs.clear();_grabIndex=-1;_placing=_replacing=false;}
    void setActive(bool value){_active=value;}
    bool active()const{return _active;}
    // Changes whenever the browsable entries change (reload, review, grab points).
    int entriesRevision()const{return _entriesRevision;}
    // Read-only ROCK Interactive Objects checkout the profiles come from.
    static QString modRoot();
    // Puts every leaf on one shared progress (the timeline).
    void seek(double);
    double progress()const{return _progress;}
    // Leaves and per-leaf progress, driven by the physics test.
    int leafCount()const;
    LibraryLeaf leaf(int)const;
    int trackLeaf(const QString& track)const;
    // The animated track at or above a scene block; empty for fixed geometry.
    QString trackAbove(int block)const;
    void setLeafProgress(const std::array<double,kMaxLibraryLeaves>&);
    double leafProgress(int leaf)const;
    // A node's frame in the model root with every track at `progress`, or at
    // its leaf's current progress.
    GripFrame blockAt(int block,double progress)const;
    GripFrame blockNow(int block)const;
    // The model root in the viewport's world space.
    GripFrame rootWorld()const;
    int block(const QString& name)const{return _blocks.value(name,-1);}
    const QJsonObject& selected()const{return _selected;}
    QHash<int,Transform> overrides()const;
    QJsonArray markers()const;
    QJsonObject state()const;
    void review(const QString& id,const QString& choice,const QString& notes);
    // Grab point authoring on the selected interaction's moving parts.
    void setPlacing(bool place,bool replace);
    bool placing()const{return _placing;}
    void placeGrab(QVector3D hitWorld,QVector3D normalWorld,QVector3D rayDirection,int shapeBlock);
    void selectGrab(int index);
    // Edits name, notes, contact, rotation, curls. `transient` skips saving
    // (gizmo and slider drags); commitGrabs() saves afterwards.
    void editGrab(const QJsonObject&);
    void commitGrabs();
    std::optional<GrabGizmo> grabGizmo()const;
    // World-space gizmo edits of the selected point: `surface` slides it to a
    // picked surface point (the hand keeps its angle to the surface),
    // `translate` moves it by a world delta, `rotate` turns the hand about a
    // world axis through the contact. Never saves.
    void gizmoEdit(const QJsonObject&);
    QJsonArray poses()const{return _poses.json();}
    void applyPose(const QString& name);
    void savePose(const QString& name,const QString& description);
    void removePose(const QString& name);
    void removeGrab(int index);
    void setPreviewHand(int hand);
    std::optional<LibraryHand> handPreview()const;
    QJsonObject grabState()const;
private:
    GripFrame partInRoot(const QString& part,double progress)const;
    GripFrame chain(int block,const std::function<double(const QString&)>& progressOf)const;
    double trackProgress(const QString& track)const;
    GripFrame partWorld(const QString& part)const;
    QString movingPartOf(int block)const;
    bool moving(const QString& track)const;
    QJsonObject runtimeRecord(const GrabPoint&)const;
    QJsonArray grabMarkers()const;
    void saveGrabs();
    StudioWindow* _window;QString _root,_reviewRoot;
    QJsonArray _entries;QJsonObject _selected,_reviews;
    QHash<QString,int> _blocks;
    QStringList _warnings;
    double _progress{};bool _active{};int _entriesRevision{0};
    std::array<double,kMaxLibraryLeaves> _leafProgress{};bool _leafDriven{};
    QHash<QString,int> _trackLeaves;
    // After _reviewRoot: the store path is derived from it.
    GrabPointStore _grabStore;GrabPoseLibrary _poses;GripRig _rig;
    QVector<GrabPoint> _grabs;int _grabIndex{-1},_previewHand{0};bool _placing{},_replacing{};
};
}
