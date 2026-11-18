#include "WorkbenchUi.h"
#include "AnimationDocument.h"
#include "InteractionLibrary.h"
#include "UiCommon.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QVBoxLayout>
#include <cmath>
#include <stdexcept>

namespace animationmaker {
namespace {
constexpr const char* kFingerNames[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
}
GrabPointUi::GrabPointUi(AnimationDocument* document, QWidget* parent) : QWidget(parent), _document(document) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    // Pages fit the panel width; text wraps instead of scrolling sideways.
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body = new QWidget;
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(12, 10, 12, 12);
    scroll->setWidget(body);
    outer->addWidget(scroll);
    auto* intro = ui::paragraph();
    intro->setText("<b>1.</b> Press <b>Add point</b> and click the object where a hand should grab it.<br>"
                   "<b>2.</b> Pick a <b>ready pose</b>, then adjust it in the 3D view:<br>"
                   "&nbsp;&nbsp;• drag the <b>white dot</b> to slide the point over the surface<br>"
                   "&nbsp;&nbsp;• drag the <b>arrows</b> to move it, the <b>rings</b> to turn the hand<br>"
                   "<b>3.</b> Shape the fingers with the sliders, then scrub the timeline: the hand rides its part.<br>"
                   "Everything saves as you go.");
    layout->addWidget(intro);
    _points = new QListWidget;
    _points->setMinimumHeight(56);
    _points->setMaximumHeight(96);
    layout->addWidget(_points);
    connect(_points, &QListWidget::currentRowChanged, this, [this](int row) { if (!_updating && row >= 0) command("library_grab_select", {{"index", row}}); });
    auto* buttons = new QHBoxLayout;
    _add = new QPushButton("Add point");
    _add->setObjectName("Primary");
    _move = new QPushButton("Re-place");
    _move->setToolTip("Click a new spot on the object; the pose comes along.");
    _remove = new QPushButton("Delete");
    for (auto* b : {_add, _move, _remove}) buttons->addWidget(b);
    layout->addLayout(buttons);
    connect(_add, &QPushButton::clicked, this, [this] { const auto g = _document->library()->grabState(); command("library_grab_mode", {{"enabled", !(g["placing"].toBool() && !g["replacing"].toBool())}, {"replace", false}}); });
    connect(_move, &QPushButton::clicked, this, [this] { const auto g = _document->library()->grabState(); command("library_grab_mode", {{"enabled", !g["replacing"].toBool()}, {"replace", true}}); });
    connect(_remove, &QPushButton::clicked, this, [this] { command("library_grab_remove", {{"index", _points->currentRow()}}); });

    _editor = new QWidget;
    auto* editor = new QVBoxLayout(_editor);
    editor->setContentsMargins(0, 0, 0, 0);
    auto* form = new QFormLayout;
    _name = new QLineEdit;
    form->addRow("Name", _name);
    connect(_name, &QLineEdit::editingFinished, this, [this] { edit({{"name", _name->text()}}); });
    _part = new QLabel;
    _part->setToolTip("The moving part the point rides on: the deepest animated node above the clicked surface.");
    form->addRow("Rides on", _part);
    auto* handRow = new QHBoxLayout;
    _hand = new QComboBox;
    _hand->addItems({"Right hand", "Left hand"});
    handRow->addWidget(_hand, 1);
    _showHand = new QCheckBox("Show hand");
    handRow->addWidget(_showHand);
    form->addRow("Preview", handRow);
    editor->addLayout(form);
    connect(_hand, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) { if (!_updating) command("library_grab_hand", {{"hand", i ? "left" : "right"}}); });
    connect(_showHand, &QCheckBox::toggled, this, [this](bool on) { if (!_updating) command("view_options", {{"hand", on}}); });

    // Pose library: one click puts the hand in a ready grip on this surface.
    auto* poses = new QGroupBox("Ready poses");
    auto* poseLayout = new QVBoxLayout(poses);
    poseLayout->addWidget(ui::note("Click one to put the hand in that grip on this surface."));
    _poseGrid = new QWidget;
    auto* grid = new QGridLayout(_poseGrid);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(4);
    poseLayout->addWidget(_poseGrid);
    auto* saveRow = new QHBoxLayout;
    _poseName = new QLineEdit;
    _poseName->setPlaceholderText("Name to save this pose as");
    saveRow->addWidget(_poseName, 1);
    _savePose = new QPushButton("Save pose");
    _savePose->setToolTip("Adds the selected point's hand angle and fingers to the library, for any object.");
    saveRow->addWidget(_savePose);
    _deletePose = new QPushButton("Delete pose");
    _deletePose->setToolTip("Deletes the saved pose this point uses. Default poses stay.");
    _deletePose->setEnabled(false);
    saveRow->addWidget(_deletePose);
    poseLayout->addLayout(saveRow);
    connect(_savePose, &QPushButton::clicked, this, [this] { if (ui::run(_document, "library_pose_save", {{"name", _poseName->text()}}, _status)) _poseName->clear(); });
    connect(_deletePose, &QPushButton::clicked, this, [this] { if (!_userPose.isEmpty()) command("library_pose_remove", {{"name", _userPose}}); });
    editor->addWidget(poses);

    auto* fingers = new QGroupBox("Fingers");
    auto* fingerGrid = new QGridLayout(fingers);
    fingerGrid->setColumnStretch(1, 1);
    auto* closed = ui::note("closed");
    auto* open = ui::note("open        stretched");
    open->setAlignment(Qt::AlignRight);
    fingerGrid->addWidget(closed, 0, 1, Qt::AlignLeft);
    fingerGrid->addWidget(open, 0, 1, Qt::AlignRight);
    _allFingers = fingerSlider("Sets every finger at once.");
    fingerGrid->addWidget(new QLabel("All"), 1, 0);
    fingerGrid->addWidget(_allFingers, 1, 1);
    connect(_allFingers, &QSlider::valueChanged, this, [this](int v) {
        if (_updating) return;
        edit({{"curl", v / 100.}, {"transient", _allFingers->isSliderDown()}});
    });
    for (int i = 0; i < 5; ++i) {
        _fingers[i] = fingerSlider(QString("%1: left closes it, right opens it.").arg(kFingerNames[i]));
        fingerGrid->addWidget(new QLabel(kFingerNames[i]), i + 2, 0);
        fingerGrid->addWidget(_fingers[i], i + 2, 1);
        connect(_fingers[i], &QSlider::valueChanged, this, [this, i](int v) {
            if (_updating) return;
            edit({{"finger", i}, {"value", v / 100.}, {"transient", _fingers[i]->isSliderDown()}});
        });
    }
    editor->addWidget(fingers);

    // Numbers only refine what the gizmo placed.
    _fine = new QGroupBox("Fine-tune");
    _fine->setCheckable(true);
    _fine->setChecked(false);
    auto* fineOuter = new QVBoxLayout(_fine);
    _fineBody = new QWidget;
    auto* fine = new QVBoxLayout(_fineBody);
    fine->setContentsMargins(0, 0, 0, 0);
    fine->addWidget(ui::note("Small steps for a point already placed with the gizmo."));
    auto* nudges = new QGridLayout;
    const char* turns[3] = {"Roll (forearm)", "Turn (palm)", "Tilt (wrist)"};
    for (int axis = 0; axis < 3; ++axis) {
        nudges->addWidget(new QLabel(turns[axis]), axis, 0);
        for (int k = 0; k < 4; ++k) {
            const float degrees = QList<float>{-5, -1, 1, 5}[k];
            auto* b = new QPushButton(QString("%1%2°").arg(degrees > 0 ? "+" : "").arg(degrees));
            b->setMinimumWidth(44);
            nudges->addWidget(b, axis, k + 1);
            connect(b, &QPushButton::clicked, this, [this, axis, degrees] { nudge(axis, degrees); });
        }
    }
    fine->addLayout(nudges);
    auto* contactForm = new QFormLayout;
    for (int i = 0; i < 3; ++i) {
        auto* c = new QDoubleSpinBox;
        c->setRange(-10000, 10000);
        c->setDecimals(2);
        c->setSingleStep(.25);
        c->setKeyboardTracking(false);
        c->setSuffix(" u");
        _contact[i] = c;
        contactForm->addRow(QString("Position %1").arg(QStringList{"X", "Y", "Z"}[i]), c);
        connect(c, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { edit({{"contact", QJsonArray{_contact[0]->value(), _contact[1]->value(), _contact[2]->value()}}}); });
    }
    fine->addLayout(contactForm);
    fineOuter->addWidget(_fineBody);
    _fineBody->setVisible(false);
    connect(_fine, &QGroupBox::toggled, _fineBody, &QWidget::setVisible);
    editor->addWidget(_fine);

    _notes = new QLineEdit;
    _notes->setPlaceholderText("Notes for this point (optional)");
    editor->addWidget(_notes);
    connect(_notes, &QLineEdit::editingFinished, this, [this] { edit({{"notes", _notes->text()}}); });
    layout->addWidget(_editor);
    _status = ui::note("");
    _status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(_status);
    layout->addStretch();
    connect(document, &AnimationDocument::changed, this, &GrabPointUi::refresh);
    refresh();
}
QSlider* GrabPointUi::fingerSlider(const QString& tip) {
    auto* s = new QSlider(Qt::Horizontal);
    s->setRange(0, 200);
    s->setSingleStep(5);
    s->setPageStep(20);
    s->setToolTip(tip);
    // A drag edits live without saving; the release saves once.
    connect(s, &QSlider::sliderReleased, this, [this] { command("library_grab_commit"); });
    return s;
}
void GrabPointUi::nudge(int axis, float degrees) {
    const auto gizmo = _document->library()->grabGizmo();
    if (!gizmo) return;
    const QVector3D local[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    command("library_grab_gizmo", {{"mode", "rotate"}, {"axis", vectorJson(gizmo->wrist.rotatedVector(local[axis]))}, {"degrees", degrees}});
    command("library_grab_commit");
}
void GrabPointUi::command(const QString& method, const QJsonObject& params) {
    if (_updating) return;
    ui::run(_document, method, params, _status);
}
void GrabPointUi::edit(const QJsonObject& changes) {
    if (_updating || _points->currentRow() < 0) return;
    auto params = changes;
    params["index"] = _points->currentRow();
    command("library_grab_edit", params);
}
void GrabPointUi::refresh() {
    if (_document->busy()) return;
    _updating = true;
    const auto* library = _document->library();
    const auto grab = library->grabState();
    const bool selected = library->hasSelection();
    const auto points = grab["points"].toArray();
    const auto text = QString::fromUtf8(QJsonDocument(points).toJson(QJsonDocument::Compact));
    if (text != _shownPoints) {
        _shownPoints = text;
        _points->clear();
        for (const auto& v : points) {
            const auto p = v.toObject();
            _points->addItem(p["name"].toString() + "   ·   on " + p["part"].toString() + (p["pose"].toString().isEmpty() ? QString() : "   ·   " + p["pose"].toString()));
        }
    }
    const auto poses = grab["poses"].toArray();
    const auto poseText = QString::fromUtf8(QJsonDocument(poses).toJson(QJsonDocument::Compact));
    if (poseText != _shownPoses) {
        _shownPoses = poseText;
        qDeleteAll(_poseButtons);
        _poseButtons.clear();
        auto* grid = static_cast<QGridLayout*>(_poseGrid->layout());
        for (int i = 0; i < poses.size(); ++i) {
            const auto p = poses[i].toObject();
            const auto name = p["name"].toString();
            auto* b = new QPushButton(name);
            b->setCheckable(true);
            b->setObjectName("Pose");
            b->setProperty("builtIn", p["builtIn"].toBool(true));
            b->setToolTip(p["description"].toString().isEmpty() ? QString("Saved pose") : p["description"].toString());
            if (!p["builtIn"].toBool(true)) b->setStyleSheet(QString("color:%1;").arg(ui::kAccent));
            connect(b, &QPushButton::clicked, this, [this, name] { command("library_pose_apply", {{"name", name}}); });
            grid->addWidget(b, i / 2, i % 2);
            _poseButtons.append(b);
        }
    }
    const int index = grab["index"].toInt(-1);
    _points->setCurrentRow(index);
    const bool hasPoint = index >= 0 && index < points.size();
    const bool placing = grab["placing"].toBool(), replacing = grab["replacing"].toBool();
    _add->setEnabled(selected);
    _add->setText(placing && !replacing ? "Cancel adding" : "Add point");
    _move->setEnabled(selected && hasPoint);
    _move->setText(replacing ? "Cancel" : "Re-place");
    _remove->setEnabled(selected && hasPoint);
    _editor->setEnabled(hasPoint);
    _hand->setCurrentIndex(grab["previewHand"].toString() == "left" ? 1 : 0);
    _showHand->setChecked(_document->showHand());
    const auto point = hasPoint ? points[index].toObject() : QJsonObject{};
    if (!_name->hasFocus()) _name->setText(point["name"].toString());
    if (!_notes->hasFocus()) _notes->setText(point["notes"].toString());
    _part->setText(hasPoint ? point["part"].toString() : QString("-"));
    _userPose.clear();
    for (auto* b : _poseButtons) {
        const bool current = hasPoint && b->text() == point["pose"].toString();
        b->setChecked(current);
        if (current && !b->property("builtIn").toBool()) _userPose = b->text();
    }
    _deletePose->setEnabled(!_userPose.isEmpty());
    const auto curls = point["curls"].toArray();
    double sum = 0;
    for (int i = 0; i < 5; ++i) {
        const double c = curls.size() == 5 ? curls[i].toDouble() : .2;
        sum += c;
        if (!_fingers[i]->isSliderDown()) _fingers[i]->setValue(int(std::lround(c * 100)));
    }
    if (!_allFingers->isSliderDown()) _allFingers->setValue(int(std::lround(sum / 5 * 100)));
    const auto contact = point["contact"].toArray();
    for (int i = 0; i < 3; ++i) if (!_contact[i]->hasFocus()) _contact[i]->setValue(contact.size() == 3 ? contact[i].toDouble() : 0);
    QStringList parts;
    for (const auto& v : grab["movingParts"].toArray()) parts.append(v.toString());
    if (!selected) _status->setText("This model has no interaction in the mod, so grab points cannot be stored for it. Pick an object from Interactive objects.");
    else if (placing) _status->setText("Click the surface of a moving part in the 3D view. Esc cancels.");
    else _status->setText(QString("%1 point%2 · moving parts: %3%4")
        .arg(points.size()).arg(points.size() == 1 ? "" : "s").arg(parts.isEmpty() ? QString("none") : parts.join(", "))
        .arg(library->active() ? QString() : QString("\nThe preview hand shows on the interaction path (Motion step).")));
    _updating = false;
}
}
