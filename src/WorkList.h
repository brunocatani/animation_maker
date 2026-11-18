#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace animationmaker {
// Objects the user marked for agent work in the current session, each with a
// free-text request. Saved on every change so an agent can read it while the
// Maker stays open; session files carry a copy and restore it on open.
class WorkList final {
public:
    explicit WorkList(QString path);
    void load();
    QJsonArray items() const { return _items; }
    void replace(const QJsonArray& items);
    // Adds or updates the entry for this model and interaction.
    int add(const QString& model, const QString& interaction, const QString& title, const QString& note);
    void remove(int index);
    void setNote(int index, const QString& note);
    void clear();
    QString path() const { return _path; }
private:
    void save() const;
    QString _path;
    QJsonArray _items;
};
}
