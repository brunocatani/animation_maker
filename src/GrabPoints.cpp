#include "GrabPoints.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>

namespace animationmaker {
namespace {
constexpr int kMaximumPoints = 16;
float angle(const QJsonValue& value, float fallback, float limit) {
    if (value.isUndefined()) return fallback;
    gripRequire(value.isDouble() && std::isfinite(value.toDouble()) && std::abs(value.toDouble()) <= limit, "Grab point angle out of range");
    return float(value.toDouble());
}
QVector3D unit(QVector3D v, const QString& what) {
    gripRequire(std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z()) && v.length() > 1e-4f, what + " must be a direction");
    return v.normalized();
}
std::array<float, 5> readCurls(const QJsonValue& value, float fallback) {
    std::array<float, 5> curls;
    curls.fill(fallback);
    if (!value.isArray()) return curls;
    const auto a = value.toArray();
    gripRequire(a.size() == 5, "Finger curls need five values, thumb to pinky");
    for (int i = 0; i < 5; ++i) {
        gripRequire(a[i].isDouble() && a[i].toDouble() >= 0 && a[i].toDouble() <= 2, "Finger curl must be between 0 and 2");
        curls[i] = float(a[i].toDouble());
    }
    return curls;
}
QJsonArray curlsJson(const std::array<float, 5>& curls) {
    QJsonArray a;
    for (float c : curls) a.append(c);
    return a;
}
GrabPose readPose(const QJsonObject& j) {
    GrabPose p;
    p.name = j["name"].toString();
    gripRequire(!p.name.isEmpty() && p.name.size() < 64, "A pose needs a short name");
    p.description = j["description"].toString();
    p.builtIn = j["builtIn"].toBool(true);
    if (j.contains("rotation")) p.relative = readRotation(j["rotation"]);
    else {
        // Angles are relative to the surface, so any reference surface gives
        // the same relative rotation.
        const QVector3D out(1, 0, 0), up(0, 0, 1);
        p.relative = (surfaceBasis(out, up).inverted() * surfaceRotation(out, up, angle(j["approach"], 20, 180), angle(j["twist"], 0, 360), angle(j["roll"], 0, 360))).normalized();
    }
    p.curls = readCurls(j["curls"], .2f);
    return p;
}
QJsonObject poseJson(const GrabPose& p) {
    return {{"name", p.name}, {"description", p.description}, {"builtIn", p.builtIn}, {"rotation", rotationJson(p.relative)}, {"curls", curlsJson(p.curls)}};
}
}

QQuaternion surfaceRotation(QVector3D outward, QVector3D up, float approach, float twist, float roll) {
    const auto out = unit(outward, "Outward");
    up = up - out * QVector3D::dotProduct(up, out);
    if (up.length() < .1f) up = QVector3D(0, 1, 0) - out * out.y();
    if (up.length() < .1f) up = QVector3D(1, 0, 0) - out * out.x();
    up = QQuaternion::fromAxisAndAngle(out, twist).rotatedVector(up.normalized());
    const float a = approach * 3.14159265358979f / 180.f;
    const auto x = -out * std::cos(a) - up * std::sin(a);
    const auto y = up * std::cos(a) - out * std::sin(a);
    const auto z = QVector3D::crossProduct(x, y);
    return (QQuaternion::fromAxes(x, y, z) * QQuaternion::fromAxisAndAngle(1, 0, 0, roll)).normalized();
}
QQuaternion surfaceBasis(QVector3D outward, QVector3D up) { return surfaceRotation(outward, up, 0, 0, 0); }
void applyPose(GrabPoint& point, const GrabPose& pose) {
    point.rotation = (surfaceBasis(point.outward, point.up) * pose.relative).normalized();
    point.curls = pose.curls;
    point.pose = pose.name;
}
GrabPose poseFrom(const GrabPoint& point, const QString& name, const QString& description) {
    GrabPose pose;
    pose.name = name.trimmed();
    pose.description = description;
    pose.relative = (surfaceBasis(point.outward, point.up).inverted() * point.rotation).normalized();
    pose.curls = point.curls;
    pose.builtIn = false;
    return pose;
}
QJsonObject grabPointJson(const GrabPoint& p) {
    return {{"name", p.name}, {"part", p.part}, {"notes", p.notes}, {"pose", p.pose}, {"contact", vectorJson(p.contact)},
            {"outward", vectorJson(p.outward)}, {"up", vectorJson(p.up)}, {"rotation", rotationJson(p.rotation)}, {"curls", curlsJson(p.curls)}};
}
GrabPoint readGrabPoint(const QJsonObject& j) {
    GrabPoint p;
    p.name = j["name"].toString();
    p.part = j["part"].toString();
    p.notes = j["notes"].toString();
    p.pose = j["pose"].toString();
    gripRequire(!p.part.isEmpty() && p.part.size() < 128, "Grab point needs its moving part");
    gripRequire(p.name.size() < 128 && p.notes.size() <= 4000, "Grab point text is too long");
    p.contact = readVector(j["contact"]);
    gripRequire(p.contact.length() < 100000, "Grab point contact out of range");
    p.outward = unit(readVector(j["outward"]), "Outward");
    p.up = unit(readVector(j["up"]), "Up");
    // Points saved before free rotation carry the surface angles instead.
    p.rotation = j.contains("rotation") ? readRotation(j["rotation"])
                                        : surfaceRotation(p.outward, p.up, angle(j["approach"], 20, 180), angle(j["twist"], 0, 360), angle(j["roll"], 0, 360));
    p.curls = readCurls(j["curls"], angle(j["curl"], .2f, 2));
    return p;
}

GrabPoseLibrary::GrabPoseLibrary(QString path) : _path(std::move(path)) {}
void GrabPoseLibrary::load() {
    QFile file(_path);
    gripRequire(file.open(QIODevice::ReadOnly) && file.size() < 4 * 1024 * 1024, "Cannot read the pose library " + _path);
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    gripRequire(error.error == QJsonParseError::NoError && document.isObject(), "Invalid pose library");
    const auto data = document.object();
    gripRequire(data["format"] == "animation-maker-grab-poses" && data["version"].toInt() == 1, "Unsupported pose library");
    QVector<GrabPose> poses;
    for (const auto& v : data["poses"].toArray()) poses.append(readPose(v.toObject()));
    gripRequire(!poses.isEmpty(), "The pose library is empty");
    _poses = poses;
}
const GrabPose* GrabPoseLibrary::find(const QString& name) const {
    for (const auto& p : _poses) if (p.name == name) return &p;
    return nullptr;
}
QJsonArray GrabPoseLibrary::json() const {
    QJsonArray a;
    for (const auto& p : _poses) a.append(poseJson(p));
    return a;
}
namespace {
void writePoses(const QString& path, const QVector<GrabPose>& poses) {
    QJsonArray rows;
    for (const auto& p : poses) rows.append(poseJson(p));
    writeGripJson(path, {{"format", "animation-maker-grab-poses"}, {"version", 1},
        {"note", "Grab pose library. rotation: wrist relative to the surface basis (knuckles into the surface, palm toward world up), xyzw. "
                 "Readable alternative: approach, twist, roll in degrees. curls: thumb to pinky, 0 closed, 1 open, 2 stretched."},
        {"poses", rows}});
}
}
void GrabPoseLibrary::save(const GrabPose& pose) {
    gripRequire(!pose.name.isEmpty() && pose.name.size() < 64, "A pose needs a short name");
    auto updated = _poses;
    bool replaced = false;
    for (auto& p : updated) if (p.name == pose.name) {
        gripRequire(!p.builtIn, "\"" + pose.name + "\" is a default pose; save under another name");
        p = pose;
        replaced = true;
    }
    if (!replaced) updated.append(pose);
    writePoses(_path, updated);
    _poses = updated;
}
void GrabPoseLibrary::remove(const QString& name) {
    auto updated = _poses;
    const auto it = std::find_if(updated.begin(), updated.end(), [&](const GrabPose& p) { return p.name == name; });
    gripRequire(it != updated.end(), "No pose named " + name);
    gripRequire(!it->builtIn, "Default poses cannot be deleted");
    updated.erase(it);
    writePoses(_path, updated);
    _poses = updated;
}

GrabPointStore::GrabPointStore(QString path) : _path(std::move(path)) {}
void GrabPointStore::load() {
    _interactions = {};
    QFile file(_path);
    if (!file.exists()) return;
    gripRequire(file.open(QIODevice::ReadOnly) && file.size() < 64 * 1024 * 1024, "Cannot read " + _path);
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    gripRequire(error.error == QJsonParseError::NoError && document.isObject(), "Invalid grab point file");
    const auto data = document.object();
    gripRequire(data["format"] == "animation-maker-grab-points" && data["version"].toInt() == 1, "Unsupported grab point file");
    _interactions = data["interactions"].toObject();
}
QVector<GrabPoint> GrabPointStore::points(const QString& id) const {
    QVector<GrabPoint> result;
    for (const auto& value : _interactions[id].toObject()["points"].toArray()) result.append(readGrabPoint(value.toObject()));
    return result;
}
void GrabPointStore::set(const QString& id, const QString& model, const QVector<GrabPoint>& points, const QJsonArray& exported) {
    gripRequire(!id.isEmpty(), "Select an interaction first");
    gripRequire(points.size() <= kMaximumPoints, "At most 16 grab points per interaction");
    gripRequire(exported.size() == points.size(), "Grab point export is incomplete");
    auto updated = _interactions;
    if (points.isEmpty()) updated.remove(id);
    else {
        QJsonArray rows;
        for (int i = 0; i < points.size(); ++i) {
            auto row = grabPointJson(points[i]);
            row["runtime"] = exported[i];
            rows.append(row);
        }
        updated[id] = QJsonObject{{"model", model}, {"points", rows}};
    }
    writeGripJson(_path, {{"format", "animation-maker-grab-points"}, {"version", 1},
        {"note", "Authored in Animation Maker. ROCK Interactive Objects imports the runtime records with tools/import_maker_grab_points.py."},
        {"interactions", updated}});
    _interactions = updated;
}
}
