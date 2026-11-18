// ROCK Interactive Objects' headers first: plain C++ that must not see Qt's
// keyword macros.
#include "mechanism/DoorDynamics.h"

#include "PhysicsTest.h"
#include "Collision.h"
#include "InteractionLibrary.h"
#include <QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace animationmaker {
namespace {
namespace rio = rock_interactive_objects;
namespace dyn = rio::world::dynamics;
namespace mech = rio::mechanism;
using Vec3 = mech::Vec3;
using Frame = rio::cryo::Frame;

constexpr int kSamples = 81;
// Palm-sized fake hand, game units.
constexpr double kHandRadius = 4.5;
// WorldInteractionRuntime lets go of a grip farther than this from the hand.
constexpr double kLetGo = 40;

Vec3 vec(QVector3D v) { return {v.x(), v.y(), v.z()}; }
QVector3D qvec(Vec3 v) { return QVector3D(float(v.x), float(v.y), float(v.z)); }
Frame frame(const GripFrame& g) {
    return {vec(g.position), mech::Quat{g.rotation.scalar(), g.rotation.x(), g.rotation.y(), g.rotation.z()}, g.scale};
}
// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5).
Vec3 closestOnTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = mech::dot(ab, ap), d2 = mech::dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Vec3 bp = p - b;
    const double d3 = mech::dot(ab, bp), d4 = mech::dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = p - c;
    const double d5 = mech::dot(ab, cp), d6 = mech::dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double sum = va + vb + vc;
    if (!(sum > 1e-12)) return a;
    return a + ab * (vb / sum) + ac * (vc / sum);
}
}

struct PhysicsTest::Impl {
    struct Hull { int block{-1}; int leaf{}; std::vector<Vec3> points; std::vector<std::array<int, 3>> triangles; };
    struct Touch { bool on{}; int block{-1}; Vec3 outwardInNode{}; };
    enum class Hold { None, Handle, Surface };

    InteractionLibrary* library;
    CollisionModel* collision;
    bool active{};
    Tool tool{Tool::Grab};
    // Owned storage behind the profile's spans; rebuilt only in start().
    std::vector<Frame> contactFrames;
    std::vector<std::vector<Frame>> siteFrames;
    std::vector<rio::world::GrabSite> sites;
    std::vector<rio::world::Leaf> leaves;
    rio::world::Profile profile;
    double acquire{14};
    QHash<int, std::vector<Frame>> nodeFrames;
    std::vector<Hull> hulls;
    std::array<double, rio::world::kMaxLeaves> progress{}, velocity{};
    std::array<int, rio::world::kMaxLeaves> settle{};
    std::array<Touch, rio::world::kMaxLeaves> touch{};
    Hold hold{Hold::None};
    int site{-1}, heldBlock{-1};
    std::size_t heldLeaf{};
    Vec3 heldLocal{}, offset{}, target{}, previousTarget{};
    bool targetValid{};
    int direction{};
    bool pushing{}, sphereValid{}, touching{};
    Vec3 sphere{}, previousSphere{};
    QString message;
    // Frame timing, so a slow viewport shows up instead of passing for heavy physics.
    double realSeconds{}, simulatedSeconds{};
    int frames{};
    // Hand positions at the end of the previous frame: sub-frames move the
    // hand smoothly from there instead of jumping on the first one.
    Vec3 frameTarget{}, frameSphere{};
    bool frameValid{};

    Impl(InteractionLibrary* l, CollisionModel* c) : library(l), collision(c) {}
    const std::vector<Frame>& framesOf(int block) {
        auto it = nodeFrames.find(block);
        if (it == nodeFrames.end()) {
            std::vector<Frame> frames;
            frames.reserve(kSamples);
            for (int i = 0; i < kSamples; ++i) frames.push_back(frame(library->blockAt(block, double(i) / (kSamples - 1))));
            it = nodeFrames.insert(block, std::move(frames));
        }
        return it.value();
    }
    Vec3 toRoot(QVector3D world) const { return vec(inverse(library->rootWorld()).point(world)); }
    QVector3D toWorld(Vec3 root) const { return library->rootWorld().point(qvec(root)); }
    std::size_t leafOfBlock(int block) const {
        const auto track = library->trackAbove(block);
        const int leaf = track.isEmpty() ? 0 : library->trackLeaf(track);
        return std::size_t(std::clamp(leaf, 0, int(rio::world::kMaxLeaves) - 1));
    }
    void release(const QString& why) {
        hold = Hold::None;
        site = heldBlock = -1;
        targetValid = false;
        message = why;
    }
    // Inertia of a leaf: a mass at its reference handle, |dC/dp|^2
    // (WorldInteractionRuntime inertiaOf).
    double inertiaOf(std::size_t leaf, double fallback) const {
        const auto info = rio::world::leaf(profile, leaf);
        Vec3 j{};
        if (info.referenceSite >= 0 && std::size_t(info.referenceSite) < sites.size()) {
            const auto held = rio::world::atSite(profile, std::size_t(info.referenceSite));
            j = dyn::jacobian(held.contactFrames, held.contact, progress[leaf]);
        } else if (profile.leaves.empty()) j = dyn::jacobian(profile.contactFrames, profile.contact, progress[leaf]);
        else return fallback;
        const double value = mech::lengthSquared(j);
        return value > 1 ? value : fallback;
    }
};

PhysicsTest::PhysicsTest(InteractionLibrary* library, CollisionModel* collision) : _impl(std::make_unique<Impl>(library, collision)) {}
PhysicsTest::~PhysicsTest() = default;
bool PhysicsTest::active() const { return _impl->active; }
PhysicsTest::Tool PhysicsTest::tool() const { return _impl->tool; }
bool PhysicsTest::holding() const { return _impl->hold != Impl::Hold::None || _impl->pushing; }

void PhysicsTest::start() {
    auto& m = *_impl;
    auto* library = m.library;
    gripRequire(library->hasSelection(), "Choose an interactive object first");
    const auto& p = library->selected();
    gripRequire(p["special"].toString().isEmpty(), "This object has its own lever test");
    gripRequire(p["kind"].toString() == "Grab", "The physics test covers grabbed doors, lids and panels; this object is pressed");
    gripRequire(!library->movingParts().isEmpty(), "This interaction has no moving parts");
    const auto contactFrames = p["contactFrames"].toArray();
    gripRequire(contactFrames.size() >= 2, "This interaction has no authored motion");

    m = Impl(library, m.collision);
    for (const auto& f : contactFrames) m.contactFrames.push_back(frame(readFrameJson(f.toObject())));
    for (const auto& value : p["leaves"].toArray()) {
        const auto l = value.toObject();
        if (m.leaves.size() < rio::world::kMaxLeaves) m.leaves.push_back({l["start"].toDouble(), l["latched"].toBool(true), l["referenceSite"].toInt(-1)});
    }
    // Sites: the profile's, then the Maker's own grab points (what the game
    // gets once they are imported). Frames are filled before any span is
    // taken, so the spans stay valid.
    struct Pending { Vec3 contact; double startingEnd; std::uint8_t leaf; int frames; };
    std::vector<Pending> pending;
    for (const auto& value : p["grabSites"].toArray()) {
        const auto s = value.toObject();
        int frames = -1;
        if (s["frames"].toArray().size() >= 2) {
            std::vector<Frame> own;
            for (const auto& f : s["frames"].toArray()) own.push_back(frame(readFrameJson(f.toObject())));
            m.siteFrames.push_back(std::move(own));
            frames = int(m.siteFrames.size() - 1);
        }
        pending.push_back({vec(readVector(s["contact"])), s["startingEnd"].toDouble(p["startingEnd"].toDouble(0)), std::uint8_t(std::clamp(s["leaf"].toInt(0), 0, int(rio::world::kMaxLeaves) - 1)), frames});
    }
    for (const auto& value : library->grabState()["points"].toArray()) {
        const auto g = value.toObject();
        const int block = library->block(g["part"].toString());
        if (block < 0) continue;
        m.siteFrames.push_back(m.framesOf(block));
        const auto& frames = m.siteFrames.back();
        const auto contact = vec(readVector(g["contact"]));
        // Progress at which the point starts to move (fit_door_grips.py).
        double extent = 0, startingEnd = 0;
        const auto first = rio::cryo::point(frames.front(), contact);
        for (const auto& f : frames) extent = std::max(extent, mech::length(rio::cryo::point(f, contact) - first));
        for (int i = 0; i + 1 < kSamples; ++i) if (mech::length(rio::cryo::point(frames[i], contact) - first) > extent * .005) { startingEnd = double(i) / (kSamples - 1); break; }
        pending.push_back({contact, startingEnd, std::uint8_t(m.leafOfBlock(block)), int(m.siteFrames.size() - 1)});
    }
    for (const auto& s : pending) {
        rio::world::GrabSite site{};
        site.contact = s.contact;
        site.startingEnd = s.startingEnd;
        site.leaf = s.leaf;
        if (s.frames >= 0) site.frames = m.siteFrames[std::size_t(s.frames)];
        m.sites.push_back(site);
    }
    auto& profile = m.profile;
    profile.kind = rio::world::Kind::Grab;
    profile.contactFrames = m.contactFrames;
    profile.contact = vec(readVector(p["contact"]));
    profile.sourceDuration = std::max(p["sourceDuration"].toDouble(1), .05);
    profile.settlingStart = p["settlingStart"].toDouble(1);
    profile.startingEnd = p["startingEnd"].toDouble(0);
    profile.grabSites = m.sites;
    profile.leaves = m.leaves;
    m.acquire = std::clamp(p["radius"].toDouble(14), 4., 20.);

    for (const auto& h : m.collision->contactHulls()) {
        if (library->trackAbove(h.nodeBlock).isEmpty()) continue; // Fixed frame: nothing to push.
        Impl::Hull hull;
        hull.block = h.nodeBlock;
        hull.leaf = int(m.leafOfBlock(h.nodeBlock));
        for (const auto& point : h.points) hull.points.push_back(vec(point));
        for (const auto& face : h.faces)
            for (int i = 1; i + 1 < face.size(); ++i)
                if (face[0] < h.points.size() && face[i] < h.points.size() && face[i + 1] < h.points.size()) hull.triangles.push_back({face[0], face[i], face[i + 1]});
        if (!hull.triangles.empty()) m.hulls.push_back(std::move(hull));
    }
    for (std::size_t l = 0; l < rio::world::kMaxLeaves; ++l) m.progress[l] = library->leafProgress(int(l));
    m.active = true;
    m.message = m.hulls.empty() ? QString("The moving parts have no collision, so the push hand touches nothing. Generate collision in step 4.") : QString();
    library->setLeafProgress(m.progress);
}
void PhysicsTest::stop() {
    end();
    _impl->active = false;
}
void PhysicsTest::reset(double value) {
    auto& m = *_impl;
    gripRequire(m.active, "Start the physics test first");
    gripRequire(std::isfinite(value) && value >= 0 && value <= 1, "Progress must be between 0 and 1");
    end();
    m.progress.fill(value);
    m.velocity.fill(0);
    m.settle.fill(0);
    m.message.clear();
    m.library->setLeafProgress(m.progress);
}
void PhysicsTest::setTool(Tool tool) {
    end();
    _impl->tool = tool;
}
void PhysicsTest::begin(QVector3D point, QVector3D normal, int block) {
    auto& m = *_impl;
    gripRequire(m.active, "Start the physics test first");
    end();
    m.frameValid = false;
    const auto at = m.toRoot(point);
    m.message.clear();
    if (m.tool == Tool::Push) {
        auto n = inverse(m.library->rootWorld()).rotation.rotatedVector(normal);
        gripRequire(n.length() > 1e-6f, "The surface has no direction");
        // The hand starts just touching the surface it was put on.
        m.sphere = at + vec(n.normalized()) * kHandRadius;
        m.sphereValid = false;
        m.pushing = true;
        m.touch = {};
        return;
    }
    int best = -1;
    double nearest = m.acquire;
    for (std::size_t s = 0; s < m.sites.size(); ++s) {
        const double d = mech::length(rio::world::contact(rio::world::atSite(m.profile, s), m.progress[m.sites[s].leaf]) - at);
        if (d < nearest) { nearest = d; best = int(s); }
    }
    if (best >= 0) {
        m.hold = Impl::Hold::Handle;
        m.site = best;
        m.heldLeaf = m.sites[std::size_t(best)].leaf;
        m.offset = at - rio::world::contact(rio::world::atSite(m.profile, std::size_t(best)), m.progress[m.heldLeaf]);
    } else {
        gripRequire(!m.library->trackAbove(block).isEmpty(), "That part does not move. Grab a moving part.");
        const auto leaf = m.leafOfBlock(block);
        gripRequire(rio::world::leafFree(m.profile, leaf, m.progress[leaf]), "Latched: grab the handle first (the green or diamond markers). The rest of the door moves once it is unlatched.");
        m.hold = Impl::Hold::Surface;
        m.heldBlock = block;
        m.heldLeaf = leaf;
        m.heldLocal = rio::cryo::localPoint(rio::world::sample(m.framesOf(block), m.progress[leaf]), at);
        m.offset = {};
    }
    m.target = at;
    m.targetValid = false;
    m.direction = 0;
}
void PhysicsTest::move(QVector3D world) {
    auto& m = *_impl;
    if (m.pushing) m.sphere = m.toRoot(world);
    else if (m.hold != Impl::Hold::None) m.target = m.toRoot(world);
}
void PhysicsTest::end() {
    auto& m = *_impl;
    if (m.hold != Impl::Hold::None) m.release({});
    m.pushing = m.touching = false;
    m.touch = {};
}

bool PhysicsTest::step(double seconds) {
    auto& m = *_impl;
    if (!m.active) return false;
    // Real elapsed time, integrated in chunks the hand input can follow.
    // Beyond a quarter second (a stalled frame) the rest is dropped.
    const double elapsed = std::clamp(seconds, 0., .25);
    m.realSeconds += std::max(seconds, 0.);
    m.simulatedSeconds += elapsed;
    ++m.frames;
    bool moving = m.hold != Impl::Hold::None || m.pushing;
    const Vec3 targetEnd = m.target, sphereEnd = m.sphere;
    const Vec3 targetStart = m.frameValid ? m.frameTarget : targetEnd, sphereStart = m.frameValid ? m.frameSphere : sphereEnd;
    const int chunks = int(std::ceil(elapsed * 60 - 1e-9));
    for (int k = 1; k <= chunks; ++k) {
        const double f = double(k) / chunks;
        m.target = targetStart + (targetEnd - targetStart) * f;
        m.sphere = sphereStart + (sphereEnd - sphereStart) * f;
        moving |= advanceFrame(elapsed / chunks);
    }
    m.target = m.frameTarget = targetEnd;
    m.sphere = m.frameSphere = sphereEnd;
    m.frameValid = m.hold != Impl::Hold::None || m.pushing;
    m.library->setLeafProgress(m.progress);
    return moving;
}

bool PhysicsTest::advanceFrame(double dt) {
    auto& m = *_impl;
    const auto& p = m.profile;
    const std::size_t count = rio::world::leafCount(p);
    std::array<dyn::Load, rio::world::kMaxLeaves> loads{};
    std::array<bool, rio::world::kMaxLeaves> kinematic{};
    std::array<double, rio::world::kMaxLeaves> fallback{};

    if (m.hold != Impl::Hold::None) {
        const auto aim = m.target - m.offset;
        const Vec3 aimVelocity = m.targetValid && dt > 0 ? (aim - m.previousTarget) / dt : Vec3{};
        m.previousTarget = aim;
        m.targetValid = true;
        const auto l = m.heldLeaf;
        if (m.hold == Impl::Hold::Handle) {
            const auto held = rio::world::atSite(p, std::size_t(m.site));
            const auto contact = rio::world::contact(held, m.progress[l]);
            const auto info = rio::world::leaf(p, l);
            if (mech::length(aim - contact) > kLetGo) m.release("The hand let go: it went more than 40 units from the grip, as in the game.");
            else if (info.latched && m.progress[l] <= info.start + 1e-4) {
                // Handle/latch phase: the handle follows the hand along its path.
                m.progress[l] = rio::world::drive(held, m.progress[l], aim - contact, dt, m.direction);
                m.velocity[l] = 0;
                kinematic[l] = true;
                m.targetValid = false;
            } else {
                const auto j = dyn::jacobian(held.contactFrames, held.contact, m.progress[l]);
                fallback[l] = std::max(1., mech::lengthSquared(j));
                dyn::addGrab(loads[l], dyn::kDoor, contact, j, aim, aimVelocity, m.velocity[l], m.inertiaOf(l, fallback[l]));
            }
        } else {
            const auto& frames = m.framesOf(m.heldBlock);
            const auto held = rio::cryo::point(rio::world::sample(frames, m.progress[l]), m.heldLocal);
            if (mech::length(aim - held) > kLetGo) m.release("The hand let go: it went more than 40 units from the grip, as in the game.");
            else {
                const auto j = dyn::jacobian(frames, m.heldLocal, m.progress[l]);
                fallback[l] = std::max(1., mech::lengthSquared(j));
                dyn::addGrab(loads[l], dyn::kDoor, held, j, aim, aimVelocity, m.velocity[l], m.inertiaOf(l, fallback[l]));
            }
        }
    }

    m.touching = false;
    if (m.pushing) {
        const Vec3 sphereVelocity = m.sphereValid && dt > 0 ? (m.sphere - m.previousSphere) / dt : Vec3{};
        m.previousSphere = m.sphere;
        m.sphereValid = true;
        struct Nearest { double distance{1e30}; Vec3 point{}; int block{-1}; };
        std::array<Nearest, rio::world::kMaxLeaves> nearest{};
        for (const auto& hull : m.hulls) {
            const auto l = std::size_t(hull.leaf);
            if (!rio::world::leafFree(p, l, m.progress[l])) continue;
            const auto node = rio::world::sample(m.framesOf(hull.block), m.progress[l]);
            std::vector<Vec3> points;
            points.reserve(hull.points.size());
            for (const auto& point : hull.points) points.push_back(rio::cryo::point(node, point));
            for (const auto& t : hull.triangles) {
                const auto q = closestOnTriangle(m.sphere, points[std::size_t(t[0])], points[std::size_t(t[1])], points[std::size_t(t[2])]);
                const double d = mech::length(m.sphere - q);
                if (d < nearest[l].distance) nearest[l] = {d, q, hull.block};
            }
        }
        for (std::size_t l = 0; l < count; ++l) {
            auto& touch = m.touch[l];
            const auto& n = nearest[l];
            if (n.block < 0 || n.distance > kHandRadius + 2) { touch = {}; continue; }
            // The push side is fixed at first touch and rides the leaf, so a
            // hand that goes through a thin panel keeps pushing the same way.
            Vec3 outward{};
            if (!touch.on) {
                Vec3 away = m.sphere - n.point, unit;
                if (!mech::tryNormalize(away, unit)) continue;
                const auto node = rio::world::sample(m.framesOf(n.block), m.progress[l]);
                touch = {true, n.block, mech::rotateVector(mech::conjugate(node.rotation), unit)};
                outward = unit;
            } else outward = mech::rotateVector(rio::world::sample(m.framesOf(touch.block), m.progress[l]).rotation, touch.outwardInNode);
            const double depth = kHandRadius - mech::dot(m.sphere - n.point, outward);
            if (depth <= 0) continue;
            m.touching = true;
            const auto node = rio::world::sample(m.framesOf(n.block), m.progress[l]);
            const auto j = dyn::jacobian(m.framesOf(n.block), rio::cryo::localPoint(node, n.point), m.progress[l]);
            const double closing = mech::dot(sphereVelocity - j * m.velocity[l], outward * -1);
            if (fallback[l] <= 0) fallback[l] = std::max(1., mech::lengthSquared(j));
            dyn::addContact(loads[l], dyn::kDoor, j, outward * -1, depth, closing, m.inertiaOf(l, fallback[l]));
        }
    }

    // Leaf integration, as WorldInteractionRuntime does it.
    const double high = p.settlingStart > 0 && p.settlingStart < 1 ? p.settlingStart : 1.;
    bool moving = m.hold != Impl::Hold::None || m.pushing;
    for (std::size_t l = 0; l < count; ++l) {
        const auto info = rio::world::leaf(p, l);
        auto& progress = m.progress[l];
        auto& velocity = m.velocity[l];
        const auto& load = loads[l];
        if (kinematic[l]) { m.settle[l] = 0; moving = true; continue; }
        if (load.driven) m.settle[l] = 0;
        if (m.settle[l]) {
            // Latch/handle return or end phase at source speed.
            const double before = progress;
            progress = std::clamp(progress + m.settle[l] * dt / std::max(p.sourceDuration, .05), 0., 1.);
            velocity = 0;
            moving = true;
            if (progress <= 0 || progress >= 1 || progress == before) m.settle[l] = 0;
            continue;
        }
        if (!load.driven && std::abs(velocity) < 1e-6) continue;
        if (progress < info.start) {
            if (!load.driven || load.generalized <= 0) { velocity = 0; continue; }
            progress = info.start;
        }
        const double before = velocity;
        dyn::State state{progress, velocity};
        const auto r = dyn::advance(state, load, dyn::kDoor, m.inertiaOf(l, fallback[l] > 0 ? fallback[l] : 1.), info.start, high, dt);
        progress = state.progress;
        velocity = state.velocity;
        moving = true;
        const bool handleHeld = m.hold == Impl::Hold::Handle && m.heldLeaf == l;
        if (r.hitLow && before <= 0 && !handleHeld) {
            if (m.hold == Impl::Hold::Surface && m.heldLeaf == l) m.release("The leaf closed, so the grip let go, as in the game.");
            if (info.start > 0) m.settle[l] = -1;
        }
        if (r.hitHigh && high < 1) m.settle[l] = 1;
    }
    return moving;
}

QJsonObject PhysicsTest::state() const {
    const auto& m = *_impl;
    QJsonArray leaves;
    if (m.active)
        for (std::size_t l = 0; l < rio::world::leafCount(m.profile); ++l) {
            const auto info = rio::world::leaf(m.profile, l);
            leaves.append(QJsonObject{{"progress", m.progress[l]}, {"velocity", m.velocity[l]}, {"start", info.start}, {"latched", info.latched},
                {"free", rio::world::leafFree(m.profile, l, m.progress[l])}, {"settling", m.settle[l]}});
        }
    return {{"active", m.active}, {"tool", m.tool == Tool::Push ? "push" : "grab"},
        {"holding", m.hold == Impl::Hold::Handle ? "handle" : m.hold == Impl::Hold::Surface ? "surface" : "none"},
        {"pushing", m.pushing}, {"touching", m.touching}, {"message", m.message}, {"leaves", leaves},
        {"hulls", int(m.hulls.size())}, {"sites", int(m.sites.size())}, {"handRadius", kHandRadius},
        {"frames", m.frames}, {"realSeconds", m.realSeconds}, {"simulatedSeconds", m.simulatedSeconds}};
}
PhysicsTest::Overlay PhysicsTest::overlay() const {
    auto& m = *_impl;
    Overlay o;
    if (!m.active) return o;
    o.message = m.message;
    const float scale = m.library->rootWorld().scale;
    if (m.pushing) {
        o.push = true;
        o.touching = m.touching;
        o.sphere = m.toWorld(m.sphere);
        o.radius = float(kHandRadius) * scale;
    }
    if (m.hold != Impl::Hold::None) {
        o.grab = true;
        o.target = m.toWorld(m.target - m.offset);
        const auto l = m.heldLeaf;
        o.held = m.hold == Impl::Hold::Handle ? m.toWorld(rio::world::contact(rio::world::atSite(m.profile, std::size_t(m.site)), m.progress[l]))
                                              : m.toWorld(rio::cryo::point(rio::world::sample(m.framesOf(m.heldBlock), m.progress[l]), m.heldLocal));
    }
    return o;
}
}
