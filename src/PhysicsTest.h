#pragma once
#include "GripPose.h"
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <memory>

namespace animationmaker {
class InteractionLibrary;
class CollisionModel;

// Physics test for a library interaction: the door leaves move under ROCK
// Interactive Objects' own dynamics (DoorDynamics, WorldControl::drive),
// compiled into the Maker unchanged, so what the user feels here is what
// the game runs.
//
// Mirrors WorldInteractionRuntime's per-frame loop: a grabbed handle drives
// the latch phase along its path; past it the grip is a spring on a heavy
// leaf; a push comes from a fake hand (a palm-sized sphere) that went past
// the leaf's collision, with the push side fixed at first touch. The
// collision pushed against is what the Collision step shows (game,
// generated or exported), so a new collision can be tried before export.
//
// Thread model: GUI thread only; AnimationDocument steps it from its
// playback timer. Inputs are world space; state is kept in model-root space.
class PhysicsTest final {
public:
    enum class Tool { Grab, Push };
    PhysicsTest(InteractionLibrary*, CollisionModel*);
    ~PhysicsTest();
    // Starts on the selected interaction from its current progress; throws
    // with a readable reason when the interaction cannot be simulated.
    void start();
    void stop();
    bool active() const;
    // Every leaf back to `progress` at rest.
    void reset(double progress);
    void setTool(Tool);
    Tool tool() const;
    // Grab: `point` on the moving surface (block = picked shape). Push: the
    // hand sphere starts touching the surface at `point` along `normal`.
    void begin(QVector3D point, QVector3D normal, int block);
    void move(QVector3D target);
    void end();
    bool holding() const;
    // Advances the simulation; true while anything moves or a hand acts.
    bool step(double seconds);
    QJsonObject state() const;
    // World-space overlay data.
    struct Overlay {
        bool grab{}, push{}, touching{};
        QVector3D target, held, sphere;
        float radius{};
        QString message;
    };
    Overlay overlay() const;
private:
    bool advanceFrame(double seconds);
    struct Impl;
    std::unique_ptr<Impl> _impl;
};
}
