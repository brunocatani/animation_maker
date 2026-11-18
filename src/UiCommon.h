#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
class QLabel;
class QWidget;

namespace animationmaker {
class AnimationDocument;
// Shared helpers for the studio panels.
namespace ui {
// "CapsuleIntWallExSmRDoor01.nif" -> "Capsule Int Wall Ex Sm R Door01".
QString readable(QString name);
// Display names per model key (lower-case path), from the prepared file
// name; base record lines for details and search.
class Names {
public:
    void rebuild(const QJsonArray& catalog);
    QString title(const QString& model) const;
    QStringList records(const QString& model) const; // "FormID EditorID" lines.
private:
    QHash<QString, QString> _titles;
    QHash<QString, QStringList> _records;
};
// Runs a document command; errors go to `status` (or the window status bar).
bool run(AnimationDocument*, const QString& method, const QJsonObject& params = {}, QLabel* status = nullptr);
QLabel* heading(const QString& text);
QLabel* note(const QString& text);
QLabel* paragraph();
// Colours shared by panels and the viewport.
inline constexpr const char* kAccent = "#7fd3e0";
inline constexpr const char* kOk = "#72e0a8";
inline constexpr const char* kWarn = "#f0b26b";
inline constexpr const char* kMuted = "#8aa0ac";
}
}
