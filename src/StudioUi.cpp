#include "StudioUi.h"
#include "AnimationDocument.h"
#include "InspectorPages.h"
#include "InteractionDocument.h"
#include "InteractionLibrary.h"
#include "PhysicsTest.h"
#include "InteractionUi.h"
#include "InteractionViewport.h"
#include "ObjectBrowser.h"
#include "StudioWindow.h"
#include "WorkbenchUi.h"
#include "glview.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace animationmaker {
namespace {
const char* kStyle = R"(
    QWidget {font-family:'Segoe UI';font-size:12px;color:#dae4e8;background:#161c22;}
    QMainWindow,QToolBar {background:#10151b;} QToolBar {border:0;spacing:8px;padding:6px 10px;}
    QDockWidget::title {background:#1d262e;color:#8fb3c1;padding:7px 10px;font-weight:600;letter-spacing:1px;}
    QLineEdit,QComboBox,QSpinBox,QDoubleSpinBox,QListView,QListWidget,QTreeWidget,QPlainTextEdit {background:#0f151b;border:1px solid #33414c;border-radius:4px;padding:4px;selection-background-color:#24515f;}
    QListView::item,QListWidget::item {padding:6px 3px;} QTreeWidget::item {padding:3px 2px;}
    QHeaderView::section {background:#222e38;border:0;padding:5px;color:#9db6c2;}
    QPushButton {background:#26343f;border:1px solid #415564;border-radius:4px;padding:6px 12px;} QPushButton:hover {background:#31495a;}
    QPushButton#Primary {background:#22606f;border-color:#5fb3c6;color:white;font-weight:600;} QPushButton#Primary:hover {background:#2a7386;}
    QPushButton:disabled {color:#5f707b;background:#1c242b;border-color:#2c3740;}
    QPushButton#Segment {padding:6px 8px;} QPushButton#Segment:checked {background:#22606f;border-color:#5fb3c6;color:white;}
    QPushButton#Pose {padding:7px 6px;text-align:center;} QPushButton#Pose:checked {background:#5a2a52;border-color:#ff7ad9;color:white;font-weight:600;}
    QGroupBox {border:1px solid #2c3944;border-radius:6px;margin-top:14px;padding:8px 6px 6px 6px;}
    QGroupBox::title {subcontrol-origin:margin;left:10px;padding:0 4px;color:#9fd2df;font-weight:600;}
    QTabWidget::pane {border:0;} QTabBar::tab {background:#1d262e;padding:8px 11px;color:#9db0ba;border-right:1px solid #10151b;}
    QTabBar::tab:selected {background:#22404d;color:white;} QTabBar::tab:disabled {color:#4b5a63;}
    QSlider::groove:horizontal {height:6px;background:#31424f;border-radius:3px;} QSlider::sub-page:horizontal {background:#3f8fa3;border-radius:3px;}
    QSlider::handle:horizontal {background:#a8e3ef;width:14px;margin:-5px 0;border-radius:7px;}
    QStatusBar {background:#0f141a;color:#9db6c4;border-top:1px solid #2b3a46;} QToolTip {background:#253a48;color:#edf7ff;padding:6px;border:1px solid #3d5a6b;}
    QScrollBar:vertical {width:10px;background:#151d24;} QScrollBar::handle:vertical {background:#3b5263;min-height:25px;border-radius:4px;}
    QCheckBox::indicator,QTreeView::indicator,QListView::indicator {width:13px;height:13px;border:1px solid #5d7686;border-radius:3px;background:#0f151b;}
    QCheckBox::indicator:checked,QTreeView::indicator:checked,QListView::indicator:checked {background:#3fb6cc;border-color:#a8e3ef;}
    QCheckBox::indicator:disabled {border-color:#34424c;background:#182027;} QCheckBox::indicator:checked:disabled {background:#2b5560;}
    QRadioButton::indicator {width:13px;height:13px;border:1px solid #5d7686;border-radius:7px;background:#0f151b;}
    QRadioButton::indicator:checked {background:#3fb6cc;border-color:#a8e3ef;}
)";
}

StudioUi::StudioUi(StudioWindow* window, AnimationDocument* document) : QObject(window), _window(window), _document(document) {
    window->setStyleSheet(kStyle);
    window->setDockOptions(QMainWindow::AnimatedDocks);
    buildHeader();
    auto* view = window->takeCentralWidget();
    auto* centre = new QWidget;
    auto* centreLayout = new QVBoxLayout(centre);
    centreLayout->setContentsMargins(0, 0, 0, 0);
    centreLayout->setSpacing(0);
    centreLayout->addWidget(buildViewportBar());
    centreLayout->addWidget(view, 1);
    window->setCentralWidget(centre);

    const auto dock = [&](const QString& title, Qt::DockWidgetArea area) {
        auto* d = new QDockWidget(title, window);
        d->setFeatures(QDockWidget::NoDockWidgetFeatures);
        window->addDockWidget(area, d);
        return d;
    };
    auto* left = dock("OBJECTS", Qt::LeftDockWidgetArea);
    left->setMinimumWidth(320);
    left->setMaximumWidth(460);
    _browser = new ObjectBrowser(document, &_names);
    left->setWidget(_browser);

    auto* right = dock("WORKFLOW", Qt::RightDockWidgetArea);
    right->setMinimumWidth(400);
    right->setMaximumWidth(560);
    _steps = new QTabWidget;
    _steps->setUsesScrollButtons(true);
    _steps->addTab(new OverviewPage(document, &_names), "1 Overview");
    _steps->setTabToolTip(0, "What the object is, how it works in game, and your request for it");
    _steps->addTab(new MotionPage(document), "2 Motion");
    _steps->setTabToolTip(1, "The motion the mod drives and the vanilla clips it comes from");
    _steps->addTab(new GrabPointUi(document), "3 Grab points");
    _steps->setTabToolTip(2, "Where hands grab the object and how the hand is posed");
    _steps->addTab(new CollisionPage(document), "4 Collision");
    _steps->setTabToolTip(3, "See, regenerate and export the collision");
    _steps->addTab(new ExportPage(document), "5 Export");
    _steps->setTabToolTip(4, "What gets written where, and how it reaches the game");
    _leverTab = _steps->addTab(new InteractionUi(document), "Lever test");
    _steps->setTabToolTip(_leverTab, "Pose and test-drag the Vault 111 cryopod lever grip");
    right->setWidget(_steps);
    connect(_steps, &QTabWidget::currentChanged, this, [this](int index) {
        if (_updating) return;
        if (index == _leverTab) request("interaction_mode", {{"active", true}});
        else if (index == 2 && _document->library()->hasSelection() && !_document->library()->active()) request("library_mode", {{"active", true}});
        else if (_document->interaction()->active()) {
            request("interaction_mode", {{"active", false}});
            if (_document->library()->hasSelection()) request("library_mode", {{"active", true}});
        }
    });

    buildTimeline();
    new InteractionViewport(window, document);
    connect(document, &AnimationDocument::changed, this, &StudioUi::refresh);
    connect(document, &AnimationDocument::catalogChanged, _browser, &ObjectBrowser::catalogChanged);
    connect(document, &AnimationDocument::changed, _browser, &ObjectBrowser::refresh);
    connect(document, &AnimationDocument::error, this, [this](const QString& error) { _window->statusBar()->showMessage(error, 8000); });
    try { _document->library()->reload(); } catch (const std::exception& e) { _window->statusBar()->showMessage(QString::fromUtf8(e.what())); }
    startServer();
    refresh();
}

void StudioUi::buildHeader() {
    auto* header = _window->addToolBar("Animation Maker");
    header->setMovable(false);
    auto* brand = new QLabel("ANIMATION MAKER");
    brand->setStyleSheet("font-size:13px;font-weight:700;letter-spacing:2px;color:#7fc4d4;padding-right:18px;");
    header->addWidget(brand);
    auto* titles = new QWidget;
    auto* tl = new QVBoxLayout(titles);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(0);
    _title = new QLabel("No object open");
    _title->setStyleSheet("font-size:16px;font-weight:600;color:#eef7fa;");
    _subtitle = new QLabel;
    _subtitle->setStyleSheet("color:#8aa0ac;");
    tl->addWidget(_title);
    tl->addWidget(_subtitle);
    header->addWidget(titles);
    auto* space = new QWidget;
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    header->addWidget(space);
    auto* session = new QToolButton;
    session->setText("Session");
    session->setPopupMode(QToolButton::InstantPopup);
    session->setStyleSheet("QToolButton {background:#26343f;border:1px solid #415564;border-radius:4px;padding:6px 14px;} QToolButton::menu-indicator {image:none;}");
    auto* menu = new QMenu(session);
    menu->addAction("Save session as...", this, [this] {
        const auto p = QFileDialog::getSaveFileName(_window, "Save session", _document->root() + "/workspace/current.session.json", "Session (*.json)");
        if (!p.isEmpty()) request("save_session", {{"path", p}});
    });
    menu->addAction("Open session...", this, [this] {
        const auto p = QFileDialog::getOpenFileName(_window, "Open session", _document->root() + "/workspace", "Session (*.json)");
        if (!p.isEmpty()) request("open_session", {{"path", p}});
    });
    session->setMenu(menu);
    session->setToolTip("The session (object, time, camera, marks) also saves itself when you close the window");
    header->addWidget(session);
    auto* guide = new QPushButton("How to use");
    connect(guide, &QPushButton::clicked, this, &StudioUi::showGuide);
    header->addWidget(guide);
}

QWidget* StudioUi::buildViewportBar() {
    auto* bar = new QWidget;
    bar->setStyleSheet("background:#121920;border-bottom:1px solid #26323c;");
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(8, 5, 8, 5);
    for (const auto& name : QStringList{"Front", "Side", "Top", "Iso"}) {
        auto* b = new QPushButton(name);
        b->setToolTip("Look from the " + name.toLower());
        row->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, name] { request("view", {{"view", name.toLower()}}); });
    }
    auto* fit = new QPushButton("Fit (F)");
    fit->setToolTip("Frame the whole object");
    row->addWidget(fit);
    connect(fit, &QPushButton::clicked, this, [this] { _document->fit(); });
    connect(new QShortcut(QKeySequence("F"), _window), &QShortcut::activated, this, [this] { _document->fit(); });
    row->addSpacing(16);
    _grabToggle = new QCheckBox("Grab points");
    _grabToggle->setToolTip("Show your grab points (diamonds) and the mod's generated grab spots on the model");
    row->addWidget(_grabToggle);
    connect(_grabToggle, &QCheckBox::toggled, this, [this](bool on) { if (!_updating) request("view_options", {{"grabPoints", on}}); });
    _handToggle = new QCheckBox("Hand");
    _handToggle->setToolTip("Show the preview hand on the selected grab point");
    row->addWidget(_handToggle);
    connect(_handToggle, &QCheckBox::toggled, this, [this](bool on) { if (!_updating) request("view_options", {{"hand", on}}); });
    row->addWidget(new QLabel("  Collision"));
    _collisionView = new QComboBox;
    _collisionView->addItem("Off", "off");
    _collisionView->addItem("Game", "vanilla");
    _collisionView->addItem("Generated", "generated");
    _collisionView->addItem("Both", "both");
    _collisionView->addItem("Exported", "exported");
    _collisionView->setToolTip("Draw collision over the model: game collision in orange, generated or exported in cyan");
    row->addWidget(_collisionView);
    connect(_collisionView, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { if (!_updating) request("collision_view", {{"mode", _collisionView->currentData().toString()}}); });
    auto* grid = new QCheckBox("Grid");
    row->addWidget(grid);
    connect(grid, &QCheckBox::toggled, this, [this](bool v) { auto* s = _window->getGLView()->getScene(); s->options.setFlag(Scene::ShowGrid, v); _window->getGLView()->update(); });
    row->addStretch();
    _hint = new QLabel("drag orbit · middle pan · wheel zoom");
    _hint->setStyleSheet("color:#6f8794;");
    row->addWidget(_hint);
    return bar;
}

void StudioUi::buildTimeline() {
    auto* dock = new QDockWidget("TIMELINE", _window);
    dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    _window->addDockWidget(Qt::BottomDockWidgetArea, dock);
    auto* panel = new QWidget;
    auto* row = new QHBoxLayout(panel);
    row->setContentsMargins(10, 6, 10, 8);
    _mode = new QLabel;
    _mode->setMinimumWidth(200);
    _mode->setStyleSheet("color:#9fd2df;font-weight:600;");
    row->addWidget(_mode);
    auto* restart = new QPushButton("|<");
    restart->setToolTip("Back to the start");
    row->addWidget(restart);
    auto* back = new QPushButton("<");
    back->setToolTip("Step back");
    row->addWidget(back);
    _play = new QPushButton("Play");
    _play->setObjectName("Primary");
    _play->setMinimumWidth(80);
    _play->setToolTip("Play or pause (Space)");
    row->addWidget(_play);
    auto* forward = new QPushButton(">");
    forward->setToolTip("Step forward");
    row->addWidget(forward);
    _scrub = new QSlider(Qt::Horizontal);
    _scrub->setRange(0, 1000);
    row->addWidget(_scrub, 1);
    _position = new QLabel;
    _position->setMinimumWidth(130);
    _position->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->addWidget(_position);
    _loop = new QCheckBox("Loop");
    row->addWidget(_loop);
    _speed = new QComboBox;
    for (double s : {.25, .5, 1., 2.}) _speed->addItem(QString::number(s) + "x", s);
    _speed->setCurrentIndex(2);
    row->addWidget(_speed);
    row->addSpacing(18);
    _physics = new QPushButton("Test physics");
    _physics->setCheckable(true);
    _physics->setObjectName("Primary");
    _physics->setToolTip("Open and push the object with a fake hand. The door moves with ROCK Interactive Objects' own physics, so it behaves as in the game.");
    row->addWidget(_physics);
    _physicsTool = new QComboBox;
    _physicsTool->addItem("Grab hand", "grab");
    _physicsTool->addItem("Push hand", "push");
    _physicsTool->setToolTip("Grab: drag a handle or an unlatched leaf. Push: a palm-sized ball pushes with the collision you see.");
    row->addWidget(_physicsTool);
    _physicsReset = new QPushButton("Close");
    _physicsReset->setToolTip("Put the object back closed and at rest");
    row->addWidget(_physicsReset);
    connect(_physics, &QPushButton::clicked, this, [this](bool on) { request("physics", {{"active", on}}); });
    connect(_physicsTool, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { if (!_updating) request("physics_tool", {{"tool", _physicsTool->currentData().toString()}}); });
    connect(_physicsReset, &QPushButton::clicked, this, [this] { request("physics_reset", {{"progress", 0}}); });
    dock->setWidget(panel);
    connect(_play, &QPushButton::clicked, this, [this] { request("playback", {{"playing", !_document->playing()}}); });
    connect(restart, &QPushButton::clicked, this, [this] {
        if (_document->library()->active()) request("library_seek", {{"progress", 0}});
        else if (auto* c = _document->clip()) request("seek", {{"seconds", c->start}});
    });
    for (auto [button, step] : {std::pair{back, -1}, std::pair{forward, 1}})
        connect(button, &QPushButton::clicked, this, [this, step] {
            if (_document->library()->active()) request("library_seek", {{"progress", std::clamp(_document->library()->progress() + step * .01, 0., 1.)}});
            else if (auto* c = _document->clip()) request("seek", {{"seconds", std::clamp(_document->state()["seconds"].toDouble() + step / 60., c->start, c->stop)}});
        });
    connect(_scrub, &QSlider::valueChanged, this, [this](int value) {
        if (_updating) return;
        if (_document->library()->active()) request("library_seek", {{"progress", value / 1000.}});
        else if (auto* c = _document->clip()) request("seek", {{"seconds", c->start + (c->stop - c->start) * value / 1000.}});
    });
    connect(_loop, &QCheckBox::toggled, this, [this](bool v) { if (!_updating) request("playback", {{"loop", v}}); });
    connect(_speed, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { if (!_updating) request("playback", {{"speed", _speed->currentData().toDouble()}}); });
    _playShortcut = new QShortcut(QKeySequence(Qt::Key_Space), _window);
    connect(_playShortcut, &QShortcut::activated, _play, &QPushButton::click);
}

void StudioUi::startServer() {
    _server = new QLocalServer(this);
    if (!_server->listen(QCoreApplication::instance()->property("serverName").toString())) throw std::runtime_error("Animation Maker automation pipe is already in use");
    connect(_server, &QLocalServer::newConnection, this, [this] {
        while (auto* socket = _server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                auto buffer = socket->property("request").toByteArray() + socket->readAll();
                if (buffer.size() > 1024 * 1024) { socket->disconnectFromServer(); return; }
                if (!buffer.contains('\n')) { socket->setProperty("request", buffer); return; }
                QJsonObject answer;
                try {
                    QJsonParseError error;
                    const auto doc = QJsonDocument::fromJson(buffer.left(buffer.indexOf('\n')), &error);
                    if (error.error != QJsonParseError::NoError || !doc.isObject()) throw std::runtime_error("Invalid JSON request");
                    // ui_step shows a workflow step; everything else is a document command.
                    if (doc.object()["method"].toString() == "ui_step") {
                        const int step = doc.object()["params"].toObject()["index"].toInt(-1);
                        if (step < 0 || step >= _steps->count() || !_steps->isTabVisible(step)) throw std::runtime_error("No such workflow step");
                        _steps->setCurrentIndex(step);
                        answer = {{"step", step}, {"title", _steps->tabText(step)}};
                    } else answer = _document->execute(doc.object());
                    answer["ok"] = true;
                } catch (const std::exception& e) {
                    answer = {{"ok", false}, {"error", QString::fromUtf8(e.what())}, {"revision", double(_document->revision())}};
                }
                socket->write(QJsonDocument(answer).toJson(QJsonDocument::Compact) + '\n');
                socket->flush();
                socket->disconnectFromServer();
            });
        }
    });
}

void StudioUi::request(const QString& method, const QJsonObject& params) {
    try {
        const auto response = _document->execute({{"method", method}, {"params", params}});
        if (response.contains("path")) _window->statusBar()->showMessage("Saved " + response["path"].toString(), 6000);
    } catch (const std::exception& e) {
        _window->statusBar()->showMessage(QString::fromUtf8(e.what()), 8000);
    }
}

void StudioUi::showGuide() {
    QMessageBox box(_window);
    box.setWindowTitle("How to use Animation Maker");
    box.setTextFormat(Qt::RichText);
    box.setText(
        "<h3>Animation Maker</h3>"
        "<p>An offline view of the objects ROCK Interactive Objects makes hand-usable. Nothing here changes the game until an agent or you apply the files it writes.</p>"
        "<p><b>Left: Objects.</b> The mod's interactive objects grouped by type. Click a name to open it. "
        "<b>Tick</b> the box to mark it for changes, then say what to change in <i>1 Overview</i>. Agents read your marks and notes. "
        "<i>All vanilla models</i> holds the entire base game for anything else.</p>"
        "<p><b>Right: the steps.</b><br>"
        "1 Overview: what it is and how it behaves in game, your request, include/exclude.<br>"
        "2 Motion: the 0-100 % path the mod drives (from the vanilla animation), its phases, and the raw vanilla clips.<br>"
        "3 Grab points: click where a hand grabs, pick a ready pose, then drag in the 3D view: the white dot slides the point over the surface, the arrows move it, the rings turn the hand. Finger sliders shape the grip. Saved as you go.<br>"
        "4 Collision: show the game's collision, generate a tighter one, check it on the model, build the NIF with Elric.<br>"
        "5 Export: every output file and how it reaches the game.</p>"
        "<p><b>Bottom: the timeline.</b> Play or scrub the motion (Space plays). Grab points and collision follow it.</p>"
        "<p><b>Test physics</b> (timeline, right): try the object as in the game. <i>Grab hand</i>: drag a handle marker to unlatch it, or an unlatched leaf; let go and it keeps swinging. "
        "<i>Push hand</i>: a palm-sized ball pushes with the collision the view shows, so a generated collision can be tried before export. "
        "The wheel moves the hand toward or away from you while you drag. The door uses the mod's own physics code.</p>"
        "<p><b>3D view:</b> left drag orbits, middle drag pans, wheel zooms, F frames the object. The bar above it toggles grab points, hand and collision.</p>");
    box.exec();
}

void StudioUi::refresh() {
    _updating = true;
    const auto state = _document->state();
    const auto* library = _document->library();
    const auto model = state["model"].toString();
    const bool libraryPath = library->active();
    if (model.isEmpty()) {
        _title->setText("No object open");
        _subtitle->setText("Pick an object on the left");
    } else {
        _title->setText(_names.title(model));
        QStringList facts;
        if (library->hasSelection()) {
            const auto ls = state["library"].toObject();
            facts.append(ls["kind"].toString());
            facts.append(ls["category"].toString());
            facts.append(ls["enabled"].toBool() ? (ls["requestedEnabled"].toBool() ? "in mod" : "excluded") : "reference only");
        } else {
            facts.append("vanilla model, no interaction yet");
        }
        if (_document->marked(model, library->selectedId())) facts.append("marked for changes");
        facts.removeAll(QString());
        _subtitle->setText(facts.join("  ·  "));
    }
    _steps->setTabVisible(_leverTab, _document->interaction()->supported());
    if (_document->interaction()->active() && _steps->currentIndex() != _leverTab) _steps->setCurrentIndex(_leverTab);
    _grabToggle->setChecked(_document->showGrabPoints());
    _handToggle->setChecked(_document->showHand());
    const auto view = state["collision"].toObject()["view"].toString();
    for (int i = 0; i < _collisionView->count(); ++i) if (_collisionView->itemData(i).toString() == view) _collisionView->setCurrentIndex(i);
    const auto* clip = _document->clip();
    _play->setText(_document->playing() ? "Pause" : "Play");
    _loop->setChecked(state["loop"].toBool());
    for (int i = 0; i < _speed->count(); ++i) if (std::abs(_speed->itemData(i).toDouble() - state["speed"].toDouble(1)) < 1e-6) _speed->setCurrentIndex(i);
    const auto physics = state["physics"].toObject();
    const bool physicsOn = physics["active"].toBool();
    const auto selectedEntry = library->hasSelection() ? library->selected() : QJsonObject{};
    const bool physicsPossible = !selectedEntry.isEmpty() && selectedEntry["kind"].toString() == "Grab" && selectedEntry["special"].toString().isEmpty();
    _physics->setEnabled(physicsPossible || physicsOn);
    _physics->setChecked(physicsOn);
    _physics->setText(physicsOn ? "Stop test" : "Test physics");
    _physicsTool->setEnabled(physicsOn);
    _physicsTool->setCurrentIndex(physics["tool"].toString() == "push" ? 1 : 0);
    _physicsReset->setEnabled(physicsOn);
    _hint->setText(physicsOn ? QString("left-drag the object · drag elsewhere orbits · wheel moves the hand")
                             : library->hasSelection() && library->grabState()["index"].toInt(-1) >= 0 ? QString("drag gizmo: dot slides · arrows move · rings turn")
                                                                                                      : QString("drag orbit · middle pan · wheel zoom"));
    if (physicsOn) {
        _mode->setText("PHYSICS TEST");
        _play->setEnabled(false);
        _scrub->setEnabled(false);
        QStringList parts;
        for (const auto& v : physics["leaves"].toArray()) parts.append(QString("%1 %").arg(v.toObject()["progress"].toDouble() * 100, 0, 'f', 0));
        _position->setText(parts.join("  ·  "));
    } else if (_document->interaction()->active()) {
        _mode->setText("LEVER TEST");
        _play->setEnabled(false);
        _scrub->setEnabled(false);
        _position->clear();
    } else if (libraryPath) {
        const double progress = library->progress();
        _mode->setText("INTERACTION PATH  closed - open");
        _play->setEnabled(true);
        _scrub->setEnabled(true);
        _scrub->setValue(int(std::round(progress * 1000)));
        _position->setText(QString("%1 %  ·  %2 s").arg(progress * 100, 0, 'f', 1).arg(progress * library->duration(), 0, 'f', 2));
    } else if (clip) {
        const double length = clip->stop - clip->start, seconds = state["seconds"].toDouble();
        _mode->setText("VANILLA CLIP  " + clip->name.toUpper());
        _play->setEnabled(length > 0);
        _scrub->setEnabled(length > 0);
        _scrub->setValue(length > 0 ? int(std::round(1000 * (seconds - clip->start) / length)) : 0);
        _position->setText(QString("%1 / %2 s").arg(seconds - clip->start, 0, 'f', 2).arg(length, 0, 'f', 2));
    } else {
        _mode->setText(model.isEmpty() ? QString("NOTHING OPEN") : QString("STATIC MODEL"));
        _play->setEnabled(false);
        _scrub->setEnabled(false);
        _position->clear();
    }
    if (_playShortcut) _playShortcut->setEnabled(!_document->interaction()->active());
    _updating = false;
}
}
