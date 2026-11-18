#pragma once
#include <QObject>
#include <QJsonObject>
#include <QJsonArray>
#include <QElapsedTimer>
#include <QTimer>
#include <QVector>
#include <memory>
#include "WorkList.h"
class StudioWindow;
class NifModel;

namespace animationmaker {
class InteractionDocument;
class InteractionLibrary;
class CollisionModel;
class PhysicsTest;
struct Clip {
    int block{-1};QString name;double start{0},stop{0},frequency{1};int cycle{2};
    QJsonArray targets,events;QStringList diagnostics;
};
class AnimationDocument final : public QObject {
    Q_OBJECT
public:
    AnimationDocument(StudioWindow* window,QString root,QString gameData);
    ~AnimationDocument() override;
    InteractionDocument* interaction()const{return _interaction.get();}
    InteractionLibrary* library()const{return _library.get();}
    CollisionModel* collision()const{return _collision.get();}
    PhysicsTest* physics()const{return _physics.get();}
    // Playback or the physics test is running: panels skip per-frame refreshes.
    bool busy()const;
    // Viewport overlays the user toggles; grab points show in every mode.
    bool showGrabPoints()const{return _showGrab;}
    bool showHand()const{return _showHand;}
    // Library entry id bound to a model, empty when the model has none.
    QString libraryIdFor(const QString& model)const;
    bool marked(const QString& model,const QString& interaction)const;
    const WorkList& workList()const{return _workList;}
    void reloadCatalog();
    void selectObject(const QString& key);
    void selectClip(int index);
    void seek(double seconds);
    void play(bool enabled);
    void setSpeed(double speed);
    void setLoop(bool value);
    void fit();
    QJsonObject state()const;
    QJsonObject pose();
    QJsonObject execute(const QJsonObject& request);
    bool saveSession(const QString& path={});
    void openSession(const QString& path);
    QJsonArray catalog()const{return _catalog;}
    const QVector<Clip>& clips()const{return _clips;}
    const Clip* clip()const{return _clip>=0&&_clip<_clips.size()?&_clips[_clip]:nullptr;}
    QString root()const{return _root;}
    QString model()const{return _key;}
    qint64 revision()const{return _revision;}
    bool playing()const{return _playing;}
signals:
    void changed();
    void catalogChanged();
    void error(const QString& message);
private:
    void inspect();
    void render(bool reset=false);
    QJsonObject workListCommand(const QString& method,const QJsonObject& params);
    void tick();
    QString outputPath(const QString& name,const QString& folder)const;
    void write(const QString& path,const QJsonObject& object)const;
    StudioWindow* _window;QString _root,_gameData,_key,_asset,_sessionPath,_hash;
    std::unique_ptr<InteractionDocument> _interaction;
    std::unique_ptr<InteractionLibrary> _library;
    std::unique_ptr<CollisionModel> _collision;
    std::unique_ptr<PhysicsTest> _physics;
    void stopPhysics();
    bool _showGrab{true},_showHand{true};
    WorkList _workList;
    QJsonArray _catalog,_graphs;QJsonObject _object,_counts;
    QVector<Clip> _clips;QStringList _diagnostics;
    int _clip{-1};double _seconds{0},_speed{1};bool _loop{false},_playing{false};
    QTimer _timer;QElapsedTimer _clock;qint64 _revision{0};
};
}
