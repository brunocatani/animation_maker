#include "InspectorPages.h"
#include "AnimationDocument.h"
#include "InteractionLibrary.h"
#include "Collision.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

namespace animationmaker {
namespace {
QVBoxLayout* scrolled(QWidget* page) {
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    // Pages fit the panel width; text wraps instead of scrolling sideways.
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body = new QWidget;
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(12, 10, 12, 12);
    layout->setSpacing(8);
    scroll->setWidget(body);
    outer->addWidget(scroll);
    return layout;
}
QGroupBox* group(const QString& title, QVBoxLayout*& inner) {
    auto* box = new QGroupBox(title);
    inner = new QVBoxLayout(box);
    inner->setSpacing(6);
    return box;
}
QString percent(double value) { return QString::number(std::round(value * 1000) / 10) + " %"; }
QString esc(const QString& s) { return s.toHtmlEscaped(); }
void openFolder(const QString& path) { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath())); }
// The selected interaction's runtime profile, empty for plain vanilla models.
QJsonObject profileOf(AnimationDocument* d) {
    if (!d->library()->hasSelection()) return {};
    try { return d->library()->entry(d->library()->selectedId()); } catch (...) { return {}; }
}
QJsonObject summaryOf(AnimationDocument* d) {
    const auto id = d->library()->selectedId();
    for (const auto& v : d->library()->entries()) if (v.toObject()["id"].toString() == id) return v.toObject();
    return {};
}
QString noteFor(AnimationDocument* d, const QString& model, const QString& interaction) {
    for (const auto& v : d->workList().items()) {
        const auto item = v.toObject();
        if (item["model"].toString().compare(model, Qt::CaseInsensitive) == 0 && item["interaction"].toString() == interaction) return item["note"].toString();
    }
    return {};
}
}

// ---------------------------------------------------------------- Overview
OverviewPage::OverviewPage(AnimationDocument* document, ui::Names* names, QWidget* parent)
    : QWidget(parent), _document(document), _names(names) {
    auto* layout = scrolled(this);
    _title = new QLabel;
    _title->setWordWrap(true);
    _title->setStyleSheet("font-size:18px;font-weight:600;color:#e8f4f8;");
    layout->addWidget(_title);
    _path = ui::note("");
    _path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(_path);

    QVBoxLayout* request;
    layout->addWidget(group("Your request", request));
    _mark = new QCheckBox("Marked for changes");
    _mark->setToolTip("Same as the checkbox in the object list");
    request->addWidget(_mark);
    _request = new QPlainTextEdit;
    _request->setPlaceholderText("What should change? For example: grab point too low, door too light, collision misses the handle...");
    _request->setMaximumHeight(90);
    request->addWidget(_request);
    auto* row = new QHBoxLayout;
    _saveRequest = new QPushButton("Save request");
    _saveRequest->setObjectName("Primary");
    _saveRequest->setToolTip("Saves the note and marks the object");
    row->addWidget(_saveRequest);
    _requestStatus = ui::note("");
    row->addWidget(_requestStatus, 1);
    request->addLayout(row);

    QVBoxLayout* game;
    layout->addWidget(group("In the game", game));
    _include = new QCheckBox("Include this object in ROCK Interactive Objects");
    game->addWidget(_include);
    _includeNote = ui::note("");
    game->addWidget(_includeNote);

    QVBoxLayout* how;
    layout->addWidget(group("How it works", how));
    _how = ui::paragraph();
    how->addWidget(_how);

    QVBoxLayout* facts;
    layout->addWidget(group("Details", facts));
    _facts = ui::paragraph();
    facts->addWidget(_facts);
    _warnings = ui::paragraph();
    layout->addWidget(_warnings);
    layout->addStretch();

    connect(_mark, &QCheckBox::clicked, this, [this](bool on) {
        const auto model = _document->state()["model"].toString();
        ui::run(_document, "worklist_toggle", {{"model", model}, {"interaction", _document->library()->selectedId()}, {"marked", on}, {"note", _request->toPlainText()}}, _requestStatus);
    });
    connect(_saveRequest, &QPushButton::clicked, this, [this] {
        const auto model = _document->state()["model"].toString();
        if (ui::run(_document, "worklist_add", {{"model", model}, {"interaction", _document->library()->selectedId()}, {"note", _request->toPlainText()}}, _requestStatus)) {
            _requestStatus->setStyleSheet(QString("color:%1;").arg(ui::kOk));
            _requestStatus->setText("Saved. Agents read it from the work list.");
        }
    });
    connect(_include, &QCheckBox::clicked, this, [this](bool on) {
        const auto summary = summaryOf(_document);
        ui::run(_document, "library_review", {{"id", _document->library()->selectedId()}, {"choice", on ? "keep" : "exclude"},
            {"notes", summary["review"].toObject()["notes"].toString()}}, _includeNote);
    });
    // Door dynamics constants, read from the mod source so the text follows it.
    QFile header(InteractionLibrary::modRoot() + "/src/mechanism/DoorDynamics.h");
    if (header.open(QIODevice::ReadOnly)) {
        QHash<QString, double> p;
        const QRegularExpression field("double\\s+(\\w+)\\{([0-9.]+)\\};");
        for (const auto& line : QString::fromUtf8(header.readAll()).split('\n')) {
            const auto m = field.match(line);
            if (m.hasMatch()) p[m.captured(1)] = m.captured(2).toDouble();
        }
        if (p.contains("maxAcceleration") && p.contains("grabFrequency"))
            _physics = QString("A hand drives the leaf through a spring (%1 Hz). No hand can accelerate the handle edge faster than %2 units/s², "
                               "which is what makes it heavy. Hinge drag (%3 /s) and dry friction (%4 units/s²) slow it, it bounces back %5 at the open stop, "
                               "and it never exceeds %6 full swings per second. Pushing near the hinge moves it less than pushing at the edge.")
                .arg(p["grabFrequency"]).arg(p["maxAcceleration"]).arg(p["viscous"]).arg(p["coulomb"]).arg(percent(p["restitution"])).arg(p["maxSpeed"]);
    }
    connect(document, &AnimationDocument::changed, this, &OverviewPage::refresh);
    refresh();
}

QString OverviewPage::howItWorks(const QJsonObject& p) const {
    const auto kind = p["kind"].toString();
    QStringList items;
    const auto clip = p["clip"].toString("Open");
    const double duration = p["sourceDuration"].toDouble();
    if (!p["instructions"].toString().isEmpty()) items.append(esc(p["instructions"].toString()));
    if (kind == "Press") {
        items.append(QString("Press it with a fingertip or the palm. The button travels %1 units; at the end the game's own activation runs, so its scripts do the rest.")
            .arg(p["pressTravel"].toDouble(1)));
    } else if (kind == "CoveredButton") {
        items.append("Lift the cover by its lip; once it is clear, press the exposed button. The game's own activation runs at the end of the press.");
    } else if (kind == "Pump") {
        items.append("Grab the handle and pump it along the vanilla motion.");
    } else if (kind == "Grab") {
        const bool door = summaryOf(_document)["category"].toString() == "Doors & gates";
        const QString part = door ? "leaf" : "part";
        items.append(QString("<b>Activate</b> plays the vanilla “%1” animation (%2 s), exactly as without the mod.").arg(esc(clip)).arg(duration, 0, 'f', 2));
        const auto leaves = p["leaves"].toArray();
        const int sites = int(p["grabSites"].toArray().size());
        const double handle = leaves.isEmpty() ? p["startingEnd"].toDouble() : leaves[0].toObject()["start"].toDouble();
        if (sites > 0 && handle > .001)
            items.append(QString("<b>Grab the handle</b> (%1 grab spot%2). Up to %3 the hand turns the handle and unlatches it along the vanilla path; past that the %4 swings freely.")
                .arg(sites).arg(sites == 1 ? "" : "s").arg(percent(handle), part));
        else if (sites > 0)
            items.append(QString("<b>Grab the handle</b> (%1 grab spot%2) and push or pull; the %3 follows your hand along its path.").arg(sites).arg(sites == 1 ? "" : "s").arg(part));
        items.append(QString("<b>Once open</b>, grab the %1 anywhere or push it with your hands' collision.").arg(part));
        if (!_physics.isEmpty()) items.append("<b>Heavy:</b> " + esc(_physics));
        const double settle = p["settlingStart"].toDouble(1);
        if (settle > 0 && settle < 1) items.append(QString("Swung past %1 it finishes opening along the vanilla end motion.").arg(percent(settle)));
        if (handle > .001) items.append("Closed below its handle phase, it re-latches along the vanilla motion.");
        if (leaves.size() > 1) {
            QStringList rows;
            for (int i = 0; i < leaves.size(); ++i) {
                const auto leaf = leaves[i].toObject();
                rows.append(QString("leaf %1 (%2) %3").arg(i + 1).arg(esc(leaf["panel"].toString()))
                    .arg(leaf["latched"].toBool(true) ? QString("is latched until %1").arg(percent(leaf["start"].toDouble())) : QString("swings free from closed")));
            }
            items.append(QString("<b>Double door:</b> each leaf moves on its own; ") + rows.join("; ") + ". Activate still opens both.");
        }
        if (p["special"].toString().isEmpty())
            items.append("<b>Try it:</b> press <i>Test physics</i> at the right of the timeline to grab and push it with the mod's own physics.");
    }
    return "<ul style='margin-left:-20px'><li>" + items.join("</li><li>") + "</li></ul>";
}

void OverviewPage::refresh() {
    if (_document->busy()) return;
    const auto state = _document->state();
    const auto model = state["model"].toString();
    const auto id = _document->library()->selectedId();
    const auto signature = model + "|" + id + "|" + QString::number(_document->library()->entriesRevision()) + "|" +
        QString::fromUtf8(QJsonDocument(_document->workList().items()).toJson(QJsonDocument::Compact)) + "|" +
        QString::fromUtf8(QJsonDocument(state["collision"].toObject()["vanilla"].toArray()).toJson(QJsonDocument::Compact));
    if (signature == _shown) return;
    const bool objectChanged = _shown.section('|', 0, 1) != model + "|" + id;
    _shown = signature;
    if (model.isEmpty()) {
        _title->setText("No object open");
        _path->setText("Pick an object in the list on the left.");
        return;
    }
    const auto profile = profileOf(_document);
    const auto summary = summaryOf(_document);
    _title->setText(_names->title(model));
    _path->setText(model + (id.isEmpty() ? QString() : "  ·  " + id));
    const bool marked = _document->marked(model, id);
    _mark->setChecked(marked);
    if (objectChanged || !_request->hasFocus()) _request->setPlainText(noteFor(_document, model, id));
    if (objectChanged) { _requestStatus->clear(); _includeNote->setStyleSheet(QString("color:%1;").arg(ui::kMuted)); }

    if (profile.isEmpty()) {
        _include->setEnabled(false);
        _include->setChecked(false);
        _includeNote->setText("This model has no interaction in the mod yet. Mark it and describe what it should do.");
        QStringList clips;
        for (const auto& c : _document->clips()) clips.append(QString("%1 (%2 s)").arg(esc(c.name)).arg(c.stop - c.start, 0, 'f', 2));
        _how->setText(clips.isEmpty() ? QString("A static model: no animation to drive.")
                                      : "Vanilla animations: " + clips.join(", ") + ". Play them with the timeline below.");
    } else {
        const bool enabled = summary["enabled"].toBool();
        _include->setEnabled(enabled);
        _include->setChecked(summary["requestedEnabled"].toBool());
        _includeNote->setText(enabled ? "Saved as your review choice. An agent applies it to the mod; it does not change the game by itself."
                                      : esc(summary["reason"].toString()));
        _how->setText(howItWorks(profile));
    }
    QStringList facts;
    const auto records = _names->records(model);
    facts.append("<b>Base records:</b> " + (records.isEmpty() ? QString("none (part of another model)") : esc(records.join(", "))));
    if (!profile.isEmpty()) {
        facts.append("<b>Type:</b> " + esc(profile["kind"].toString()) + " · " + esc(summary["category"].toString()));
        const auto parts = _document->library()->movingParts();
        facts.append("<b>Moving parts:</b> " + (parts.isEmpty() ? QString("none") : esc(parts.join(", "))));
        facts.append(QString("<b>Grab spots:</b> %1 generated, %2 placed by you").arg(profile["grabSites"].toArray().size()).arg(summary["grabPoints"].toInt()));
    }
    QStringList collision;
    for (const auto& v : state["collision"].toObject()["vanilla"].toArray()) {
        const auto body = v.toObject();
        collision.append(QString("%1: %2 hull%3, %4, %5").arg(esc(body["node"].toString())).arg(body["hulls"].toInt())
            .arg(body["hulls"].toInt() == 1 ? "" : "s").arg(esc(body["layerName"].toString()), esc(body["motion"].toString())));
    }
    facts.append("<b>Game collision:</b> " + (collision.isEmpty() ? QString("none") : collision.join("; ")));
    _facts->setText(facts.join("<br>"));
    QStringList warnings;
    for (const auto& w : state["library"].toObject()["warnings"].toArray()) warnings.append(esc(w.toString()));
    _warnings->setText(warnings.isEmpty() ? QString() : QString("<span style='color:%1'>%2</span>").arg(ui::kWarn, warnings.join("<br>")));
}

// ------------------------------------------------------------------ Motion
MotionPage::MotionPage(AnimationDocument* document, QWidget* parent) : QWidget(parent), _document(document) {
    auto* layout = scrolled(this);
    _intro = ui::note("");
    layout->addWidget(_intro);
    QVBoxLayout* source;
    layout->addWidget(group("Preview", source));
    _path = new QRadioButton("Interaction path: what the mod drives (0 % closed, 100 % open)");
    _clip = new QRadioButton("Vanilla animation clip, untouched");
    source->addWidget(_path);
    source->addWidget(_clip);
    source->addWidget(ui::note("Scrub or play with the timeline under the 3D view. Grab points stay visible in both."));
    QVBoxLayout* phases;
    layout->addWidget(group("Phases", phases));
    _phases = new QTreeWidget;
    _phases->setHeaderLabels({"Phase", "Range", "What happens"});
    _phases->setRootIsDecorated(false);
    _phases->setMinimumHeight(120);
    _phases->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    _phases->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    _phases->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    phases->addWidget(_phases);
    QVBoxLayout* clips;
    layout->addWidget(group("Vanilla clips in this model", clips));
    _clips = new QListWidget;
    _clips->setMaximumHeight(130);
    clips->addWidget(_clips);
    auto* details = new QTabWidget;
    _targets = new QTreeWidget;
    _targets->setHeaderLabels({"Animated node", "Controller"});
    _targets->setRootIsDecorated(false);
    details->addTab(_targets, "Animated nodes");
    _events = new QTreeWidget;
    _events->setHeaderLabels({"Seconds", "Event"});
    _events->setRootIsDecorated(false);
    details->addTab(_events, "Events");
    auto* sourceScroll = new QScrollArea;
    sourceScroll->setWidgetResizable(true);
    _source = ui::paragraph();
    _source->setTextFormat(Qt::PlainText);
    sourceScroll->setWidget(_source);
    details->addTab(sourceScroll, "Source details");
    details->setMinimumHeight(220);
    layout->addWidget(details, 1);

    connect(_path, &QRadioButton::clicked, this, [this] { if (!_updating) ui::run(_document, "library_mode", {{"active", true}}); });
    connect(_clip, &QRadioButton::clicked, this, [this] {
        if (_updating) return;
        const int clip = std::max(0, _document->state()["clip"].toInt());
        ui::run(_document, "select_clip", {{"index", clip}});
    });
    connect(_clips, &QListWidget::currentRowChanged, this, [this](int row) { if (!_updating && row >= 0) ui::run(_document, "select_clip", {{"index", row}}); });
    connect(_events, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        ui::run(_document, "seek", {{"seconds", item->data(0, Qt::UserRole).toDouble()}});
    });
    connect(document, &AnimationDocument::changed, this, &MotionPage::refresh);
    refresh();
}

void MotionPage::refresh() {
    if (_document->busy()) return;
    const auto state = _document->state();
    const bool library = _document->library()->active();
    const auto signature = state["model"].toString() + "|" + _document->library()->selectedId() + "|" + QString::number(state["clip"].toInt()) + "|" +
        QString::number(library) + "|" + QString::number(_document->clips().size());
    if (signature == _shown) return;
    _shown = signature;
    _updating = true;
    const auto profile = profileOf(_document);
    _path->setEnabled(!profile.isEmpty());
    _clip->setEnabled(!_document->clips().isEmpty());
    _path->setChecked(library);
    _clip->setChecked(!library);
    _intro->setText(profile.isEmpty()
        ? "This model has no interaction in the mod, so only its vanilla clips can be previewed."
        : "The mod never invents motion: every part follows the vanilla animation, sampled into a 0-100 % path. Hands decide how far along it the object is.");
    _phases->clear();
    const auto add = [&](const QString& phase, const QString& range, const QString& meaning) {
        auto* row = new QTreeWidgetItem(_phases, {phase, range, meaning});
        row->setToolTip(2, meaning);
        row->setToolTip(0, phase);
    };
    if (!profile.isEmpty()) {
        const auto kind = profile["kind"].toString();
        if (kind == "Grab") {
            const auto leaves = profile["leaves"].toArray();
            const double settle = profile["settlingStart"].toDouble(1) > 0 && profile["settlingStart"].toDouble(1) < 1 ? profile["settlingStart"].toDouble() : 1.;
            if (leaves.size() <= 1) {
                const double start = leaves.isEmpty() ? profile["startingEnd"].toDouble() : leaves[0].toObject()["start"].toDouble();
                if (start > .001) add("Handle / latch", "0 - " + percent(start), "Follows the hand exactly");
                add("Free swing", percent(start) + " - " + percent(settle), "Heavy; push or grab anywhere");
                if (settle < 1) add("Finish opening", percent(settle) + " - 100 %", "Vanilla end motion plays");
            } else {
                for (int i = 0; i < leaves.size(); ++i) {
                    const auto leaf = leaves[i].toObject();
                    const double start = leaf["start"].toDouble();
                    const bool latched = leaf["latched"].toBool(true);
                    add(QString("Leaf %1: %2").arg(i + 1).arg(leaf["panel"].toString()), latched ? "0 - " + percent(start) : QString("-"),
                        latched ? "Latched; the handle frees it" : "Not latched; free from closed");
                    add(QString("Leaf %1 swing").arg(i + 1), percent(latched ? start : 0) + " - " + percent(settle), "Heavy; moves on its own");
                }
            }
        } else if (kind == "Press" || kind == "CoveredButton") {
            add("Press", "0 - 100 %", QString("%1 units of travel; the game's activation fires at the end").arg(profile["pressTravel"].toDouble(1)));
        } else {
            add("Motion", "0 - 100 %", "Follows the hand");
        }
    }
    _clips->clear();
    for (const auto& clip : _document->clips()) _clips->addItem(QString("%1   ·   %2 s").arg(clip.name).arg(clip.stop - clip.start, 0, 'f', 3));
    _clips->setCurrentRow(library ? -1 : state["clip"].toInt());
    _targets->clear();
    _events->clear();
    if (const auto* clip = _document->clip()) {
        for (const auto& v : clip->targets) {
            const auto t = v.toObject();
            auto* row = new QTreeWidgetItem(_targets, {t["node"].toString(), t["controller"].toString()});
            row->setToolTip(0, t["diagnostic"].toString());
            if (!t["diagnostic"].toString().isEmpty()) row->setForeground(0, QColor(ui::kWarn));
        }
        for (const auto& v : clip->events) {
            const auto e = v.toObject();
            auto* row = new QTreeWidgetItem(_events, {QString::number(e["seconds"].toDouble(), 'f', 3), e["text"].toString()});
            row->setData(0, Qt::UserRole, e["seconds"].toDouble());
        }
    }
    QStringList diagnostics, graphs;
    for (const auto& d : state["diagnostics"].toArray()) diagnostics.append(d.toString());
    if (const auto* c = _document->clip()) diagnostics += c->diagnostics;
    for (const auto& g : state["graphs"].toArray()) graphs.append(g.toString());
    _source->setText("SOURCE FILE\n" + state["asset"].toString() + "\n\nBEHAVIOUR GRAPHS\n" + (graphs.isEmpty() ? QString("none") : graphs.join('\n')) +
        "\n\nREPLAY NOTES\n" + (diagnostics.isEmpty() ? QString("Embedded controllers replay offline. Events are listed, not executed.") : diagnostics.join("\n\n")));
    _updating = false;
}

// --------------------------------------------------------------- Collision
CollisionPage::CollisionPage(AnimationDocument* document, QWidget* parent) : QWidget(parent), _document(document) {
    auto* layout = scrolled(this);
    layout->addWidget(ui::note("Collision is what hands and thrown objects bump into. Check the game's own collision, generate a tighter one "
                               "from the mesh, look at it on the model (it follows the animation), then build the NIF with Elric."));
    auto* viewRow = new QHBoxLayout;
    viewRow->addWidget(new QLabel("Show on model"));
    _view = new QComboBox;
    _view->addItem("Nothing", "off");
    _view->addItem("Game collision (orange)", "vanilla");
    _view->addItem("Generated (cyan)", "generated");
    _view->addItem("Both", "both");
    _view->addItem("Exported NIF (cyan)", "exported");
    viewRow->addWidget(_view, 1);
    layout->addLayout(viewRow);
    QVBoxLayout* vanilla;
    layout->addWidget(group("Game collision", vanilla));
    _vanilla = ui::paragraph();
    vanilla->addWidget(_vanilla);

    QVBoxLayout* parts;
    layout->addWidget(group("Generate replacement", parts));
    parts->addWidget(ui::note("One body per part: moving parts carry their own so they move with the animation. Untick a part to keep its current "
                              "collision; untick a mesh piece to leave it out of the hulls."));
    _parts = new QTreeWidget;
    _parts->setHeaderLabels({"Part / mesh piece", "Result"});
    _parts->setMinimumHeight(150);
    _parts->setIndentation(14);
    _parts->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    _parts->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    parts->addWidget(_parts);
    auto* partForm = new QFormLayout;
    _partTitle = new QLabel("-");
    partForm->addRow("Selected part", _partTitle);
    _layer = new QComboBox;
    for (int l : {1, 2, 4, 10, 29}) _layer->addItem(QString("%1  %2").arg(l).arg(layerName(l)), l);
    _layer->setToolTip("Havok layer. Moving door and lid parts use 2 (animated static), static frames 1, loose objects 4 (clutter).");
    partForm->addRow("Layer", _layer);
    _mass = new QDoubleSpinBox;
    _mass->setRange(.1, 10000);
    _mass->setDecimals(1);
    _mass->setSuffix(" kg");
    _mass->setKeyboardTracking(false);
    _mass->setToolTip("Body mass written into the NIF");
    partForm->addRow("Mass", _mass);
    parts->addLayout(partForm);
    auto* form = new QFormLayout;
    _pieces = new QSpinBox;
    _pieces->setRange(1, 8);
    _pieces->setToolTip("Most convex pieces per part. More pieces follow the shape closer.");
    form->addRow("Pieces per part", _pieces);
    _concavity = new QDoubleSpinBox;
    _concavity->setRange(.05, 10);
    _concavity->setSingleStep(.25);
    _concavity->setSuffix(" units");
    _concavity->setToolTip("How far the mesh may dent inward before a piece is cut in two.");
    form->addRow("Allowed dent", _concavity);
    _tolerance = new QDoubleSpinBox;
    _tolerance->setRange(.05, 10);
    _tolerance->setSingleStep(.25);
    _tolerance->setSuffix(" units");
    _tolerance->setToolTip("Largest gap allowed between a hull and the mesh surface.");
    form->addRow("Hull fit", _tolerance);
    parts->addLayout(form);
    auto* buttons = new QHBoxLayout;
    _generate = new QPushButton("Generate hulls");
    _generate->setObjectName("Primary");
    buttons->addWidget(_generate);
    auto* clear = new QPushButton("Clear");
    buttons->addWidget(clear);
    buttons->addStretch();
    parts->addLayout(buttons);
    _result = ui::paragraph();
    parts->addWidget(_result);

    QVBoxLayout* exporting;
    layout->addWidget(group("Build the NIF", exporting));
    exporting->addWidget(ui::note("Writes exports/collision/<model path> in Animation Maker: the original mesh with the ticked parts' collision "
                                  "replaced, run through Bethesda's Elric. Nothing is copied into the mod."));
    auto* warning = ui::paragraph();
    warning->setText(QString("<span style='color:%1'>Moving parts: Elric stores generated bodies with the mass above, while the game's own doors use "
                             "infinite-mass bodies. Test an exported door in game before using it.</span>").arg(ui::kWarn));
    exporting->addWidget(warning);
    auto* exportRow = new QHBoxLayout;
    _export = new QPushButton("Build NIF with Elric");
    exportRow->addWidget(_export);
    auto* folder = new QPushButton("Open folder");
    exportRow->addWidget(folder);
    exportRow->addStretch();
    exporting->addLayout(exportRow);
    _exportStatus = ui::paragraph();
    exporting->addWidget(_exportStatus);
    _log = new QPlainTextEdit;
    _log->setReadOnly(true);
    _log->setMaximumHeight(90);
    _log->setPlaceholderText("Export progress");
    exporting->addWidget(_log);
    _status = ui::note("");
    layout->addWidget(_status);
    layout->addStretch();

    connect(_view, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { if (!_updating) ui::run(_document, "collision_view", {{"mode", _view->currentData().toString()}}, _status); });
    connect(_pieces, &QSpinBox::editingFinished, this, [this] { ui::run(_document, "collision_settings", {{"maxPieces", _pieces->value()}}, _status); });
    connect(_concavity, &QDoubleSpinBox::editingFinished, this, [this] { ui::run(_document, "collision_settings", {{"concavity", _concavity->value()}}, _status); });
    connect(_tolerance, &QDoubleSpinBox::editingFinished, this, [this] { ui::run(_document, "collision_settings", {{"hullTolerance", _tolerance->value()}}, _status); });
    connect(_generate, &QPushButton::clicked, this, [this] {
        ui::run(_document, "collision_settings", {{"maxPieces", _pieces->value()}, {"concavity", _concavity->value()}, {"hullTolerance", _tolerance->value()}}, _status);
        setCursor(Qt::WaitCursor);
        if (ui::run(_document, "collision_generate", {}, _status)) _status->clear();
        unsetCursor();
    });
    connect(clear, &QPushButton::clicked, this, [this] { ui::run(_document, "collision_clear", {}, _status); });
    connect(_export, &QPushButton::clicked, this, [this] { if (ui::run(_document, "collision_export", {}, _status)) _status->clear(); });
    connect(folder, &QPushButton::clicked, this, [this] {
        const auto out = _document->state()["collision"].toObject()["exportOutput"].toString();
        openFolder(out.isEmpty() ? _document->root() + "/exports" : out);
    });
    connect(_parts, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (_updating || !item) return;
        _currentNode = item->data(0, Qt::UserRole).toString();
        _shownParts.clear();
        refresh();
    });
    connect(_layer, qOverload<int>(&QComboBox::activated), this, [this] {
        if (!_currentNode.isEmpty()) ui::run(_document, "collision_part", {{"node", _currentNode}, {"layer", _layer->currentData().toInt()}}, _status);
    });
    connect(_mass, &QDoubleSpinBox::editingFinished, this, [this] {
        if (!_currentNode.isEmpty()) ui::run(_document, "collision_part", {{"node", _currentNode}, {"mass", _mass->value()}}, _status);
    });
    connect(_parts, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (_updating || column != 0) return;
        const auto node = item->data(0, Qt::UserRole).toString();
        const auto shape = item->data(0, Qt::UserRole + 1).toString();
        QJsonObject params{{"node", node}};
        if (shape.isEmpty()) params["enabled"] = item->checkState(0) == Qt::Checked;
        else { params["shape"] = shape; params["include"] = item->checkState(0) == Qt::Checked; }
        ui::run(_document, "collision_part", params, _status);
    });
    connect(document, &AnimationDocument::changed, this, &CollisionPage::refresh);
    refresh();
}

void CollisionPage::refresh() {
    if (_document->busy()) return;
    const auto c = _document->state()["collision"].toObject();
    _updating = true;
    for (int i = 0; i < _view->count(); ++i) if (_view->itemData(i).toString() == c["view"].toString()) _view->setCurrentIndex(i);
    const auto settings = c["settings"].toObject();
    if (!_pieces->hasFocus()) _pieces->setValue(settings["maxPieces"].toInt(8));
    if (!_concavity->hasFocus()) _concavity->setValue(settings["concavity"].toDouble(.5));
    if (!_tolerance->hasFocus()) _tolerance->setValue(settings["hullTolerance"].toDouble(.5));
    QStringList bodies;
    for (const auto& v : c["vanilla"].toArray()) {
        const auto b = v.toObject();
        bodies.append(QString("<b>%1</b>: %2 hull%3, %4 points · %5 · %6").arg(esc(b["node"].toString())).arg(b["hulls"].toInt())
            .arg(b["hulls"].toInt() == 1 ? "" : "s").arg(b["points"].toInt()).arg(esc(b["layerName"].toString()), esc(b["motion"].toString())));
    }
    for (const auto& n : c["notes"].toArray()) bodies.append(QString("<span style='color:%1'>%2</span>").arg(ui::kWarn, esc(n.toString())));
    _vanilla->setText(bodies.isEmpty() ? QString("This model has no collision of its own.") : bodies.join("<br>"));

    const auto parts = c["parts"].toArray();
    const auto signature = QString::fromUtf8(QJsonDocument(parts).toJson(QJsonDocument::Compact));
    if (signature != _shownParts) {
        _shownParts = signature;
        bool known = false;
        for (const auto& v : parts) known |= v.toObject()["node"].toString() == _currentNode;
        if (!known) _currentNode = parts.isEmpty() ? QString() : parts[0].toObject()["node"].toString();
        _parts->clear();
        QStringList results;
        for (const auto& v : parts) {
            const auto part = v.toObject();
            const auto node = part["node"].toString();
            auto* item = new QTreeWidgetItem(_parts, {node + (part["moving"].toBool() ? "  (moving)" : part["block"].toInt() == 0 ? "  (frame)" : "")});
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setCheckState(0, part["enabled"].toBool() ? Qt::Checked : Qt::Unchecked);
            item->setData(0, Qt::UserRole, node);
            item->setToolTip(0, QString("Layer %1 · %2 kg").arg(layerName(part["layer"].toInt())).arg(part["mass"].toDouble()));
            const auto report = part["report"].toObject();
            if (report.contains("error")) item->setText(1, report["error"].toString());
            else if (report.contains("hulls")) item->setText(1, QString("%1 hulls").arg(report["hulls"].toInt()));
            if (node == _currentNode) {
                _parts->setCurrentItem(item);
                _partTitle->setText(node);
                const int current = part["layer"].toInt();
                if (_layer->findData(current) < 0) _layer->addItem(QString("%1  %2").arg(current).arg(layerName(current)), current);
                _layer->setCurrentIndex(_layer->findData(current));
                if (!_mass->hasFocus()) _mass->setValue(part["mass"].toDouble(20));
            }
            QStringList excluded;
            for (const auto& e : part["excluded"].toArray()) excluded.append(e.toString());
            for (const auto& s : part["shapes"].toArray()) {
                auto* child = new QTreeWidgetItem(item, {s.toString()});
                child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                child->setCheckState(0, excluded.contains(s.toString()) ? Qt::Unchecked : Qt::Checked);
                child->setData(0, Qt::UserRole, node);
                child->setData(0, Qt::UserRole + 1, s.toString());
            }
            if (report.contains("hulls"))
                results.append(QString("<b>%1</b>: %2 hulls from %3 triangles, %4 cuts, largest remaining dent %5 units%6").arg(esc(node)).arg(report["hulls"].toInt())
                    .arg(report["triangles"].toInt()).arg(report["cuts"].toInt()).arg(report["worstConcavity"].toDouble(), 0, 'f', 2)
                    .arg(report["budgetLimited"].toBool() ? " (piece limit reached)" : ""));
        }
        _parts->expandAll();
        _result->setText(results.join("<br>"));
        _layer->setEnabled(!_currentNode.isEmpty());
        _mass->setEnabled(!_currentNode.isEmpty());
        if (_currentNode.isEmpty()) _partTitle->setText("-");
    }
    const bool exporting = c["exporting"].toBool();
    _export->setEnabled(!exporting);
    _export->setText(exporting ? "Building..." : "Build NIF with Elric");
    _generate->setEnabled(!exporting);
    const auto status = c["exportStatus"].toString();
    const bool failed = status.startsWith("Export failed") || status.startsWith("Python");
    _exportStatus->setText(status.isEmpty() ? (c["exportOutput"].toString().isEmpty() ? QString() : "Previous export: " + esc(c["exportOutput"].toString()))
                                            : QString("<span style='color:%1'>%2</span>").arg(failed ? ui::kWarn : exporting ? ui::kAccent : ui::kOk, esc(status)));
    if (_log->toPlainText() != c["exportLog"].toString()) _log->setPlainText(c["exportLog"].toString());
    _updating = false;
}

// ------------------------------------------------------------------ Export
ExportPage::ExportPage(AnimationDocument* document, QWidget* parent) : QWidget(parent), _document(document) {
    auto* layout = scrolled(this);
    layout->addWidget(ui::note("Nothing here changes the game directly. These are the files the mod and agents use, and how each one reaches the game."));
    const auto block = [&](const QString& title, QLabel*& label, const QList<QPair<QString, std::function<void()>>>& actions) {
        QVBoxLayout* inner;
        layout->addWidget(group(title, inner));
        label = ui::paragraph();
        inner->addWidget(label);
        auto* row = new QHBoxLayout;
        for (const auto& action : actions) {
            auto* b = new QPushButton(action.first);
            row->addWidget(b);
            connect(b, &QPushButton::clicked, this, action.second);
        }
        row->addStretch();
        inner->addLayout(row);
    };
    block("Grab points", _grab, {{"Open folder", [this] { openFolder(_document->library()->grabState()["file"].toString()); }}});
    block("Collision NIF", _collision, {{"Open folder", [this] {
        const auto out = _document->state()["collision"].toObject()["exportOutput"].toString();
        openFolder(out.isEmpty() ? _document->root() + "/exports" : out); }}});
    block("Your marks and requests", _marks, {{"Open folder", [this] { openFolder(_document->workList().path()); }}});
    block("Include / exclude choices", _choices, {{"Open folder", [this] { openFolder(_document->library()->state()["reviewFolder"].toString()); }}});
    QVBoxLayout* snapshot;
    layout->addWidget(group("Snapshot", snapshot));
    snapshot->addWidget(ui::note("A JSON record of the open object, clip, time and pose, for debugging or for an agent."));
    auto* snap = new QPushButton("Export inspection snapshot");
    snapshot->addWidget(snap);
    _status = ui::note("");
    layout->addWidget(_status);
    layout->addStretch();
    connect(snap, &QPushButton::clicked, this, [this] {
        try {
            const auto r = _document->execute({{"method", "export"}, {"params", QJsonObject{}}});
            _status->setText("Saved " + r["path"].toString());
        } catch (const std::exception& e) { _status->setText(QString::fromUtf8(e.what())); }
    });
    connect(document, &AnimationDocument::changed, this, &ExportPage::refresh);
    refresh();
}

void ExportPage::refresh() {
    if (_document->busy()) return;
    const auto state = _document->state();
    const auto id = _document->library()->selectedId();
    const auto c = state["collision"].toObject();
    const auto signature = state["model"].toString() + "|" + id + "|" + QString::number(_document->library()->entriesRevision()) + "|" +
        c["exportOutput"].toString() + c["exportStatus"].toString() + "|" + QString::number(_document->workList().items().size());
    if (signature == _shown) return;
    _shown = signature;
    const auto profile = profileOf(_document);
    if (profile.isEmpty()) {
        _grab->setText("This model has no interaction in the mod, so it has no grab points.");
    } else {
        int imported = 0;
        for (const auto& s : profile["grabSites"].toArray()) imported += s.toObject()["source"].toString() == "animation-maker";
        const int placed = int(_document->library()->grabState()["points"].toArray().size());
        _grab->setText(QString("%1 point%2 placed by you, saved at once to <code>%3</code>.<br>In the mod now: %4.<br>"
                               "To use them in game, the mod imports that file with <code>tools/import_maker_grab_points.py</code> and is rebuilt. "
                               "Mark the object and ask an agent, or run it yourself.")
            .arg(placed).arg(placed == 1 ? "" : "s").arg(esc(_document->library()->grabState()["file"].toString()))
            .arg(imported > 0 ? QString("%1 of your points").arg(imported) : QString("generated grab spots only")));
    }
    const auto out = c["exportOutput"].toString();
    _collision->setText(out.isEmpty() ? QString("Not built yet. Generate hulls in the Collision step, then build the NIF.")
                                      : QString("Built: <code>%1</code><br>To ship it, copy it into the mod's <code>assets/Meshes</code> at the same path and test in game.").arg(esc(out)));
    _marks->setText(QString("%1 object%2 marked. Saved at once to <code>%3</code>; saved sessions keep their own copy.")
        .arg(_document->workList().items().size()).arg(_document->workList().items().size() == 1 ? "" : "s").arg(esc(_document->workList().path())));
    _choices->setText(QString("Your include/exclude ticks and notes: <code>%1/reviews.json</code>. An agent applies them to the mod's profiles; they do not change the game by themselves.")
        .arg(esc(_document->library()->state()["reviewFolder"].toString())));
}
}
