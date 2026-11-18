#include "CatalogIndex.h"
#include "model/nifmodel.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QTextStream>
#include <QDateTime>
#include <stdexcept>

namespace animationmaker {
int indexCatalog(const QString& root){
    const auto catalogPath=QDir(root).filePath("local/catalog.json");QFile source(catalogPath);
    if(!source.open(QIODevice::ReadOnly))throw std::runtime_error("Prepare the record/archive catalog first");
    auto catalog=QJsonDocument::fromJson(source.readAll()).object();source.close();
    if(catalog["format"]!="animation-maker-catalog")throw std::runtime_error("Invalid catalog");
    auto rows=catalog["models"].toArray();QJsonObject counts;QJsonArray errors;int processed=0;
    for(int i=0;i<rows.size();++i){auto row=rows[i].toObject();const auto asset=row["asset"].toString();
        if(asset.isEmpty())continue;
        const auto path=QDir::cleanPath(QDir(root).filePath(asset));
        if(!asset.startsWith("local/assets/")||!path.startsWith(QDir(root).absolutePath()+"/",Qt::CaseInsensitive))throw std::runtime_error("Catalog asset escapes the workspace");
        QFile file(path);if(!file.open(QIODevice::ReadOnly)){row["status"]="missing";row["diagnostic"]="Prepared asset is unavailable";rows[i]=row;continue;}
        const auto bytes=file.readAll();file.close();const auto hash=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
        if(row["inspector"]=="Animation Maker native NifModel"&&row["sha256"]==hash&&row["status"]!="uninspected"&&row["status"]!="error"){++processed;continue;}
        NifModel model;
        if(!model.loadFromFile(path)){row["status"]="error";row["diagnostic"]="Native model loader rejected this asset";errors.append(row["model"]);}
        else {
            QJsonObject types;QJsonArray sequences,graphs;QStringList controllers;
            for(int b=0;b<model.getBlockCount();++b){const auto block=model.getBlockIndex(b);const auto type=model.itemName(block);types[type]=types[type].toInt()+1;
                if(type=="NiControllerSequence")sequences.append(QJsonObject{{"block",b},{"name",model.get<QString>(block,"Name")},{"start",model.get<float>(block,"Start Time")},{"stop",model.get<float>(block,"Stop Time")}});
                if(type=="BSBehaviorGraphExtraData")graphs.append(model.get<QString>(block,"Behaviour Graph File"));
                if((type.contains("Controller")||type.endsWith("Ctlr"))&&!controllers.contains(type))controllers.append(type);
            }
            row["status"]=!sequences.isEmpty()?"sequences":!controllers.isEmpty()?"controllers":!graphs.isEmpty()?"external":"static";
            row["sequences"]=sequences;row["graphs"]=graphs;row["externalGraph"]=!graphs.isEmpty();row["controllerTypes"]=QJsonArray::fromStringList(controllers);row["blockTypes"]=types;row["sha256"]=hash;row["inspector"]="Animation Maker native NifModel";row.remove("diagnostic");
        }
        rows[i]=row;++processed;
        if(processed%1000==0)QTextStream(stdout)<<"Indexed "<<processed<<" / "<<rows.size()<<Qt::endl;
    }
    for(const auto& value:rows){const auto status=value.toObject()["status"].toString();counts[status]=counts[status].toInt()+1;}
    catalog["models"]=rows;catalog["counts"]=counts;catalog["failures"]=errors;catalog["indexedUtc"]=QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    QSaveFile output(catalogPath);auto data=QJsonDocument(catalog).toJson();if(!output.open(QIODevice::WriteOnly)||output.write(data)!=data.size()||!output.commit())throw std::runtime_error("Cannot publish catalog");
    QTextStream(stdout)<<"Completed native catalog: "<<QJsonDocument(counts).toJson(QJsonDocument::Compact)<<Qt::endl;return 0;
}
}
