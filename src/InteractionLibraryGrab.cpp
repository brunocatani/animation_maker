#include "InteractionLibrary.h"
#include "StudioWindow.h"
#include "glview.h"
#include "gl/glshape.h"
#include "model/nifmodel.h"
#include <algorithm>
#include <cmath>

// Grab point authoring for library interactions. Points live in the frame of
// the deepest moving part above the picked triangle, so a point on a handle
// follows the handle twist and a point on a leaf follows that leaf only.
namespace animationmaker {
namespace {
GripFrame sampleFrames(const QJsonArray& frames, double t) {
    gripRequire(!frames.isEmpty(), "Missing authored motion");
    const double x = std::clamp(t, 0., 1.) * (frames.size() - 1);
    const int i = int(x);
    const auto a = readFrameJson(frames[i].toObject());
    const auto b = readFrameJson(frames[std::min(i + 1, int(frames.size() - 1))].toObject());
    const float f = float(x - i);
    return {a.position * (1 - f) + b.position * f, QQuaternion::slerp(a.rotation, b.rotation, f), a.scale * (1 - f) + b.scale * f};
}
GripFrame fromNative(const Transform& t) {
    const auto q = t.rotation.toQuat();
    return {{t.translation[0], t.translation[1], t.translation[2]}, {q[0], q[1], q[2], q[3]}, t.scale};
}
GripFrame staticLocal(NifModel* m, int block) {
    const auto n = m->getBlockIndex(block);
    const auto p = m->get<Vector3>(n, "Translation");
    const auto q = m->get<Matrix>(n, "Rotation").toQuat();
    return {{p[0], p[1], p[2]}, {q[0], q[1], q[2], q[3]}, m->get<float>(n, "Scale")};
}
Node* sceneNode(GLView* view, int block) {
    for (auto* n : view->getScene()->getNodes()) if (n && n->id() == block) return n;
    for (auto* s : view->getScene()->shapes) if (s && s->id() == block) return s;
    return nullptr;
}
float number(const QJsonValue& v, float lo, float hi, const QString& what) {
    gripRequire(v.isDouble() && std::isfinite(v.toDouble()) && v.toDouble() >= lo && v.toDouble() <= hi, what + " is out of range");
    return float(v.toDouble());
}
}
bool InteractionLibrary::moving(const QString& track) const {
    const auto frames = _selected["tracks"].toObject()[track].toArray();
    if (frames.size() < 2) return false;
    const auto first = readFrameJson(frames[0].toObject());
    for (const auto& v : frames) {
        const auto f = readFrameJson(v.toObject());
        if ((f.position - first.position).length() > .01f || std::abs(QQuaternion::dotProduct(f.rotation, first.rotation)) < .99999f) return true;
    }
    return false;
}
GripFrame InteractionLibrary::chain(int block, const std::function<double(const QString&)>& progressOf) const {
    auto* node = sceneNode(_window->getGLView(), block);
    gripRequire(node, "Part is not in the rendered scene");
    const auto tracks = _selected["tracks"].toObject();
    QVector<GripFrame> locals;
    for (int depth = 0; node && node->id() != 0; node = node->parentNode(), ++depth) {
        gripRequire(depth < 256, "Part hierarchy is too deep");
        const auto name = node->getName();
        locals.prepend(tracks.contains(name) && _blocks.value(name, -1) == node->id() ? sampleFrames(tracks[name].toArray(), progressOf(name)) : staticLocal(_window->model(), node->id()));
    }
    gripRequire(node, "Part is not below the model root");
    GripFrame result;
    for (const auto& local : locals) result = compose(result, local);
    return result;
}
GripFrame InteractionLibrary::partInRoot(const QString& part, double progress) const {
    gripRequire(_blocks.contains(part), "Part is not in the loaded model: " + part);
    return chain(_blocks[part], [progress](const QString&) { return progress; });
}
GripFrame InteractionLibrary::blockAt(int block, double progress) const {
    return chain(block, [progress](const QString&) { return progress; });
}
GripFrame InteractionLibrary::blockNow(int block) const {
    return chain(block, [this](const QString& track) { return trackProgress(track); });
}
GripFrame InteractionLibrary::rootWorld() const {
    auto* node = sceneNode(_window->getGLView(), 0);
    return node ? fromNative(node->worldTrans()) : GripFrame{};
}
QString InteractionLibrary::trackAbove(int block) const {
    const auto tracks = _selected["tracks"].toObject();
    auto* node = sceneNode(_window->getGLView(), block);
    for (int depth = 0; node && node->id() != 0 && depth < 256; node = node->parentNode(), ++depth)
        if (tracks.contains(node->getName()) && _blocks.value(node->getName(), -1) == node->id()) return node->getName();
    return {};
}
GripFrame InteractionLibrary::partWorld(const QString& part) const {
    auto* node = sceneNode(_window->getGLView(), _blocks.value(part, -1));
    gripRequire(node, "Part is not in the rendered scene: " + part);
    return fromNative(node->worldTrans());
}
QString InteractionLibrary::movingPartOf(int block) const {
    auto* node = sceneNode(_window->getGLView(), block);
    gripRequire(node, "Picked geometry is not in the scene");
    const auto tracks = _selected["tracks"].toObject();
    QString anyTrack;
    for (int depth = 0; node && depth < 256; node = node->parentNode(), ++depth) {
        const auto name = node->getName();
        if (!tracks.contains(name) || _blocks.value(name, -1) != node->id()) continue;
        if (moving(name)) return name;
        if (anyTrack.isEmpty()) anyTrack = name;
    }
    gripRequire(!anyTrack.isEmpty(), "Pick a moving part of this interaction (the frame does not move)");
    return anyTrack;
}
void InteractionLibrary::setPlacing(bool place, bool replace) {
    gripRequire(!_selected.isEmpty(), "Choose an interactive object first");
    gripRequire(!_selected["tracks"].toObject().isEmpty(), "This interaction has no moving parts to grab");
    gripRequire(!place || !replace || (_grabIndex >= 0 && _grabIndex < _grabs.size()), "Select the grab point to move");
    _placing = place;
    _replacing = place && replace;
}
void InteractionLibrary::placeGrab(QVector3D hit, QVector3D normal, QVector3D ray, int block) {
    gripRequire(_placing, "Start placing a grab point first");
    gripRequire(normal.length() > 1e-6f && ray.length() > 1e-6f, "Picked surface has no direction");
    const auto part = movingPartOf(block);
    // The part's evaluated frame, so placing works on the interaction path and
    // while the vanilla clip plays.
    auto* node = sceneNode(_window->getGLView(), _blocks.value(part, -1));
    gripRequire(node, "Part is not in the rendered scene: " + part);
    const auto inverseWorld = inverse(fromNative(node->worldTrans()));
    normal.normalize();
    if (QVector3D::dotProduct(normal, ray) > 0) normal = -normal;
    GrabPoint point = _replacing ? _grabs[_grabIndex] : GrabPoint{};
    // A moved point keeps its pose relative to the new surface.
    const auto keepName = point.pose;
    const auto keep = _replacing ? poseFrom(point, "current", {}) : GrabPose{};
    point.part = part;
    point.contact = inverseWorld.point(hit);
    point.outward = inverseWorld.rotation.rotatedVector(normal).normalized();
    point.up = inverseWorld.rotation.rotatedVector({0, 0, 1}).normalized();
    if (_replacing) {
        animationmaker::applyPose(point, keep);
        point.pose = keepName;
        _grabs[_grabIndex] = point;
    }
    else {
        gripRequire(_grabs.size() < 16, "At most 16 grab points per interaction");
        point.name = QString("Grab %1").arg(_grabs.size() + 1);
        // New points start from the default door-handle pose.
        if (const auto* pose = _poses.find("Lever handle")) animationmaker::applyPose(point, *pose);
        else point.rotation = surfaceRotation(point.outward, point.up, 20, 0, 0);
        _grabs.append(point);
        _grabIndex = int(_grabs.size() - 1);
    }
    _placing = _replacing = false;
    saveGrabs();
}
void InteractionLibrary::selectGrab(int index) {
    gripRequire(index >= -1 && index < _grabs.size(), "No such grab point");
    _grabIndex = index;
}
void InteractionLibrary::editGrab(const QJsonObject& p) {
    const int index = p.contains("index") ? p["index"].toInt(-1) : _grabIndex;
    gripRequire(index >= 0 && index < _grabs.size(), "Select a grab point");
    auto point = _grabs[index];
    if (p.contains("name")) { point.name = p["name"].toString(); gripRequire(point.name.size() < 128, "Name is too long"); }
    if (p.contains("notes")) { point.notes = p["notes"].toString(); gripRequire(point.notes.size() <= 4000, "Notes are too long"); }
    if (p.contains("contact")) { point.contact = readVector(p["contact"]); gripRequire(point.contact.length() < 100000, "Contact is out of range"); }
    if (p.contains("rotation")) point.rotation = readRotation(p["rotation"]);
    if (p.contains("curl")) point.curls.fill(number(p["curl"], 0, 2, "Curl"));
    if (p.contains("curls")) {
        const auto curls = p["curls"].toArray();
        gripRequire(curls.size() == 5, "Finger curls need five values, thumb to pinky");
        for (int i = 0; i < 5; ++i) point.curls[i] = number(curls[i], 0, 2, "Finger curl");
    }
    if (p.contains("finger")) {
        const int finger = p["finger"].toInt(-1);
        gripRequire(finger >= 0 && finger < 5, "Finger must be 0 (thumb) to 4 (pinky)");
        point.curls[finger] = number(p["value"], 0, 2, "Finger curl");
    }
    _grabs[index] = point;
    _grabIndex = index;
    if (!p["transient"].toBool()) saveGrabs();
}
void InteractionLibrary::commitGrabs() {
    gripRequire(!_selected.isEmpty(), "Choose an interactive object first");
    saveGrabs();
}
std::optional<GrabGizmo> InteractionLibrary::grabGizmo() const {
    if (_selected.isEmpty() || _grabIndex < 0 || _grabIndex >= _grabs.size()) return std::nullopt;
    const auto& point = _grabs[_grabIndex];
    auto* node = sceneNode(_window->getGLView(), _blocks.value(point.part, -1));
    if (!node) return std::nullopt;
    const auto part = fromNative(node->worldTrans());
    return GrabGizmo{_grabIndex, part.point(point.contact), part.rotation.rotatedVector(point.outward).normalized(), (part.rotation * point.rotation).normalized(), part.scale};
}
void InteractionLibrary::gizmoEdit(const QJsonObject& p) {
    gripRequire(_grabIndex >= 0 && _grabIndex < _grabs.size(), "Select a grab point");
    auto point = _grabs[_grabIndex];
    const auto mode = p["mode"].toString();
    if (mode == "surface") {
        // The hand keeps its angle to the surface: rotate it by the turn
        // from the old surface normal to the new one, in world space.
        gripRequire(p["block"].isDouble(), "Supply the picked block");
        const auto part = movingPartOf(p["block"].toInt());
        const auto oldWorld = partWorld(point.part), newWorld = partWorld(part);
        auto normal = readVector(p["normal"]);
        const auto ray = readVector(p["direction"]);
        gripRequire(normal.length() > 1e-6f, "Picked surface has no direction");
        normal.normalize();
        if (ray.length() > 1e-6f && QVector3D::dotProduct(normal, ray) > 0) normal = -normal;
        const auto oldOut = oldWorld.rotation.rotatedVector(point.outward).normalized();
        const auto wrist = QQuaternion::rotationTo(oldOut, normal) * oldWorld.rotation * point.rotation;
        const auto inverseWorld = inverse(newWorld);
        point.part = part;
        point.contact = inverseWorld.point(readVector(p["point"]));
        point.outward = inverseWorld.rotation.rotatedVector(normal).normalized();
        point.up = inverseWorld.rotation.rotatedVector({0, 0, 1}).normalized();
        point.rotation = (inverseWorld.rotation * wrist).normalized();
    } else if (mode == "translate") {
        const auto world = partWorld(point.part);
        const auto delta = readVector(p["delta"]);
        gripRequire(delta.length() < 10000, "Move is too large");
        point.contact += world.rotation.inverted().rotatedVector(delta) / std::max(world.scale, 1e-4f);
    } else if (mode == "rotate") {
        const auto world = partWorld(point.part);
        auto axis = readVector(p["axis"]);
        gripRequire(axis.length() > 1e-6f, "Rotation needs an axis");
        const float degrees = number(p["degrees"], -360, 360, "Rotation");
        const auto wrist = QQuaternion::fromAxisAndAngle(axis.normalized(), degrees) * world.rotation * point.rotation;
        point.rotation = (world.rotation.inverted() * wrist).normalized();
    } else gripRequire(false, "Gizmo mode must be surface, translate or rotate");
    gripRequire(point.contact.length() < 100000, "Contact is out of range");
    _grabs[_grabIndex] = point;
}
void InteractionLibrary::applyPose(const QString& name) {
    gripRequire(_grabIndex >= 0 && _grabIndex < _grabs.size(), "Select a grab point first");
    const auto* pose = _poses.find(name);
    gripRequire(pose, "No pose named " + name);
    animationmaker::applyPose(_grabs[_grabIndex], *pose);
    saveGrabs();
}
void InteractionLibrary::savePose(const QString& name, const QString& description) {
    gripRequire(_grabIndex >= 0 && _grabIndex < _grabs.size(), "Select a grab point to save its pose");
    gripRequire(!name.trimmed().isEmpty(), "Name the pose");
    _poses.save(poseFrom(_grabs[_grabIndex], name, description));
    _grabs[_grabIndex].pose = name.trimmed();
    saveGrabs();
}
void InteractionLibrary::removePose(const QString& name) { _poses.remove(name); }
void InteractionLibrary::removeGrab(int index) {
    if (index < 0) index = _grabIndex;
    gripRequire(index >= 0 && index < _grabs.size(), "Select a grab point");
    _grabs.removeAt(index);
    _grabIndex = _grabs.isEmpty() ? -1 : std::min(index, int(_grabs.size() - 1));
    saveGrabs();
}
void InteractionLibrary::setPreviewHand(int hand) {
    gripRequire(hand == 0 || hand == 1, "Hand must be right or left");
    _previewHand = hand;
}
std::optional<LibraryHand> InteractionLibrary::handPreview() const {
    if (!_active || _grabIndex < 0 || _grabIndex >= _grabs.size()) return std::nullopt;
    const auto& point = _grabs[_grabIndex];
    const auto part = blockNow(_blocks.value(point.part, -1));
    LibraryHand hand;
    hand.hand = _previewHand;
    for (int i = 0; i < 15; ++i) hand.fingers[i] = extendedSlerp(_rig.bones[_previewHand][i].closed, _rig.bones[_previewHand][i].open, point.curls[i / 3]);
    // Same placement as the game: the palm reference lands on the contact
    // (WorldControl hand()); the hand keeps its own size on scaled parts.
    hand.wristInRoot.rotation = part.rotation * point.rotation;
    hand.wristInRoot.position = part.point(point.contact) - hand.wristInRoot.rotation.rotatedVector(palmReference(_rig, _previewHand));
    return hand;
}
QJsonObject InteractionLibrary::runtimeRecord(const GrabPoint& point) const {
    QJsonArray frames;
    QVector<QVector3D> path;
    for (int i = 0; i <= 80; ++i) {
        const auto f = partInRoot(point.part, i / 80.);
        frames.append(frameJson(f));
        path.append(f.point(point.contact));
    }
    // Progress at which this point starts to move, as fit_door_grips.py does.
    float extent = 0;
    for (const auto& p : path) extent = std::max(extent, (p - path[0]).length());
    double startingEnd = 0;
    for (int i = 0; i < 80; ++i) if ((path[i] - path[0]).length() > extent * .005f) { startingEnd = i / 80.; break; }
    QJsonArray fingers;
    for (int i = 0; i < 15; ++i)
        fingers.append(frameJson({_rig.bones[0][i].position, extendedSlerp(_rig.bones[0][i].closed, _rig.bones[0][i].open, point.curls[i / 3]), 1}));
    float curl = 0;
    for (float c : point.curls) curl += c / 5;
    return {{"name", point.name}, {"node", point.part}, {"contact", vectorJson(point.contact)},
            {"handRotation", rotationJson(point.rotation)}, {"outward", vectorJson(point.outward)},
            {"frames", frames}, {"startingEnd", startingEnd}, {"fingers", fingers}, {"curl", curl}};
}
void InteractionLibrary::saveGrabs() {
    QJsonArray exported;
    for (const auto& point : _grabs) exported.append(runtimeRecord(point));
    _grabStore.set(_selected["id"].toString(), _selected["model"].toString(), _grabs, exported);
    ++_entriesRevision;
}
QJsonArray InteractionLibrary::grabMarkers() const {
    QJsonArray out;
    if (_selected.isEmpty()) return out;
    for (int i = 0; i < _grabs.size(); ++i) {
        const auto& point = _grabs[i];
        // From the evaluated scene: follows the interaction path or the
        // vanilla clip, whichever drives the parts.
        auto* node = sceneNode(_window->getGLView(), _blocks.value(point.part, -1));
        if (!node) continue;
        out.append(QJsonObject{{"point", vectorJson(fromNative(node->worldTrans()).point(point.contact))},
            {"label", point.name.isEmpty() ? QString("Grab %1").arg(i + 1) : point.name}, {"enabled", true},
            {"authored", true}, {"selected", i == _grabIndex}, {"index", i}});
    }
    return out;
}
QJsonObject InteractionLibrary::grabState() const {
    QJsonArray points;
    for (int i = 0; i < _grabs.size(); ++i) {
        auto row = grabPointJson(_grabs[i]);
        row["index"] = i;
        points.append(row);
    }
    QJsonArray parts;
    for (auto i = _blocks.cbegin(); i != _blocks.cend(); ++i) if (_selected["tracks"].toObject().contains(i.key()) && moving(i.key())) parts.append(i.key());
    return {{"points", points}, {"index", _grabIndex}, {"placing", _placing}, {"replacing", _replacing},
            {"previewHand", _previewHand ? "left" : "right"}, {"movingParts", parts}, {"file", _grabStore.path()},
            {"poses", _poses.json()}, {"poseFile", _poses.path()}};
}
}
