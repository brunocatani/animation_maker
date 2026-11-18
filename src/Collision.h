#pragma once
#include "GripPose.h"
#include <QObject>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QVector>
#include <memory>

class StudioWindow;
class NifModel;

namespace animationmaker {
// One convex piece drawn over the model. Points are game units in the hull
// frame; `inNode` places that frame in the node the body follows, so the
// piece moves with the node through any animation.
struct CollisionHull {
    QString node;
    int nodeBlock{-1};
    GripFrame inNode;
    QVector<QVector3D> points;
    QVector<QVector<int>> faces; // Outward polygons over `points`.
};

// FO4 bhkPhysicsSystem payloads are Havok 2014 packfiles. This reads the
// bodies and their convex polytope shapes (directly or as compound shape
// instances) for display; other shape types are reported, not drawn.
struct DecodedBody {
    int layer{-1};
    bool dynamic{false}; // Has motion properties (simulated); vanilla doors do not.
    GripFrame pose;      // Body pose in the physics system (NIF root) frame, game units.
    QVector<CollisionHull> hulls;
    QStringList unsupported;
};
QVector<DecodedBody> decodePhysicsSystem(const QByteArray& payload, QString& error);
QString layerName(int layer);

// A node that gets its own generated collision body.
struct CollisionPart {
    QString node;
    int nodeBlock{-1};
    bool moving{false};
    bool enabled{true};
    int layer{2};
    double mass{20};
    quint32 material{3839073443u};
    QStringList shapes;   // Render shapes assigned to this part.
    QStringList excluded; // Shapes the user removed from the collision source.
    QVector<CollisionHull> hulls;
    QJsonObject report;
};

// Collision for the loaded model: the vanilla bodies, generated replacement
// hulls (Reload Maker's concavity decomposition, run in-process), and the
// export job that writes them into a NIF through nif_mcp and Elric.
//
// Thread model: everything runs on the GUI thread. Decomposition is
// synchronous; the export runs in a child process (QProcess) whose signals
// arrive on the GUI thread.
class CollisionModel final : public QObject {
    Q_OBJECT
public:
    CollisionModel(StudioWindow*, QString root);
    ~CollisionModel() override;
    // Reads the vanilla collision of the freshly loaded model and proposes one
    // part per collision node: the root, every moving part and every node that
    // already carries a vanilla body.
    void sourceChanged(const QString& model, const QString& asset, int sourceBlocks, const QStringList& movingNodes);
    QJsonObject state() const;
    QJsonObject execute(const QString& method, const QJsonObject& params);
    // World-space hulls to draw for the current view mode.
    struct Drawn { QVector<QVector3D> points; QVector<QVector<int>> faces; bool generated{}; };
    QVector<Drawn> drawList() const;
    // Hulls the physics test pushes against, points in their node's frame:
    // the collision the view shows (game, generated or exported); the game's
    // own when the view is off. Generated wins over game in the both view.
    struct ContactHull { int nodeBlock{-1}; QVector<QVector3D> points; QVector<QVector<int>> faces; };
    QVector<ContactHull> contactHulls() const;
    QString view() const { return _view; }
    bool exporting() const { return _process != nullptr; }
signals:
    void changed();
private:
    void generate();
    void startExport(const QString& output);
    void exportFinished(int code);
    GripFrame nodeWorld(int block) const;
    GripFrame restInRoot(int block) const;
    StudioWindow* _window;
    QString _root, _model, _asset, _view{"vanilla"};
    int _sourceBlocks{0};
    QVector<DecodedBody> _vanilla;
    QJsonArray _vanillaBodies;
    QStringList _vanillaNotes;
    QVector<CollisionPart> _parts;
    QJsonObject _settings{{"maxPieces", 8}, {"concavity", .5}, {"hullTolerance", .5}};
    QProcess* _process{};
    QString _exportOutput, _exportLog, _exportStatus;
    QJsonObject _exportResult;
    QVector<DecodedBody> _exported;
};
}
