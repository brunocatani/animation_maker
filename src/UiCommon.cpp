#include "UiCommon.h"
#include "AnimationDocument.h"
#include <QFileInfo>
#include <QLabel>
#include <QMainWindow>
#include <QRegularExpression>
#include <QStatusBar>
#include <stdexcept>

namespace animationmaker::ui {
QString readable(QString name) {
    name.remove(QRegularExpression("\\.nif$", QRegularExpression::CaseInsensitiveOption));
    name.replace('_', ' ');
    name.replace(QRegularExpression("([a-z])([A-Z])"), "\\1 \\2");
    return name.trimmed();
}
void Names::rebuild(const QJsonArray& catalog) {
    _titles.clear();
    _records.clear();
    for (const auto& value : catalog) {
        const auto row = value.toObject();
        const auto model = row["model"].toString().toLower();
        QStringList lines;
        for (const auto& r : row["records"].toArray()) {
            const auto record = r.toObject();
            lines.append(record["formId"].toString() + "  " + record["editorId"].toString());
        }
        _records[model] = lines;
        // The file name names the mesh; base records are often unrelated
        // placements (quest targets, empty variants) and stay in the details.
        const auto file = QFileInfo(row["asset"].toString().isEmpty() ? row["model"].toString() : row["asset"].toString()).completeBaseName();
        _titles[model] = readable(file);
    }
}
QString Names::title(const QString& model) const {
    return _titles.value(model.toLower(), readable(QFileInfo(model).completeBaseName()));
}
QStringList Names::records(const QString& model) const { return _records.value(model.toLower()); }

bool run(AnimationDocument* document, const QString& method, const QJsonObject& params, QLabel* status) {
    try {
        document->execute({{"method", method}, {"params", params}});
        return true;
    } catch (const std::exception& e) {
        const auto message = QString::fromUtf8(e.what());
        if (status) {
            status->setText(message);
            status->setStyleSheet(QString("color:%1;").arg(kWarn));
        } else if (auto* window = qobject_cast<QMainWindow*>(document->parent())) {
            window->statusBar()->showMessage(message, 8000);
        }
        return false;
    }
}
QLabel* heading(const QString& text) {
    auto* label = new QLabel(text);
    label->setStyleSheet("font-size:13px;font-weight:600;color:#cfe6ee;padding-top:6px;");
    return label;
}
QLabel* note(const QString& text) {
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    label->setStyleSheet(QString("color:%1;").arg(kMuted));
    return label;
}
QLabel* paragraph() {
    auto* label = new QLabel;
    label->setWordWrap(true);
    label->setTextFormat(Qt::RichText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    return label;
}
}
