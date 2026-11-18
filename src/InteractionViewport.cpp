#include "InteractionViewport.h"
#include "AnimationDocument.h"
#include "Collision.h"
#include "InteractionDocument.h"
#include "InteractionLibrary.h"
#include "PhysicsTest.h"
#include "StudioWindow.h"
#include "glview.h"
#include "gl/glshape.h"
#include <QKeyEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QOpenGLPaintDevice>
#include <QPainter>
#include <QPolygonF>
#include <QWheelEvent>
#include <QStatusBar>
#include <cmath>
#include <limits>

namespace animationmaker {
namespace {
QVector3D qt(Vector3 p) { return {p[0], p[1], p[2]}; }
float hitTriangle(const GripRay& ray, QVector3D a, QVector3D b, QVector3D c) {
    auto ab = b - a, ac = c - a, h = QVector3D::crossProduct(ray.direction, ac);
    float det = QVector3D::dotProduct(ab, h);
    if (std::abs(det) < 1e-7f) return -1;
    auto s = ray.origin - a;
    float u = QVector3D::dotProduct(s, h) / det;
    if (u < 0 || u > 1) return -1;
    auto q = QVector3D::crossProduct(s, ab);
    float v = QVector3D::dotProduct(ray.direction, q) / det;
    if (v < 0 || u + v > 1) return -1;
    float t = QVector3D::dotProduct(ac, q) / det;
    return t > 0 ? t : -1;
}
void banner(QPainter& painter, const QString& title, const QString& detail) {
    const QFontMetrics metrics(painter.font());
    auto lines = detail.split('\n', Qt::SkipEmptyParts);
    double width = metrics.horizontalAdvance(title);
    for (const auto& line : lines) width = std::max<double>(width, metrics.horizontalAdvance(line));
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(14, 24, 30, 225));
    painter.drawRoundedRect(QRectF(16, 16, width + 28, 34 + 22 * lines.size()), 7, 7);
    painter.setPen(QColor("#dcf7ef"));
    painter.drawText(QPointF(30, 38), title);
    painter.setPen(QColor("#94b7c1"));
    for (int i = 0; i < lines.size(); ++i) painter.drawText(QPointF(30, 60 + 22 * i), lines[i]);
}
double segmentDistance(QPointF p, QPointF a, QPointF b) {
    const QPointF ab = b - a;
    const double length = QPointF::dotProduct(ab, ab);
    const double t = length > 1e-9 ? std::clamp(QPointF::dotProduct(p - a, ab) / length, 0., 1.) : 0.;
    return QLineF(p, a + ab * t).length();
}
// Parameter on the line origin + axis*t closest to the pointer ray.
bool closestParam(const GripRay& ray, QVector3D origin, QVector3D axis, float& t) {
    const auto w = origin - ray.origin;
    const float b = QVector3D::dotProduct(axis, ray.direction), c = QVector3D::dotProduct(ray.direction, ray.direction);
    const float a = QVector3D::dotProduct(axis, axis), denominator = a * c - b * b;
    if (denominator < 1e-4f) return false;
    t = (b * QVector3D::dotProduct(ray.direction, w) - c * QVector3D::dotProduct(axis, w)) / denominator;
    return std::isfinite(t);
}
// A unit vector perpendicular to n, and the third axis.
void basis(QVector3D n, QVector3D& u, QVector3D& v) {
    u = QVector3D::crossProduct(n, std::abs(n.z()) < .9f ? QVector3D(0, 0, 1) : QVector3D(1, 0, 0)).normalized();
    v = QVector3D::crossProduct(n, u).normalized();
}
const QColor kAxisColors[3] = {QColor(240, 96, 96), QColor(108, 214, 120), QColor(96, 150, 250)};
const char* kRingNames[3] = {"roll", "turn", "tilt"};
}

InteractionViewport::InteractionViewport(StudioWindow* w, AnimationDocument* d) : QObject(w), _window(w), _document(d), _view(w->getGLView()) {
    _view->installEventFilter(this);
    connect(_view, &GLView::paintUpdate, this, [this] { paint(); });
    connect(d, &AnimationDocument::changed, this, [this] {
        const bool placing = _document->library()->hasSelection() && _document->library()->placing();
        _view->setCursor(_document->interaction()->picking() || placing ? Qt::CrossCursor : _document->interaction()->held() ? Qt::ClosedHandCursor : Qt::ArrowCursor);
        _view->update();
    });
}

bool InteractionViewport::command(const QString& name, const QJsonObject& p) {
    try { _document->execute({{"method", name}, {"params", p}}); return true; }
    catch (const std::exception& e) { _window->statusBar()->showMessage(QString::fromUtf8(e.what()), 8000); return false; }
}

bool InteractionViewport::gizmoShape(GizmoShape& g) const {
    auto* library = _document->library();
    if (!library->hasSelection() || !_document->showGrabPoints() || library->placing() || _document->physics()->active()) return false;
    const auto gizmo = library->grabGizmo();
    if (!gizmo) return false;
    const auto camera = _view->animationWorldToClip();
    const QSizeF size(_view->width(), _view->height());
    QPointF c;
    GripRay r0, r1;
    QVector3D p1;
    if (!screenPoint(camera, size, gizmo->contact, c) || !pointerRay(camera, size, c, r0) || !pointerRay(camera, size, c + QPointF(1, 0), r1)
        || !planePoint(r1, gizmo->contact, r0.direction, p1)) return false;
    // Handles keep a constant screen size at any zoom.
    const float perPixel = (p1 - gizmo->contact).length();
    if (!(perPixel > 0) || !std::isfinite(perPixel)) return false;
    g.contact = gizmo->contact;
    g.arrow = perPixel * 78;
    g.ring = perPixel * 56;
    const QVector3D unit[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int i = 0; i < 3; ++i) { g.axes[i] = unit[i]; g.rings[i] = gizmo->wrist.rotatedVector(unit[i]).normalized(); }
    return true;
}

InteractionViewport::Handle InteractionViewport::gizmoHit(QPointF pointer, int& axis) const {
    GizmoShape g;
    if (!gizmoShape(g)) return Handle::None;
    const auto camera = _view->animationWorldToClip();
    const QSizeF size(_view->width(), _view->height());
    QPointF c;
    if (!screenPoint(camera, size, g.contact, c)) return Handle::None;
    if (QLineF(pointer, c).length() <= 11) return Handle::Surface;
    Handle best = Handle::None;
    double nearest = 7;
    for (int i = 0; i < 3; ++i) {
        QPointF end;
        if (!screenPoint(camera, size, g.contact + g.axes[i] * g.arrow, end)) continue;
        const QPointF dir = end - c;
        const double length = std::hypot(dir.x(), dir.y());
        if (length < 18) continue; // Pointing at the viewer: not draggable.
        const double d = segmentDistance(pointer, c + dir * (14 / length), end);
        if (d < nearest) { nearest = d; best = Handle::Axis; axis = i; }
    }
    for (int i = 0; i < 3; ++i) {
        QVector3D u, v;
        basis(g.rings[i], u, v);
        QPointF previous;
        bool havePrevious = false;
        for (int k = 0; k <= 48; ++k) {
            const float t = float(k) / 48 * 6.2831853f;
            QPointF q;
            if (!screenPoint(camera, size, g.contact + (u * std::cos(t) + v * std::sin(t)) * g.ring, q)) { havePrevious = false; continue; }
            if (havePrevious) {
                const double d = segmentDistance(pointer, previous, q);
                if (d < nearest) { nearest = d; best = Handle::Ring; axis = i; }
            }
            previous = q;
            havePrevious = true;
        }
    }
    return best;
}

bool InteractionViewport::gizmoEvent(QEvent* event) {
    const auto camera = _view->animationWorldToClip();
    const QSizeF size(_view->width(), _view->height());
    if (event->type() == QEvent::MouseButtonPress) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (e->button() != Qt::LeftButton) return false;
        int axis = -1;
        const auto handle = gizmoHit(e->position(), axis);
        GizmoShape g;
        if (handle == Handle::None || !gizmoShape(g)) return false;
        _drag = handle;
        _dragAxis = axis;
        _lastMouse = e->position();
        GripRay ray;
        pointerRay(camera, size, e->position(), ray);
        _dragPlane = g.contact;
        if (handle == Handle::Axis) {
            _dragVector = g.axes[axis];
            if (!closestParam(ray, g.contact, _dragVector, _dragParam)) _dragParam = 0;
        } else if (handle == Handle::Ring) {
            _dragVector = g.rings[axis];
            QVector3D hit;
            _dragParam = planePoint(ray, g.contact, _dragVector, hit) ? 1.f : 0.f;
            if (_dragParam > 0) _dragPlane = hit - g.contact;
        }
        return true;
    }
    if (_drag == Handle::None) return false;
    if (event->type() == QEvent::MouseMove) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (!(e->buttons() & Qt::LeftButton)) { _drag = Handle::None; command("library_grab_commit"); return true; }
        GripRay ray;
        if (!pointerRay(camera, size, e->position(), ray)) return true;
        if (_drag == Handle::Surface) {
            QVector3D hit, normal, direction;
            int block;
            if (surface(e->position(), hit, block, &normal, &direction))
                command("library_grab_gizmo", {{"mode", "surface"}, {"point", vectorJson(hit)}, {"normal", vectorJson(normal)}, {"direction", vectorJson(direction)}, {"block", block}});
        } else if (_drag == Handle::Axis) {
            float t;
            if (closestParam(ray, _dragPlane, _dragVector, t) && std::abs(t - _dragParam) > 1e-5f) {
                command("library_grab_gizmo", {{"mode", "translate"}, {"delta", vectorJson(_dragVector * (t - _dragParam))}});
                _dragParam = t;
            }
        } else if (_drag == Handle::Ring) {
            const auto gizmo = _document->library()->grabGizmo();
            if (!gizmo) return true;
            QVector3D hit;
            float degrees = 0;
            if (std::abs(QVector3D::dotProduct(ray.direction.normalized(), _dragVector)) > .12f && planePoint(ray, gizmo->contact, _dragVector, hit) && _dragParam > 0) {
                const auto a = _dragPlane, b = hit - gizmo->contact;
                if (a.length() > 1e-5f && b.length() > 1e-5f) {
                    degrees = float(std::atan2(QVector3D::dotProduct(_dragVector, QVector3D::crossProduct(a, b)), QVector3D::dotProduct(a, b)) * 180 / 3.14159265358979);
                    _dragPlane = b;
                }
            } else {
                // Ring seen edge-on: horizontal mouse travel turns it.
                degrees = float(e->position().x() - _lastMouse.x()) * .6f;
                if (planePoint(ray, gizmo->contact, _dragVector, hit)) { _dragPlane = hit - gizmo->contact; _dragParam = 1; }
            }
            if (std::abs(degrees) > 1e-3f) command("library_grab_gizmo", {{"mode", "rotate"}, {"axis", vectorJson(_dragVector)}, {"degrees", degrees}});
        }
        _lastMouse = e->position();
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        _drag = Handle::None;
        command("library_grab_commit");
        return true;
    }
    return event->type() == QEvent::Wheel ? false : event->type() == QEvent::MouseButtonPress;
}

void InteractionViewport::paintGizmo(QPainter& painter) {
    GizmoShape g;
    if (!gizmoShape(g)) return;
    const auto camera = _view->animationWorldToClip();
    const QSizeF size(_view->width(), _view->height());
    QPointF c;
    if (!screenPoint(camera, size, g.contact, c)) return;
    for (int i = 0; i < 3; ++i) {
        QVector3D u, v;
        basis(g.rings[i], u, v);
        const bool active = _drag == Handle::Ring && _dragAxis == i;
        QPolygonF ring;
        QPointF top(0, 1e9);
        for (int k = 0; k <= 64; ++k) {
            const float t = float(k) / 64 * 6.2831853f;
            QPointF q;
            if (!screenPoint(camera, size, g.contact + (u * std::cos(t) + v * std::sin(t)) * g.ring, q)) continue;
            ring.append(q);
            if (q.y() < top.y()) top = q;
        }
        QColor color = kAxisColors[i];
        color.setAlpha(active ? 255 : 200);
        painter.setPen(QPen(color, active ? 3.5 : 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolyline(ring);
        painter.drawText(top + QPointF(4, -4), kRingNames[i]);
    }
    for (int i = 0; i < 3; ++i) {
        QPointF end;
        if (!screenPoint(camera, size, g.contact + g.axes[i] * g.arrow, end)) continue;
        const QPointF dir = end - c;
        const double length = std::hypot(dir.x(), dir.y());
        if (length < 18) continue;
        const QPointF unit = dir / length, side(-unit.y(), unit.x());
        const bool active = _drag == Handle::Axis && _dragAxis == i;
        painter.setPen(QPen(kAxisColors[i], active ? 4 : 2.5));
        painter.drawLine(c + unit * 14, end - unit * 8);
        painter.setPen(Qt::NoPen);
        painter.setBrush(kAxisColors[i]);
        painter.drawPolygon(QPolygonF({end, end - unit * 12 + side * 6, end - unit * 12 - side * 6}));
    }
    painter.setPen(QPen(QColor(20, 30, 36), 2));
    painter.setBrush(_drag == Handle::Surface ? QColor("#ffffff") : QColor(235, 240, 242, 230));
    painter.drawEllipse(c, 7, 7);
}

bool InteractionViewport::physicsEvent(QEvent* event) {
    auto* physics = _document->physics();
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape && _physicsDrag) {
        _physicsDrag = false;
        command("physics_end");
        return true;
    }
    if (event->type() == QEvent::MouseButtonPress) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (e->button() != Qt::LeftButton) return false;
        QVector3D hit, normal, direction;
        int block;
        // Fixed geometry and empty space keep camera navigation.
        if (!surface(e->position(), hit, block, &normal, &direction) || _document->library()->trackAbove(block).isEmpty()) return false;
        normal.normalize();
        if (QVector3D::dotProduct(normal, direction) > 0) normal = -normal;
        if (!command("physics_begin", {{"point", vectorJson(hit)}, {"normal", vectorJson(normal)}, {"block", block}})) return true;
        _physicsDrag = true;
        _dragCamera = _view->animationWorldToClip();
        _dragSize = QSizeF(_view->width(), _view->height());
        _physicsNormal = direction.normalized();
        const float radius = float(physics->state()["handRadius"].toDouble()) * _document->library()->rootWorld().scale;
        _physicsOrigin = physics->tool() == PhysicsTest::Tool::Push ? hit + normal * radius : hit;
        _lastMouse = e->position();
        return true;
    }
    if (!_physicsDrag) return false;
    const auto follow = [&] {
        GripRay ray;
        QVector3D point;
        if (pointerRay(_dragCamera, _dragSize, _lastMouse, ray) && planePoint(ray, _physicsOrigin, _physicsNormal, point)) command("physics_move", {{"point", vectorJson(point)}});
    };
    if (event->type() == QEvent::MouseMove) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (!(e->buttons() & Qt::LeftButton)) { _physicsDrag = false; command("physics_end"); return true; }
        _lastMouse = e->position();
        follow();
        return true;
    }
    if (event->type() == QEvent::Wheel) {
        // The wheel moves the hand away from or toward the viewer, so a door
        // can be pushed from the front view too.
        const float notches = static_cast<QWheelEvent*>(event)->angleDelta().y() / 120.f;
        _physicsOrigin += _physicsNormal * notches * 2.5f * _document->library()->rootWorld().scale;
        follow();
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        _physicsDrag = false;
        command("physics_end");
        return true;
    }
    return false;
}

void InteractionViewport::paintPhysics(QPainter& painter) {
    auto* physics = _document->physics();
    if (!physics->active()) return;
    const auto camera = _view->animationWorldToClip();
    const QSizeF size(_view->width(), _view->height());
    const auto o = physics->overlay();
    if (o.push) {
        QPointF c;
        if (screenPoint(camera, size, o.sphere, c)) {
            double radius = 4;
            for (const auto& axis : {QVector3D(1, 0, 0), QVector3D(0, 1, 0), QVector3D(0, 0, 1)}) {
                QPointF q;
                if (screenPoint(camera, size, o.sphere + axis * o.radius, q)) radius = std::max(radius, QLineF(c, q).length());
            }
            const QColor color = o.touching ? QColor(255, 196, 92) : QColor(150, 210, 255);
            painter.setPen(QPen(color, 2));
            painter.setBrush(QColor(color.red(), color.green(), color.blue(), 70));
            painter.drawEllipse(c, radius, radius);
        }
    }
    if (o.grab) {
        QPointF a, b;
        if (screenPoint(camera, size, o.held, a) && screenPoint(camera, size, o.target, b)) {
            painter.setPen(QPen(QColor(255, 122, 217), 2, Qt::DashLine));
            painter.drawLine(a, b);
            painter.setPen(QPen(QColor(255, 122, 217), 2));
            painter.setBrush(QColor(255, 122, 217, 120));
            painter.drawEllipse(a, 5, 5);
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(b, 9, 9);
        }
    }
    const auto state = physics->state();
    QStringList leaves;
    const auto list = state["leaves"].toArray();
    for (int i = 0; i < list.size(); ++i) {
        const auto l = list[i].toObject();
        const QString what = l["settling"].toInt() < 0 ? "latching" : l["settling"].toInt() > 0 ? "settling" : l["free"].toBool() ? "free" : "latched";
        leaves.append(QString("%1%2 %  %3").arg(list.size() > 1 ? QString("Leaf %1: ").arg(i + 1) : QString()).arg(l["progress"].toDouble() * 100, 0, 'f', 0).arg(what));
    }
    const bool push = state["tool"].toString() == "push";
    QString detail = leaves.join("    ");
    detail += push ? "\nDrag from the door's surface into it; the mouse wheel moves the hand away or toward you." : "\nDrag a handle marker to unlatch it, or any unlatched leaf. Releasing lets it swing.";
    if (!state["message"].toString().isEmpty()) detail += "\n" + state["message"].toString();
    banner(painter, push ? "PHYSICS TEST  ·  push hand" : "PHYSICS TEST  ·  grab hand", detail);
}

bool InteractionViewport::surface(QPointF point, QVector3D& world, int& block, QVector3D* normal, QVector3D* direction) {
    GripRay ray;
    if (!pointerRay(_view->animationWorldToClip(), QSizeF(_view->width(), _view->height()), point, ray)) return false;
    float best = std::numeric_limits<float>::max();
    block = -1;
    // Pick native evaluated triangles, excluding the authoring hand. Fixed
    // parts stay occluders; a hidden part cannot be picked through them.
    for (auto* shape : _view->getScene()->shapes) {
        if (!shape || shape->isHidden() || shape->id() >= _document->interaction()->sourceBlocks()) continue;
        auto vertices = shape->animationWorldVertices();
        for (const auto& t : shape->triangles) {
            if (t[0] >= vertices.size() || t[1] >= vertices.size() || t[2] >= vertices.size()) continue;
            float distance = hitTriangle(ray, qt(vertices[t[0]]), qt(vertices[t[1]]), qt(vertices[t[2]]));
            if (distance > 0 && distance < best) {
                best = distance;
                block = shape->id();
                if (normal) *normal = QVector3D::crossProduct(qt(vertices[t[1]]) - qt(vertices[t[0]]), qt(vertices[t[2]]) - qt(vertices[t[0]]));
            }
        }
    }
    if (block < 0) return false;
    world = ray.origin + ray.direction * best;
    if (direction) *direction = ray.direction;
    return true;
}

// Interactive objects: place grab points on the evaluated surface, or pick an
// existing point by its marker. Everything else keeps camera navigation.
bool InteractionViewport::libraryEvent(QEvent* event) {
    auto* library = _document->library();
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape && library->placing()) {
        command("library_grab_mode", {{"enabled", false}});
        return true;
    }
    if (event->type() != QEvent::MouseButtonPress) return false;
    auto* e = static_cast<QMouseEvent*>(event);
    if (e->button() != Qt::LeftButton) return false;
    if (library->placing()) {
        QVector3D hit, normal, direction;
        int block;
        if (!surface(e->position(), hit, block, &normal, &direction)) { _window->statusBar()->showMessage("Click the surface of the object to place the grab point.", 5000); return true; }
        command("library_grab_place", {{"point", vectorJson(hit)}, {"normal", vectorJson(normal)}, {"direction", vectorJson(direction)}, {"block", block}});
        return true;
    }
    if (!_document->showGrabPoints()) return false;
    for (auto v : library->markers()) {
        const auto m = v.toObject();
        if (!m["authored"].toBool()) continue;
        QPointF p;
        if (screenPoint(_view->animationWorldToClip(), QSizeF(_view->width(), _view->height()), readVector(m["point"]), p) && QLineF(p, e->position()).length() <= 12) {
            command("library_grab_select", {{"index", m["index"].toInt()}});
            return true;
        }
    }
    return false;
}

bool InteractionViewport::eventFilter(QObject* watched, QEvent* event) {
    if (watched != _view) return false;
    auto* d = _document->interaction();
    if (!d->active()) {
        if (!_document->library()->hasSelection()) return false;
        if (_document->physics()->active()) return physicsEvent(event);
        return gizmoEvent(event) || libraryEvent(event);
    }
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        if (d->held()) command("grab_release", {{"cancel", true}});
        else if (d->picking()) command("grip_pick", {{"enabled", false}});
        else return false;
        return true;
    }
    if (event->type() == QEvent::FocusOut || event->type() == QEvent::WindowDeactivate) { if (d->held()) command("grab_release"); return false; }
    if (event->type() == QEvent::Wheel && d->held()) return true;
    if (event->type() == QEvent::MouseButtonPress) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (e->button() != Qt::LeftButton) return d->held();
        if (!d->picking() && !d->testing()) return false;
        QVector3D hit;
        int block;
        if (!surface(e->position(), hit, block) || block != 16) {
            if (d->picking()) _window->statusBar()->showMessage("Pick the red handle; the housing is fixed.", 5000);
            return d->picking();
        }
        if (d->picking()) { command("grip_contact", {{"pointInPart", vectorJson(inverse(d->partFrame()).point(hit))}}); return true; }
        _dragCamera = _view->animationWorldToClip();
        _dragSize = QSizeF(_view->width(), _view->height());
        _dragPlane = hit;
        GripRay ray;
        QVector3D p;
        if (!pointerRay(_dragCamera, _dragSize, e->position(), ray) || !planePoint(ray, _dragPlane, d->axis(), p)) {
            _window->statusBar()->showMessage("Orbit toward a side view to pull around the hinge.", 6000);
            return true;
        }
        command("grab_begin", {{"point", vectorJson(hit)}});
        return true;
    }
    if (event->type() == QEvent::MouseMove && d->held()) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (!(e->buttons() & Qt::LeftButton)) { command("grab_release"); return true; }
        GripRay ray;
        QVector3D point;
        if (pointerRay(_dragCamera, _dragSize, e->position(), ray) && planePoint(ray, _dragPlane, d->axis(), point)) command("grab_update", {{"point", vectorJson(point)}});
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && d->held()) {
        if (static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) command("grab_release");
        return true;
    }
    return false;
}

void InteractionViewport::paint() {
    QOpenGLPaintDevice device(QSize(int(_view->width() * _view->devicePixelRatio()), int(_view->height() * _view->devicePixelRatio())));
    device.setDevicePixelRatio(_view->devicePixelRatio());
    QPainter painter(&device);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto camera = _view->animationWorldToClip();
    const QSizeF size(_view->width(), _view->height());
    if (_document->model().isEmpty()) {
        painter.setPen(QColor("#8aa0ac"));
        painter.drawText(QRectF(0, 0, size.width(), size.height()), Qt::AlignCenter, "Pick an object in the list on the left");
        return;
    }

    // Collision first, so markers stay on top. Faces are translucent; edges
    // carry the shape. Game collision is orange, generated or exported cyan.
    for (const auto& hull : _document->collision()->drawList()) {
        const QColor color = hull.generated ? QColor(77, 208, 225) : QColor(255, 159, 67);
        QVector<QPointF> screen(hull.points.size());
        QVector<bool> valid(hull.points.size());
        for (int i = 0; i < hull.points.size(); ++i) valid[i] = screenPoint(camera, size, hull.points[i], screen[i]);
        for (const auto& face : hull.faces) {
            QPolygonF polygon;
            bool ok = true;
            for (int index : face) {
                if (index < 0 || index >= screen.size() || !valid[index]) { ok = false; break; }
                polygon.append(screen[index]);
            }
            if (!ok) continue;
            painter.setPen(QPen(QColor(color.red(), color.green(), color.blue(), 170), 1));
            painter.setBrush(QColor(color.red(), color.green(), color.blue(), 28));
            painter.drawPolygon(polygon);
        }
    }

    auto* library = _document->library();
    if (library->hasSelection() && _document->showGrabPoints()) {
        int markerIndex = 0;
        for (auto v : library->markers()) {
            const auto m = v.toObject();
            QPointF p;
            if (!screenPoint(camera, size, readVector(m["point"]), p)) continue;
            if (m["authored"].toBool()) {
                const bool selected = m["selected"].toBool();
                const QColor color = selected ? QColor("#ff7ad9") : QColor("#ffd166");
                painter.setPen(QPen(color, selected ? 3 : 2));
                painter.setBrush(QColor(color.red(), color.green(), color.blue(), 70));
                const double r = selected ? 9 : 7;
                painter.drawPolygon(QPolygonF({p + QPointF(0, -r), p + QPointF(r, 0), p + QPointF(0, r), p + QPointF(-r, 0)}));
                painter.drawText(p + QPointF(12, 4), m["label"].toString());
                continue;
            }
            const QColor color = m["enabled"].toBool() ? QColor("#72f0c1") : QColor("#f0a479");
            painter.setPen(QPen(color, 2));
            painter.setBrush(QColor(color.red(), color.green(), color.blue(), 45));
            painter.drawEllipse(p, 9, 9);
            painter.drawLine(p + QPointF(-13, 0), p + QPointF(13, 0));
            painter.drawLine(p + QPointF(0, -13), p + QPointF(0, 13));
            painter.drawText(p + QPointF(16, markerIndex++ == 0 ? -10 : 24), m["enabled"].toBool() ? m["label"].toString() : QString("EXCLUDED - former grab spot"));
        }
        if (library->placing()) { banner(painter, "PLACE GRAB POINT: click the moving part's surface", "Esc cancels"); return; }
        paintGizmo(painter);
    }
    if (_document->physics()->active()) { paintPhysics(painter); return; }

    auto* d = _document->interaction();
    if (!d->active()) return;
    const auto point = [&](QVector3D world, QColor color, QString label) {
        QPointF p;
        if (!screenPoint(camera, size, world, p)) return;
        painter.setPen(QPen(color, 1.5));
        painter.setBrush(QColor(color.red(), color.green(), color.blue(), 80));
        painter.drawEllipse(p, 5, 5);
        painter.drawText(p + QPointF(9, -7), label);
    };
    if (d->guides() || d->picking()) {
        point(d->pivot(), QColor("#efba71"), "Hinge");
        point(d->contactWorld(), QColor("#75e4c9"), "Grab point");
        const auto hand = d->handFrame();
        const auto palm = palmReference(d->rig(), d->hand());
        point(hand.point(palm), QColor("#aad3ff"), "Palm reference");
        point(hand.point(palm + QVector3D(.5, -1, 0)), QColor("#c7b6ff"), "Grab proxy reference");
        auto joints = fingerFrames(d->rig(), d->draft(), d->hand());
        const auto tip = [&](int i) { float length = (joints[i].position - joints[i - 1].position).length(); return hand.point(joints[i].point(QVector3D(length, 0, 0))); };
        point((tip(2) + tip(5)) * .5f, QColor("#edabd1"), "Pinch reference");
        painter.setPen(QPen(QColor(120, 188, 214, 130), 1));
        for (int i = 0; i < 15; ++i) {
            QPointF a, b;
            if (screenPoint(camera, size, hand.point(joints[i].position), a) && screenPoint(camera, size, i % 3 ? hand.point(joints[i - 1].position) : hand.position, b)) painter.drawLine(a, b);
        }
    }
    banner(painter,
        d->held() ? "HELD: move the mouse to pull, Esc cancels" : d->picking() ? "PICK: click the red crossbar" : d->testing() ? "TEST GRAB: drag near the saved grab point" : "POSE: place the hand, then test the grip",
        QString("%1° / 165° · %2 hand · %3").arg(-d->angleDegrees(), 0, 'f', 1).arg(d->hand() ? "Left" : "Right", d->draft().review));
}
}
