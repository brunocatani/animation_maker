#pragma once
#include "GripPose.h"
#include <QHash>
#include <QVector>
#include <array>

namespace animationmaker {
// One user-placed grab location on a moving part of a library interaction.
// Everything is stored in the part's own frame, so the point and hand follow
// the part through the whole open/close motion.
struct GrabPoint {
    QString name, part, notes;
    QString pose;               // Library pose it started from (informational).
    QVector3D contact{};        // Palm reference lands here.
    QVector3D outward{0, 1, 0}; // Away from the surface, toward the back of the hand.
    QVector3D up{0, 0, 1};      // World up at placement, in the part frame.
    QQuaternion rotation;       // Wrist in the part frame (FRIK axes).
    std::array<float, 5> curls{.2f, .2f, .2f, .2f, .2f}; // Thumb..pinky: 0 closed, 1 open, 2 stretched.
};
// FRIK hand axes: X wrist to knuckles, -Y is the palm, Z spans the fingers.
// The surface basis the door pipeline uses (fit_door_grips.py): approach 20
// reaches palm down toward the surface; -90 lays the palm flat on it; twist
// turns the grip around the surface normal; roll turns the wrist about the
// forearm.
QQuaternion surfaceRotation(QVector3D outward, QVector3D up, float approach, float twist, float roll);
QJsonObject grabPointJson(const GrabPoint&);
GrabPoint readGrabPoint(const QJsonObject&);

// The surface basis a pose is relative to: surfaceRotation at approach,
// twist and roll 0 (knuckles into the surface, palm toward `up`).
QQuaternion surfaceBasis(QVector3D outward, QVector3D up);
// A ready grip: the wrist relative to the surface basis and finger curls, so
// one pose fits any surface direction. The file stores either `rotation`
// (relative quaternion, saved from the editor) or the readable angles
// `approach`, `twist`, `roll` used by the default poses.
struct GrabPose {
    QString name, description;
    QQuaternion relative;
    std::array<float, 5> curls{.2f, .2f, .2f, .2f, .2f};
    bool builtIn{true}; // Shipped default; saved user poses are false.
};
// data/grab-poses.json: the pose library (defaults plus poses the user saves).
class GrabPoseLibrary final {
public:
    explicit GrabPoseLibrary(QString path);
    void load();
    const QVector<GrabPose>& poses() const { return _poses; }
    const GrabPose* find(const QString& name) const;
    void save(const GrabPose&); // Adds or replaces a user pose by name.
    void remove(const QString& name); // User poses only.
    QString path() const { return _path; }
    QJsonArray json() const;
private:
    QString _path;
    QVector<GrabPose> _poses;
};
void applyPose(GrabPoint&, const GrabPose&);
GrabPose poseFrom(const GrabPoint&, const QString& name, const QString& description);

// review/interactive_objects/grab-points.json: per interaction id the
// editable points plus the values the game importer consumes.
class GrabPointStore final {
public:
    explicit GrabPointStore(QString path);
    void load();
    QVector<GrabPoint> points(const QString& id) const;
    // `exported` holds one runtime record per point, in the same order.
    void set(const QString& id, const QString& model, const QVector<GrabPoint>&, const QJsonArray& exported);
    QString path() const { return _path; }
private:
    QString _path;
    QJsonObject _interactions;
};
}
