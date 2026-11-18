#pragma once
#include "UiCommon.h"
#include <QObject>
#include <QJsonObject>
class StudioWindow;
class QCheckBox;
class QComboBox;
class QLabel;
class QLocalServer;
class QPushButton;
class QShortcut;
class QSlider;
class QTabWidget;

namespace animationmaker {
class AnimationDocument;
class ObjectBrowser;
// The studio window: object list (left), 3D view with its toolbar (centre),
// the numbered workflow steps (right) and one timeline (bottom). GUI and the
// automation pipe drive the same document.
class StudioUi final : public QObject {
    Q_OBJECT
public:
    StudioUi(StudioWindow* window, AnimationDocument* document);
private:
    void buildHeader();
    QWidget* buildViewportBar();
    void buildTimeline();
    void startServer();
    void refresh();
    void showGuide();
    void request(const QString& method, const QJsonObject& params = {});
    StudioWindow* _window;
    AnimationDocument* _document;
    ui::Names _names;
    ObjectBrowser* _browser{};
    QTabWidget* _steps{};
    int _leverTab{-1};
    QLabel* _title{};
    QLabel* _subtitle{};
    // Viewport bar.
    QCheckBox* _grabToggle{};
    QCheckBox* _handToggle{};
    QComboBox* _collisionView{};
    // Timeline.
    QLabel* _mode{};
    QPushButton* _play{};
    QSlider* _scrub{};
    QLabel* _position{};
    QCheckBox* _loop{};
    QComboBox* _speed{};
    QShortcut* _playShortcut{};
    // Physics test, at the right of the timeline.
    QPushButton* _physics{};
    QComboBox* _physicsTool{};
    QPushButton* _physicsReset{};
    QLabel* _hint{};
    QLocalServer* _server{};
    bool _updating{false};
};
}
