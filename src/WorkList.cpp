#include "WorkList.h"
#include "GripPose.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

namespace animationmaker {
namespace {
constexpr int kMaximumItems = 500;
QJsonObject validated(const QJsonValue& value) {
    const auto item = value.toObject();
    gripRequire(!item["model"].toString().isEmpty(), "Work list entry needs a model");
    gripRequire(item["note"].toString().size() <= 4000, "Work list note is too long");
    return {{"model", item["model"].toString()}, {"interaction", item["interaction"].toString()},
            {"title", item["title"].toString()}, {"note", item["note"].toString()}};
}
}
WorkList::WorkList(QString path) : _path(std::move(path)) {}
void WorkList::load() {
    _items = {};
    if (!QFile::exists(_path)) return;
    const auto data = readGripJson(_path);
    gripRequire(data["format"] == "animation-maker-work-list" && data["version"].toInt() == 1, "Unsupported work list");
    replace(data["items"].toArray());
}
void WorkList::replace(const QJsonArray& items) {
    gripRequire(items.size() <= kMaximumItems, "Work list is too long");
    QJsonArray result;
    for (const auto& value : items) result.append(validated(value));
    _items = result;
    save();
}
int WorkList::add(const QString& model, const QString& interaction, const QString& title, const QString& note) {
    const auto entry = validated(QJsonObject{{"model", model}, {"interaction", interaction}, {"title", title}, {"note", note}});
    for (int i = 0; i < _items.size(); ++i) {
        auto existing = _items[i].toObject();
        if (existing["model"] != entry["model"] || existing["interaction"] != entry["interaction"]) continue;
        if (!note.isEmpty()) existing["note"] = note;
        if (!title.isEmpty()) existing["title"] = title;
        _items[i] = existing;
        save();
        return i;
    }
    gripRequire(_items.size() < kMaximumItems, "Work list is full");
    _items.append(entry);
    save();
    return int(_items.size() - 1);
}
void WorkList::remove(int index) {
    gripRequire(index >= 0 && index < _items.size(), "Choose a work list entry");
    _items.removeAt(index);
    save();
}
void WorkList::setNote(int index, const QString& note) {
    gripRequire(index >= 0 && index < _items.size(), "Choose a work list entry");
    gripRequire(note.size() <= 4000, "Work list note is too long");
    auto item = _items[index].toObject();
    item["note"] = note;
    _items[index] = item;
    save();
}
void WorkList::clear() {
    _items = {};
    save();
}
void WorkList::save() const {
    QDir().mkpath(QFileInfo(_path).absolutePath());
    writeGripJson(_path, {{"format", "animation-maker-work-list"}, {"version", 1}, {"items", _items}});
}
}
