// First, before any Qt header: Qt defines `slots` as a macro and the
// decomposition headers use it as a variable name.
#include "areas/collisions/ConcavityDecomposition.h"
#include "Collision.h"
#include "StudioWindow.h"
#include "glview.h"
#include "gl/glshape.h"
#include "model/nifmodel.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace animationmaker {
namespace {
namespace cd = reloadmaker::concavity_decomposition;

// Havok metres to game units for FO4 collision.
constexpr double kHavokScale = 69.99125;
// Packfile object layouts (hk_2014.1.0-r1, 64-bit), verified against vanilla
// door and Elric-built bobblehead payloads whose source hulls are known.
constexpr int kSystemBodies = 0x40, kSystemMotions = 0x30;
constexpr int kBodyStride = 96, kBodyMotionId = 12, kBodyFilter = 20, kBodyPosition = 48, kBodyOrientation = 64;
constexpr int kMotionStride = 112;
constexpr int kPolytopeVertices = 0x30, kPolytopeFaces = 0x44, kPolytopeIndices = 0x48;
constexpr int kCompoundInstances = 0x60, kInstanceStride = 128, kInstanceScale = 64, kInstanceShape = 80;
// hknpCompressedMeshShape -> hknpCompressedMeshShapeData (hkcdStaticMeshTree),
// verified on the Red Rocket and Castle door payloads against their meshes.
constexpr int kMeshData = 0x60, kMeshSections = 80, kMeshPrimitives = 96, kMeshPackedVertices = 128;
constexpr int kSectionStride = 96, kSectionCodec = 48, kSectionFirstPacked = 72, kSectionPrimitives = 80, kSectionPacked = 88, kSectionShared = 89;

class Packfile {
public:
    explicit Packfile(const QByteArray& bytes) : _d(bytes) {
        need(u32(0) == 0x57E0E057u && u32(4) == 0x10C0C010u, "not a Havok packfile");
        const int version = i32(12), sections = i32(20);
        need(sections > 0 && sections < 16, "bad section count");
        const int predicate = version >= 11 ? int(u16(62)) : 0;
        const int headerSize = version >= 11 ? 64 : 48;
        int classStart = -1, classSize = 0;
        for (int i = 0; i < sections; ++i) {
            const int at = 64 + predicate + i * headerSize;
            const QByteArray tag = _d.mid(at, 20).split('\0').value(0);
            const int start = i32(at + 20), local = i32(at + 24), global = i32(at + 28), virt = i32(at + 32), exports = i32(at + 36);
            if (tag == "__classnames__") { classStart = start; classSize = local; }
            if (tag == "__data__") {
                _data = start; _dataSize = local; _dataSection = i;
                for (int p = start + local; p + 8 <= start + global; p += 8)
                    if (i32(p) != -1) _pointers[i32(p)] = i32(p + 4);
                for (int p = start + global; p + 12 <= start + virt; p += 12)
                    if (i32(p) != -1 && i32(p + 4) == i) _pointers[i32(p)] = i32(p + 8);
                _virtualStart = start + virt; _virtualEnd = start + exports;
            }
        }
        need(classStart >= 0 && _data >= 0, "missing class or data section");
        QHash<int, QString> names;
        for (int p = classStart; p + 6 < classStart + classSize;) {
            if (u32(p) == 0xFFFFFFFFu) break;
            const int name = p + 5;
            const int end = _d.indexOf('\0', name);
            need(end > name && end < classStart + classSize, "bad class name");
            names[name - classStart] = QString::fromLatin1(_d.mid(name, end - name));
            p = end + 1;
        }
        for (int p = _virtualStart; p + 12 <= _virtualEnd; p += 12)
            if (i32(p) != -1) _classes[i32(p)] = names.value(i32(p + 8));
    }
    QString classOf(int object) const { return _classes.value(object); }
    int find(const QString& name) const { for (auto i = _classes.cbegin(); i != _classes.cend(); ++i) if (i.value() == name) return i.key(); return -1; }
    int pointer(int field) const { return _pointers.value(field, -1); }
    // Data-relative reads, bounded by the data section.
    quint32 du32(int o) const { needData(o, 4); return u32(_data + o); }
    quint16 du16(int o) const { needData(o, 2); return u16(_data + o); }
    quint8 du8(int o) const { needData(o, 1); return quint8(_d[_data + o]); }
    float dfloat(int o) const { needData(o, 4); float v; std::memcpy(&v, _d.constData() + _data + o, 4); return v; }
    QVector3D dvec(int o) const { return {dfloat(o), dfloat(o + 4), dfloat(o + 8)}; }
    static void need(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
private:
    void needData(int o, int n) const { need(o >= 0 && o + n <= _dataSize, "read outside the data section"); }
    quint32 u32(int o) const { need(o >= 0 && o + 4 <= _d.size(), "truncated payload"); quint32 v; std::memcpy(&v, _d.constData() + o, 4); return v; }
    qint32 i32(int o) const { return qint32(u32(o)); }
    quint16 u16(int o) const { need(o >= 0 && o + 2 <= _d.size(), "truncated payload"); quint16 v; std::memcpy(&v, _d.constData() + o, 2); return v; }
    const QByteArray& _d;
    int _data{-1}, _dataSize{0}, _dataSection{-1}, _virtualStart{0}, _virtualEnd{0};
    QHash<int, int> _pointers;
    QHash<int, QString> _classes;
};

void readPolytope(const Packfile& pf, int shape, const QMatrix4x4& transform, CollisionHull& hull) {
    const int vertexCount = pf.du16(shape + kPolytopeVertices), vertexOffset = pf.du16(shape + kPolytopeVertices + 2);
    const int faceCount = pf.du16(shape + kPolytopeFaces), faceOffset = pf.du16(shape + kPolytopeFaces + 2);
    const int indexCount = pf.du16(shape + kPolytopeIndices), indexOffset = pf.du16(shape + kPolytopeIndices + 2);
    Packfile::need(vertexCount >= 4 && vertexCount <= 4096 && faceCount >= 4 && faceCount <= 4096, "implausible polytope size");
    const int vertices = shape + kPolytopeVertices + vertexOffset;
    for (int i = 0; i < vertexCount; ++i) {
        const auto p = pf.dvec(vertices + 16 * i);
        Packfile::need(std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z()) && p.length() < 1000, "implausible vertex");
        hull.points.append(transform.map(p) * float(kHavokScale));
    }
    const int faces = shape + kPolytopeFaces + faceOffset, indices = shape + kPolytopeIndices + indexOffset;
    for (int f = 0; f < faceCount; ++f) {
        const int first = pf.du16(faces + 4 * f), count = pf.du8(faces + 4 * f + 2);
        Packfile::need(count >= 3 && first + count <= indexCount, "bad polytope face");
        QVector<int> polygon;
        for (int k = 0; k < count; ++k) {
            const int index = pf.du8(indices + first + k);
            Packfile::need(index < vertexCount, "bad polytope index");
            polygon.append(index);
        }
        hull.faces.append(polygon);
    }
}

void readShape(const Packfile& pf, int shape, const QMatrix4x4& transform, DecodedBody& body, int depth) {
    Packfile::need(depth < 4, "shape nesting too deep");
    const auto type = pf.classOf(shape);
    if (type == "hknpConvexPolytopeShape") {
        CollisionHull hull;
        readPolytope(pf, shape, transform, hull);
        body.hulls.append(hull);
        return;
    }
    if (type == "hknpDynamicCompoundShape" || type == "hknpStaticCompoundShape") {
        const int array = pf.pointer(shape + kCompoundInstances);
        const int count = int(pf.du32(shape + kCompoundInstances + 8));
        Packfile::need(array >= 0 && count >= 0 && count <= 1024, "bad compound instance array");
        for (int i = 0; i < count; ++i) {
            const int instance = array + kInstanceStride * i;
            const int child = pf.pointer(instance + kInstanceShape);
            if (child < 0) continue; // Free-list slot.
            QMatrix4x4 local;
            for (int c = 0; c < 3; ++c) {
                const auto column = pf.dvec(instance + 16 * c);
                // An instance rotation must be orthonormal; anything else means
                // the layout differs and nothing trustworthy can be drawn.
                Packfile::need(std::abs(column.length() - 1) < 1e-3f, "compound instance rotation is not orthonormal");
                local.setColumn(c, QVector4D(column, 0));
            }
            local.setColumn(3, QVector4D(pf.dvec(instance + 48), 1));
            const auto scale = pf.dvec(instance + kInstanceScale);
            local.scale(scale.x(), scale.y(), scale.z());
            readShape(pf, child, transform * local, body, depth + 1);
        }
        return;
    }
    if (type == "hknpCompressedMeshShape") {
        const int data = pf.pointer(shape + kMeshData);
        Packfile::need(data >= 0, "mesh shape without data");
        const int sections = pf.pointer(data + kMeshSections), sectionCount = int(pf.du32(data + kMeshSections + 8));
        const int primitives = pf.pointer(data + kMeshPrimitives), primitiveCount = int(pf.du32(data + kMeshPrimitives + 8));
        const int packed = pf.pointer(data + kMeshPackedVertices), packedCount = int(pf.du32(data + kMeshPackedVertices + 8));
        Packfile::need(sections >= 0 && sectionCount > 0 && sectionCount <= 4096 && primitives >= 0 && packed >= 0, "bad mesh tree arrays");
        for (int s = 0; s < sectionCount; ++s) {
            const int section = sections + kSectionStride * s;
            // Vertices beyond the 11/11/10-bit section grid are shared 64-bit
            // vertices; no verified sample has them yet, so they are reported.
            if (pf.du8(section + kSectionShared) > 0) { body.unsupported.append("compressed mesh section with shared vertices"); continue; }
            float codec[6];
            for (int k = 0; k < 6; ++k) codec[k] = pf.dfloat(section + kSectionCodec + 4 * k);
            const int first = int(pf.du32(section + kSectionFirstPacked)), count = pf.du8(section + kSectionPacked);
            const quint32 range = pf.du32(section + kSectionPrimitives);
            const int primitiveStart = int(range >> 8), primitiveRun = int(range & 0xFF);
            Packfile::need(first + count <= packedCount && primitiveStart + primitiveRun <= primitiveCount, "mesh section outside its arrays");
            CollisionHull hull;
            for (int i = 0; i < count; ++i) {
                const quint32 v = pf.du32(packed + 4 * (first + i));
                const QVector3D p(float(v & 0x7FF) * codec[3] + codec[0], float((v >> 11) & 0x7FF) * codec[4] + codec[1], float(v >> 22) * codec[5] + codec[2]);
                hull.points.append(transform.map(p) * float(kHavokScale));
            }
            for (int i = 0; i < primitiveRun; ++i) {
                const int at = primitives + 4 * (primitiveStart + i);
                const int a = pf.du8(at), b = pf.du8(at + 1), c = pf.du8(at + 2), d = pf.du8(at + 3);
                Packfile::need(a < count && b < count && c < count && d < count, "mesh primitive outside its section");
                hull.faces.append(c == d ? QVector<int>{a, b, c} : QVector<int>{a, b, c, d});
            }
            body.hulls.append(hull);
        }
        return;
    }
    body.unsupported.append(type.isEmpty() ? QString("unknown shape") : type);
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
QVector3D qt(const Vector3& v) { return {v[0], v[1], v[2]}; }
}

QString layerName(int layer) {
    static const QHash<int, QString> names{{1, "Static"}, {2, "Animated static"}, {4, "Clutter"}, {5, "Weapon"}, {6, "Projectile"},
        {9, "Trees"}, {10, "Props"}, {11, "Water"}, {13, "Terrain"}, {15, "Ground"}, {26, "Debris (small)"}, {27, "Debris (large)"},
        {29, "Clutter (large)"}};
    return names.value(layer, QString("Layer %1").arg(layer));
}

QVector<DecodedBody> decodePhysicsSystem(const QByteArray& payload, QString& error) {
    QVector<DecodedBody> bodies;
    try {
        Packfile pf(payload);
        const int system = pf.find("hknpPhysicsSystemData");
        Packfile::need(system >= 0, "no hknpPhysicsSystemData");
        const int bodyArray = pf.pointer(system + kSystemBodies), bodyCount = int(pf.du32(system + kSystemBodies + 8));
        const int motionArray = pf.pointer(system + kSystemMotions), motionCount = int(pf.du32(system + kSystemMotions + 8));
        Packfile::need(bodyArray >= 0 && bodyCount > 0 && bodyCount <= 256, "bad body array");
        for (int b = 0; b < bodyCount; ++b) {
            const int cinfo = bodyArray + kBodyStride * b;
            DecodedBody body;
            body.layer = int(pf.du32(cinfo + kBodyFilter) & 0x7F);
            const int motion = int(pf.du32(cinfo + kBodyMotionId));
            if (motionArray >= 0 && motion >= 0 && motion < motionCount) body.dynamic = pf.du16(motionArray + kMotionStride * motion) != 0xFFFF;
            const auto q = QQuaternion(pf.dfloat(cinfo + kBodyOrientation + 12), pf.dvec(cinfo + kBodyOrientation));
            Packfile::need(std::abs(q.length() - 1) < 1e-3f, "body orientation is not a unit quaternion");
            body.pose = {pf.dvec(cinfo + kBodyPosition) * float(kHavokScale), q.normalized(), 1};
            const int shape = pf.pointer(cinfo);
            if (shape >= 0) readShape(pf, shape, QMatrix4x4(), body, 0);
            bodies.append(body);
        }
    } catch (const std::exception& e) {
        error = QString::fromUtf8(e.what());
        bodies.clear();
    }
    return bodies;
}

CollisionModel::CollisionModel(StudioWindow* window, QString root) : _window(window), _root(std::move(root)) {}
CollisionModel::~CollisionModel() {
    if (_process) { _process->disconnect(this); _process->kill(); _process->waitForFinished(3000); delete _process; }
}

GripFrame CollisionModel::nodeWorld(int block) const {
    if (auto* node = sceneNode(_window->getGLView(), block)) return fromNative(node->worldTrans());
    return {};
}
GripFrame CollisionModel::restInRoot(int block) const {
    auto* m = _window->model();
    QVector<GripFrame> chain;
    for (auto* node = sceneNode(_window->getGLView(), block); node && node->id() != 0; node = node->parentNode()) {
        chain.prepend(staticLocal(m, node->id()));
        if (chain.size() > 256) break;
    }
    GripFrame result;
    for (const auto& local : chain) result = compose(result, local);
    return result;
}

void CollisionModel::sourceChanged(const QString& model, const QString& asset, int sourceBlocks, const QStringList& movingNodes) {
    _model = model; _asset = asset; _sourceBlocks = sourceBlocks;
    _vanilla.clear(); _vanillaBodies = {}; _vanillaNotes.clear(); _parts.clear(); _exported.clear();
    _exportResult = {}; _exportStatus.clear(); _exportLog.clear(); _exportOutput.clear();
    auto* m = _window->model();
    QHash<QString, int> nodeBlocks;
    QHash<int, int> vanillaLayer;
    for (int b = 0; b < sourceBlocks; ++b) {
        const auto index = m->getBlockIndex(b);
        if (m->blockInherits(index, "NiNode")) { const auto name = m->get<QString>(index, "Name"); if (!nodeBlocks.contains(name)) nodeBlocks[name] = b; }
        if (m->itemName(index) != "bhkNPCollisionObject") continue;
        const int target = m->getLink(index, "Target"), data = m->getLink(index, "Data");
        const auto targetName = target >= 0 ? m->get<QString>(m->getBlockIndex(target), "Name") : QString();
        if (data < 0 || m->itemName(m->getBlockIndex(data)) != "bhkPhysicsSystem") { _vanillaNotes.append(targetName + ": collision data is not a physics system"); continue; }
        QString error;
        auto bodies = decodePhysicsSystem(m->get<QByteArray>(m->getIndex(m->getBlockIndex(data), "Binary Data")), error);
        if (!error.isEmpty()) { _vanillaNotes.append(targetName + ": " + error); continue; }
        // Several collision objects can share one system; each uses one body.
        const int bodyId = m->get<int>(index, "Body ID");
        if (bodyId < 0 || bodyId >= bodies.size()) { _vanillaNotes.append(targetName + ": body " + QString::number(bodyId) + " is not in its physics system"); continue; }
        bodies = {bodies[bodyId]};
        // Bodies are posed in the NIF root frame at the node's rest pose; keep
        // the offset to the node so they follow it when it animates.
        const auto toNode = inverse(restInRoot(target));
        for (auto& body : bodies) {
            int points = 0;
            for (auto& hull : body.hulls) { hull.node = targetName; hull.nodeBlock = target; hull.inNode = compose(toNode, body.pose); points += hull.points.size(); }
            vanillaLayer[target] = body.layer;
            _vanillaBodies.append(QJsonObject{{"node", targetName}, {"layer", body.layer}, {"layerName", layerName(body.layer)},
                {"motion", body.dynamic ? "dynamic" : "fixed or animated"}, {"hulls", body.hulls.size()}, {"points", points},
                {"unsupported", QJsonArray::fromStringList(body.unsupported)}});
            for (const auto& u : body.unsupported) _vanillaNotes.append(targetName + ": " + u + " is not drawn");
            _vanilla.append(body);
        }
    }
    // Proposed parts: root, moving parts, nodes with vanilla bodies. Each
    // render shape joins its nearest proposed ancestor.
    QSet<int> candidates{0};
    for (const auto& name : movingNodes) if (nodeBlocks.contains(name)) candidates.insert(nodeBlocks[name]);
    for (auto i = vanillaLayer.cbegin(); i != vanillaLayer.cend(); ++i) candidates.insert(i.key());
    QHash<int, QStringList> shapes;
    for (auto* shape : _window->getGLView()->getScene()->shapes) {
        if (!shape || shape->id() >= sourceBlocks || shape->triangles.isEmpty()) continue;
        // Editor markers and hidden shapes never render in game; they must
        // not become collision.
        if (shape->isHidden() || shape->getName().startsWith("EditorMarker", Qt::CaseInsensitive)) continue;
        Node* owner = shape->parentNode();
        while (owner && !candidates.contains(owner->id())) owner = owner->parentNode();
        shapes[owner ? owner->id() : 0].append(shape->getName());
    }
    const bool animated = candidates.size() > 1 || !movingNodes.isEmpty();
    QList<int> ordered(candidates.cbegin(), candidates.cend());
    std::sort(ordered.begin(), ordered.end());
    for (int block : ordered) {
        if (!shapes.contains(block)) continue;
        CollisionPart part;
        part.nodeBlock = block;
        part.node = m->get<QString>(m->getBlockIndex(block), "Name");
        part.moving = block != 0 && movingNodes.contains(part.node);
        part.shapes = shapes[block];
        part.layer = vanillaLayer.value(block, block == 0 ? (animated ? 1 : 4) : 2);
        part.mass = part.layer == 4 ? 1 : 20;
        _parts.append(part);
    }
    // A previous export of this model is shown for comparison.
    const auto exported = QDir(_root).filePath("exports/collision/" + _model);
    if (QFileInfo::exists(exported)) _exportOutput = exported;
}

void CollisionModel::generate() {
    gripRequire(!_model.isEmpty(), "Open an object first");
    cd::Settings settings;
    settings.maxPieces = std::size_t(std::clamp(_settings["maxPieces"].toInt(8), 1, 8));
    settings.concavity = std::clamp(_settings["concavity"].toDouble(.5), .05, 10.);
    settings.hullTolerance = std::clamp(_settings["hullTolerance"].toDouble(.5), .05, 10.);
    auto* view = _window->getGLView();
    for (auto& part : _parts) {
        part.hulls.clear();
        part.report = {};
        if (!part.enabled) continue;
        const auto toPart = inverse(nodeWorld(part.nodeBlock));
        std::vector<cd::Triangle> triangles;
        for (auto* shape : view->getScene()->shapes) {
            if (!shape || shape->id() >= _sourceBlocks || !part.shapes.contains(shape->getName()) || part.excluded.contains(shape->getName())) continue;
            const auto vertices = shape->animationWorldVertices();
            for (const auto& t : shape->triangles) {
                if (t[0] >= vertices.size() || t[1] >= vertices.size() || t[2] >= vertices.size()) continue;
                cd::Triangle tri{};
                for (int k = 0; k < 3; ++k) { const auto p = toPart.point(qt(vertices[t[k]])); tri[k] = {p.x(), p.y(), p.z()}; }
                triangles.push_back(tri);
            }
        }
        if (triangles.empty()) { part.report = {{"error", "No triangles selected"}}; continue; }
        const auto result = cd::decompose(triangles, settings, nullptr);
        if (!result.error.empty()) { part.report = {{"error", QString::fromStdString(result.error)}}; continue; }
        for (const auto& piece : result.pieces) {
            CollisionHull hull;
            hull.node = part.node; hull.nodeBlock = part.nodeBlock;
            for (const auto& p : piece.points) hull.points.append(QVector3D(float(p.x), float(p.y), float(p.z)));
            for (const auto& f : piece.faces) hull.faces.append({int(f[0]), int(f[1]), int(f[2])});
            part.hulls.append(hull);
        }
        part.report = {{"triangles", int(triangles.size())}, {"hulls", int(result.pieces.size())}, {"cuts", int(result.concavityCuts)},
            {"worstConcavity", result.worstConcavity}, {"budgetLimited", result.budgetLimited}};
    }
    if (_view == "vanilla" || _view == "off") _view = "generated";
}

QVector<CollisionModel::Drawn> CollisionModel::drawList() const {
    QVector<Drawn> out;
    const auto add = [&](const CollisionHull& hull, bool generated) {
        const auto frame = compose(nodeWorld(hull.nodeBlock), hull.inNode);
        Drawn d; d.generated = generated; d.faces = hull.faces;
        for (const auto& p : hull.points) d.points.append(frame.point(p));
        out.append(d);
    };
    if (_view == "vanilla" || _view == "both") for (const auto& body : _vanilla) for (const auto& hull : body.hulls) add(hull, false);
    if (_view == "generated" || _view == "both") for (const auto& part : _parts) if (part.enabled) for (const auto& hull : part.hulls) add(hull, true);
    if (_view == "exported") for (const auto& body : _exported) for (const auto& hull : body.hulls) add(hull, true);
    return out;
}

QVector<CollisionModel::ContactHull> CollisionModel::contactHulls() const {
    QVector<ContactHull> out;
    const auto add = [&](const CollisionHull& hull) {
        ContactHull c; c.nodeBlock = hull.nodeBlock; c.faces = hull.faces;
        for (const auto& p : hull.points) c.points.append(hull.inNode.point(p));
        out.append(c);
    };
    bool generated = false;
    for (const auto& part : _parts) if (part.enabled && !part.hulls.isEmpty()) generated = true;
    if (_view == "exported") for (const auto& body : _exported) for (const auto& hull : body.hulls) add(hull);
    else if ((_view == "generated" || _view == "both") && generated) { for (const auto& part : _parts) if (part.enabled) for (const auto& hull : part.hulls) add(hull); }
    else for (const auto& body : _vanilla) for (const auto& hull : body.hulls) add(hull);
    return out;
}

QJsonObject CollisionModel::state() const {
    QJsonArray parts;
    for (const auto& part : _parts)
        parts.append(QJsonObject{{"node", part.node}, {"block", part.nodeBlock}, {"moving", part.moving}, {"enabled", part.enabled},
            {"layer", part.layer}, {"layerName", layerName(part.layer)}, {"mass", part.mass}, {"material", double(part.material)},
            {"shapes", QJsonArray::fromStringList(part.shapes)}, {"excluded", QJsonArray::fromStringList(part.excluded)},
            {"generatedHulls", part.hulls.size()}, {"report", part.report}});
    return {{"view", _view}, {"vanilla", _vanillaBodies}, {"notes", QJsonArray::fromStringList(_vanillaNotes)}, {"parts", parts},
        {"settings", _settings}, {"exporting", exporting()}, {"exportStatus", _exportStatus}, {"exportOutput", _exportOutput},
        {"exportResult", _exportResult}, {"exportLog", _exportLog.right(4000)}};
}

QJsonObject CollisionModel::execute(const QString& method, const QJsonObject& p) {
    if (method == "collision_view") {
        const auto mode = p["mode"].toString();
        gripRequire(QStringList{"off", "vanilla", "generated", "both", "exported"}.contains(mode), "View must be off, vanilla, generated, both or exported");
        gripRequire(mode != "exported" || !_exported.isEmpty() || !_exportOutput.isEmpty(), "Nothing exported for this object yet");
        if (mode == "exported" && _exported.isEmpty()) {
            // Decode the exported NIF's own payloads for an independent check.
            NifModel exported;
            gripRequire(exported.loadFromFile(_exportOutput), "Cannot read the exported NIF");
            for (int b = 0; b < exported.getBlockCount(); ++b) {
                const auto index = exported.getBlockIndex(b);
                if (exported.itemName(index) != "bhkNPCollisionObject") continue;
                const int target = exported.getLink(index, "Target"), data = exported.getLink(index, "Data");
                if (target < 0 || data < 0) continue;
                QString error;
                auto bodies = decodePhysicsSystem(exported.get<QByteArray>(exported.getIndex(exported.getBlockIndex(data), "Binary Data")), error);
                gripRequire(error.isEmpty(), "Exported collision does not decode: " + error);
                const int bodyId = exported.get<int>(index, "Body ID");
                gripRequire(bodyId >= 0 && bodyId < bodies.size(), "Exported collision names a missing body");
                bodies = {bodies[bodyId]};
                const auto name = exported.get<QString>(exported.getBlockIndex(target), "Name");
                int block = -1;
                for (const auto& part : _parts) if (part.node == name) block = part.nodeBlock;
                if (block < 0) for (const auto& body : _vanilla) for (const auto& hull : body.hulls) if (hull.node == name) block = hull.nodeBlock;
                if (block < 0 && name == exported.get<QString>(exported.getBlockIndex(0), "Name")) block = 0;
                gripRequire(block >= 0, "Exported collision node is not in the loaded model: " + name);
                const auto toNode = inverse(restInRoot(block));
                for (auto& body : bodies) { for (auto& hull : body.hulls) { hull.node = name; hull.nodeBlock = block; hull.inNode = compose(toNode, body.pose); } _exported.append(body); }
            }
        }
        _view = mode;
    } else if (method == "collision_part") {
        const auto node = p["node"].toString();
        auto it = std::find_if(_parts.begin(), _parts.end(), [&](const CollisionPart& part) { return part.node == node; });
        gripRequire(it != _parts.end(), "No collision part on node " + node);
        if (p.contains("enabled")) it->enabled = p["enabled"].toBool();
        if (p.contains("layer")) { const int l = p["layer"].toInt(-1); gripRequire(l >= 0 && l < 128, "Layer must be 0-127"); it->layer = l; }
        if (p.contains("mass")) { const double m = p["mass"].toDouble(); gripRequire(std::isfinite(m) && m > 0 && m <= 10000, "Mass must be positive"); it->mass = m; }
        if (p.contains("material")) { const double m = p["material"].toDouble(-1); gripRequire(m >= 0 && m <= 4294967295.0, "Material is a 32-bit hash"); it->material = quint32(m); }
        if (p.contains("shape")) {
            const auto shape = p["shape"].toString();
            gripRequire(it->shapes.contains(shape), "Shape is not in this part");
            it->excluded.removeAll(shape);
            if (!p["include"].toBool(true)) it->excluded.append(shape);
        }
        it->hulls.clear(); it->report = {};
    } else if (method == "collision_settings") {
        if (p.contains("maxPieces")) { const int n = p["maxPieces"].toInt(); gripRequire(n >= 1 && n <= 8, "Pieces per part must be 1-8"); _settings["maxPieces"] = n; }
        for (const char* key : {"concavity", "hullTolerance"})
            if (p.contains(key)) { const double v = p[key].toDouble(); gripRequire(std::isfinite(v) && v >= .05 && v <= 10, "Tolerance must be 0.05-10 game units"); _settings[key] = v; }
    } else if (method == "collision_generate") {
        generate();
    } else if (method == "collision_clear") {
        for (auto& part : _parts) { part.hulls.clear(); part.report = {}; }
        if (_view == "generated") _view = "vanilla";
    } else if (method == "collision_export") {
        startExport(p["output"].toString());
    } else {
        gripRequire(method == "collision", "Unknown collision command: " + method);
    }
    emit changed();
    return state();
}

void CollisionModel::startExport(const QString& requested) {
    gripRequire(!_process, "An export is already running");
    QJsonArray parts;
    for (const auto& part : _parts) {
        if (!part.enabled) continue;
        gripRequire(!part.hulls.isEmpty(), "Generate hulls before exporting (" + part.node + " has none)");
        QJsonArray hulls;
        for (const auto& hull : part.hulls) {
            QJsonArray points;
            for (const auto& p : hull.points) points.append(vectorJson(p));
            hulls.append(QJsonObject{{"points", points}});
        }
        parts.append(QJsonObject{{"node", part.node}, {"layer", part.layer}, {"mass", part.mass}, {"material", double(part.material)}, {"hulls", hulls}});
    }
    gripRequire(!parts.isEmpty(), "Enable at least one collision part");
    QStringList replaced;
    // Enabled parts replace their node's collision; vanilla bodies on other
    // nodes stay as they are.
    for (const auto& part : _parts) if (part.enabled) replaced.append(part.node);
    const auto output = QDir::cleanPath(requested.isEmpty() ? QDir(_root).filePath("exports/collision/" + _model) : requested);
    gripRequire(output.startsWith(QDir(_root).absolutePath() + "/", Qt::CaseInsensitive) && output.endsWith(".nif", Qt::CaseInsensitive), "Export inside Animation Maker as a .nif");
    QDir().mkpath(QFileInfo(output).absolutePath());
    const auto work = QDir(_root).filePath("local/tmp/collision-" + QFileInfo(_asset).completeBaseName());
    QDir(work).removeRecursively();
    QDir().mkpath(work);
    const QJsonObject job{{"source", _asset}, {"output", output}, {"work", work}, {"parts", parts},
        {"removeCollisionOn", QJsonArray::fromStringList(replaced)}, {"havokScale", kHavokScale}};
    const auto jobPath = work + "/job.json";
    QSaveFile file(jobPath);
    const auto bytes = QJsonDocument(job).toJson();
    gripRequire(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(), "Cannot write the export job");
    _process = new QProcess(this);
    _process->setProcessChannelMode(QProcess::MergedChannels);
    _process->setWorkingDirectory(work);
    connect(_process, &QProcess::readyRead, this, [this] { _exportLog += QString::fromUtf8(_process->readAll()); emit changed(); });
    connect(_process, &QProcess::finished, this, [this](int code) { exportFinished(code); });
    connect(_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) exportFinished(-1); });
    _exportOutput = output; _exportLog.clear(); _exportResult = {}; _exported.clear();
    _exportStatus = "Building the NIF: removing old collision, adding hulls, running Elric...";
    const auto python = qEnvironmentVariable("ANIMATION_MAKER_PYTHON", "python");
    _process->start(python, {"-I", QDir(_root).filePath("tools/collision_export.py"), jobPath});
}

void CollisionModel::exportFinished(int code) {
    if (!_process) return;
    _exportLog += QString::fromUtf8(_process->readAll());
    _process->deleteLater();
    _process = nullptr;
    const auto lines = _exportLog.trimmed().split('\n');
    QJsonParseError error;
    const auto result = QJsonDocument::fromJson(lines.value(lines.size() - 1).toUtf8(), &error).object();
    if (code == 0 && error.error == QJsonParseError::NoError && result["ok"].toBool()) {
        _exportResult = result;
        _exportStatus = "Exported " + _exportOutput;
        if (_view == "generated" || _view == "both") _view = "generated";
    } else {
        _exportResult = result;
        _exportStatus = code == -1 ? "Python did not start; set ANIMATION_MAKER_PYTHON to a Python with nif_mcp's requirements"
                                   : "Export failed: " + result["error"].toString(lines.value(lines.size() - 1));
    }
    emit changed();
}
}
