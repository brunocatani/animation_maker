#include "AnimationDocument.h"
#include "CatalogIndex.h"
#include "StudioUi.h"
#include "StudioWindow.h"
#include "glview.h"
#include <private/qpaintdevicewindow_p.h>
#include "data/nifvalue.h"
#include "model/nifmodel.h"
#include "gamemanager.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QLocalSocket>
#include <QMessageBox>
#include <QSettings>
#include <QTimer>
#include <QStatusBar>
#include <memory>
#include <cstring>

int main(int argc,char* argv[]){
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    bool indexing=false;for(int i=1;i<argc;++i)indexing|=std::strcmp(argv[i],"--index-catalog")==0;
    std::unique_ptr<QCoreApplication> application;
    if(indexing)application=std::make_unique<QCoreApplication>(argc,argv);else application=std::make_unique<QApplication>(argc,argv);
    auto& app=*application;app.setOrganizationName("AnimationMaker");app.setApplicationName("AnimationMaker");if(!indexing)QGuiApplication::setApplicationDisplayName("Animation Maker");
    QCommandLineParser parser;parser.addHelpOption();parser.addOption({"project","Animation Maker workspace","folder"});parser.addOption({"game-data","Read-only Fallout 4 VR Data folder (default: FO4VR_DATA_DIR)","folder",qEnvironmentVariable("FO4VR_DATA_DIR")});parser.addOption({"no-restore","Start without reopening the last session"});parser.addOption({"index-catalog","Index prepared assets without opening the viewer"});parser.process(app);
    const bool validation=qEnvironmentVariable("ANIMATION_MAKER_VALIDATION")=="1";
    const QString serverName=validation?"AnimationMaker.validation":"AnimationMaker.local";app.setProperty("serverName",serverName);
    QLocalSocket existing;if(!parser.isSet("index-catalog")){existing.connectToServer(serverName);if(existing.waitForConnected(250)){if(!validation){existing.write("{\"method\":\"focus\"}\n");existing.waitForBytesWritten(500);existing.waitForReadyRead(1000);}return 0;}}
    const QString root=QDir(parser.isSet("project")?parser.value("project"):QDir(app.applicationDirPath()).absoluteFilePath("../../..")).absolutePath();
    for(const auto* folder:{"local/settings","local/tmp","workspace","exports","evidence"})QDir().mkpath(QDir(root).filePath(folder));
    qputenv("TEMP",QDir(root).filePath("local/tmp").toUtf8());qputenv("TMP",QDir(root).filePath("local/tmp").toUtf8());
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,QDir(root).filePath(validation?"local/settings-validation":"local/settings"));
    QDir::setCurrent(app.applicationDirPath());qRegisterMetaType<NifValue>("NifValue");if(!NifModel::loadXML())return 2;(void)Game::GameManager::get();
    if(parser.isSet("index-catalog")){try{return animationmaker::indexCatalog(root);}catch(const std::exception& e){qCritical("Catalog: %s",e.what());return 1;}}
    auto* window=new StudioWindow;window->setAttribute(Qt::WA_DeleteOnClose);
    animationmaker::AnimationDocument* document=nullptr;
    try{document=new animationmaker::AnimationDocument(window,root,parser.value("game-data"));new animationmaker::StudioUi(window,document);}catch(const std::exception& e){if(validation)qCritical("Animation Maker: %s",e.what());else QMessageBox::critical(nullptr,"Animation Maker",QString::fromUtf8(e.what()));delete window;return 1;}
    window->prepareClose=[document,window,validation]{try{if(!validation)document->saveSession();return true;}catch(const std::exception& e){window->statusBar()->showMessage(QString::fromUtf8(e.what()));return false;}};
    // The validation instance never maps a desktop window or claims input.
    // Initialize only its own native paint device; do not expose an OS window.
    if(validation){window->setAttribute(Qt::WA_ShowWithoutActivating);window->setAttribute(Qt::WA_DontShowOnScreen);}
    window->show();if(validation){auto* view=window->getGLView();view->create();auto* hidden=static_cast<QPaintDeviceWindowPrivate*>(QWindowPrivate::get(view));hidden->markWindowAsDirty();hidden->paint(QRegion(0,0,view->width(),view->height()));}
    QTimer::singleShot(0,document,[&parser,document,window,validation]{try{document->reloadCatalog();const auto session=QSettings().value("lastSession").toString();if(!validation&&!parser.isSet("no-restore")&&QFileInfo::exists(session))document->openSession(session);else{auto rows=document->catalog();for(const auto& row:rows)if(row.toObject()["model"].toString().endsWith("playerhouse_ruin_kitchenrefrigerator01.nif")){document->selectObject(row.toObject()["model"].toString());break;}}}catch(const std::exception& e){window->statusBar()->showMessage(QString::fromUtf8(e.what()));}});
    return app.exec();
}
