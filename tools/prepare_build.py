"""Stage the native engine without the NifSkope application or generic editor."""
import json
import re
import shutil
import sys
from pathlib import Path

source, stage, project, reload_maker, rock, interactive = map(Path, sys.argv[1:])
if not stage.exists():
    shutil.copytree(source, stage, ignore=shutil.ignore_patterns('.git', '.github', 'bin', 'debug', 'release', 'GeneratedFiles', '*.o'))

def write(relative, value):
    path = stage / relative
    if not path.exists() or path.read_text(encoding='utf-8') != value:
        path.write_text(value, encoding='utf-8')

def patch(relative, replacements, finish=None):
    value = (source / relative).read_text(encoding='utf-8')
    for old, new in replacements:
        if value.count(old) != 1:
            raise RuntimeError(f'Native adapter marker changed: {relative}: {old[:90]}')
        value = value.replace(old, new)
    if finish is not None:
        value = finish(value)
    write(relative, value)

def remove_method(text, signature):
    start = text.index(signature)
    begin = text.index('{', start)
    depth = 0
    # Ignore braces in strings and comments while finding a complete definition.
    for token in re.finditer(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*[\s\S]*?\*/|[{}]', text[begin:]):
        if token.group() == '{': depth += 1
        elif token.group() == '}':
            depth -= 1
            if depth == 0: return text[:start] + text[begin + token.end():]
    raise RuntimeError(f'Unclosed native method: {signature}')

patch('src/glview.h', [
    ('\tQModelIndex indexAt( const QPointF & p, bool shiftModifier = false );',
     '\tQModelIndex indexAt( const QPointF & p, bool shiftModifier = false );\n\tQImage studioCaptureFrame();\n\tQJsonObject studioDiagnostics() const;\n\tQVector<QVector3D> studioGeometryBounds(const QVector<int>& blocks);\n\tbool studioFitBounds(const QVector<QVector3D>& points);\n\tQJsonObject studioCameraState() const;\n\tbool studioRestoreCamera(const QJsonObject& value);\n\tvoid animationEvaluate(const QString& sequence,float seconds,bool rebuild);'),
    ('#include <QOpenGLWindow> // Inherited', '#include <QOpenGLWindow> // Inherited\n#include <QMatrix4x4>\n#include <QJsonObject>\n#include <QVector3D>'),
    ('\tstatic bool selectPBRCubeMapForGame( quint32 bsVersion );', ''),
    ('\tvoid selectPBRCubeMap();', '')])
# Per-frame authoring transforms are applied after native controllers and before
# child/skin evaluation. The original NIF and controller data stay untouched.
header = (stage/'src/glview.h').read_text(encoding='utf-8')
write('src/glview.h', header.replace('void animationEvaluate(', 'QMatrix4x4 animationWorldToClip() const;\n\tvoid animationSetOverrides(const QHash<int,Transform>& values);\n\tvoid animationEvaluate('))
patch('src/gl/glscene.h', [
    ('\tvoid updateShaders();', '\tQHash<int,Transform> animationOverrides;\n\tvoid updateShaders();')])
patch('src/gl/glnode.cpp', [
    ('\tIControllable::transform();', '\tIControllable::transform();\n\tif (auto it=scene->animationOverrides.constFind(nodeId);it!=scene->animationOverrides.cend()) local=it.value();')])
patch('src/gl/glshape.h', [
    ('\tvirtual void updateLodLevel() { lodTriangleCount = triangles.size(); }',
     '\tvirtual void updateLodLevel() { lodTriangleCount = triangles.size(); }\n\tQVector<Vector3> animationWorldVertices() const;')])
patch('src/glview.cpp', [
    ('if ( isDisabled || !scene->haveRenderer() )', 'if ( isDisabled || !model || !scene->haveRenderer() )'),
    ('#include "nifskope.h"', ''),
    ('#include "ui/settingsdialog.h"', ''),
    ('settings.value( "General/Camera/Field Of View" )', 'settings.value( "General/Camera/Field Of View", 60 )'),
    ('settings.value( "General/Camera/Movement Speed" )', 'settings.value( "General/Camera/Movement Speed", 350 )'),
    ('settings.value( "General/Camera/Rotation Speed" )', 'settings.value( "General/Camera/Rotation Speed", 45 )'),
    ('\t\taxis = (scene->bounds().radius <= 0) ? 1024.0 * scale() : scene->bounds().radius;',
     '\t\t// Studio assembly supplies object navigation bounds; retain them on recompilation.'),
    ('\tconnect( NifSkope::getOptions(), &SettingsDialog::flush3D, textures, &TexCache::flush );', ''),
    ('\tconnect( NifSkope::getOptions(), &SettingsDialog::update3D, this, &GLView::update3D );', ''),
    ('\tif ( NifSkope::getOptions() )\n\t\tNifSkope::getOptions()->apply();', ''),
    ('\tif ( NifSkope::getOptions() )\n\t\temit NifSkope::getOptions()->loadSettings();', '\tGame::GameManager::close_resources();'),
    ('NifSkope::fileExtensions()', 'QStringList{QStringLiteral("nif")}'),
    ('\t\tauto ns = qobject_cast<NifSkope *>( graphicsView->parent() );\n\t\tif ( ns )\n\t\t\tns->openFiles( draggedNifs );',
     '\t\t// Source selection belongs to the studio, never a generic NIF window.'),
    ('\temit paintUpdate();', '\tglProjection();\n\temit paintUpdate();')],
    finish=lambda value: remove_method(remove_method(value,
        'bool GLView::selectPBRCubeMapForGame('), 'void GLView::selectPBRCubeMap()').replace('#include "ui/widgets/filebrowser.h"', ''))
patch('src/gl/renderer.cpp', [
    ('#include "nifskope.h"', ''), ('#include "ui/settingsdialog.h"', ''),
    ('\tconnect( NifSkope::getOptions(), &SettingsDialog::saveSettings, this, &Renderer::updateSettings );', '')])
patch('src/gl/glscene.cpp', [
    ('#include "nifskope.h"', '#include "StudioWindow.h"'),
    ('NifSkope *\tw;', 'StudioWindow *\tw;'),
    ('dynamic_cast< NifSkope * >', 'dynamic_cast< StudioWindow * >'),
    ('\t\t\tanimGroup = animGroups.first();', '\t\t\tanimGroup = QString(); // Explicit sequence selection belongs to the offline document.'),
    ('\t//if ( flushTextures )\n\ttextures->flush();', '\tif ( flushTextures )\n\t\ttextures->flush();')])
# Scene rebuilds must release multi-target interpolators. Upstream records a
# controller pointer but constructs them without QObject parenting.
patch('src/gl/controllers.h', [
    ('\tMultiTargetTransformController( Node * node, const QModelIndex & index );',
     '\tMultiTargetTransformController( Node * node, const QModelIndex & index );\n\t~MultiTargetTransformController() override;')])
patch('src/gl/controllers.cpp', [
    ('void MultiTargetTransformController::updateTime( float time )',
     'MultiTargetTransformController::~MultiTargetTransformController() { for (auto& target : extraTargets) delete target.second; }\n\nvoid MultiTargetTransformController::updateTime( float time )'),
    ('\t\t\textraTargets.clear();', '\t\t\tfor (auto& entry : extraTargets) delete entry.second;\n\t\t\textraTargets.clear();'),
    ('\n\t\t\t\t\t\t\tctrl->setInterpolator( iInterp );',
     '\n\t\t\t\t\t\t\tctrl->start=start; ctrl->stop=stop; ctrl->phase=phase; ctrl->frequency=frequency;\n\t\t\t\t\t\t\tctrl->extrapolation=Controller::Extrapolation(nif->get<int>(iSeq,"Cycle Type"));\n\t\t\t\t\t\t\tctrl->setInterpolator( iInterp );')])
# Retain native branch/model helpers without unrelated block conversion tools.
blocks = (source/'src/spells/blocks.cpp').read_text(encoding='utf-8')
begin = blocks.index('class spConvertBlock final')
end = blocks.index('REGISTER_SPELL( spConvertBlock )', begin)+len('REGISTER_SPELL( spConvertBlock )')
write('src/spells/blocks.cpp', blocks[:begin]+blocks[end:])
model = (source/'src/model/nifmodel.cpp').read_text(encoding='utf-8')
model = model.replace('spMeshFileImport::processAllItems( this );', 'throw NifSkopeError("Starfield mesh conversion is outside the Fallout 4 world-object workflow");')
write('src/model/nifmodel.cpp', model)

pro = (source / 'NifSkope.pro').read_text(encoding='utf-8')
native = []
for folder in ('src/data', 'src/gl', 'src/io'):
    native += [p.relative_to(source).as_posix() for p in (source / folder).glob('*.cpp')]
native += ['src/model/basemodel.cpp', 'src/model/nifmodel.cpp', 'src/model/nifextfiles.cpp',
           'src/model/kfmmodel.cpp', 'src/model/undocommands.cpp', 'src/spells/blocks.cpp',
           'src/spellbook.cpp', 'src/gamemanager.cpp', 'src/glview.cpp', 'src/message.cpp',
           'src/xml/nifexpr.cpp', 'src/xml/nifxml.cpp', 'src/xml/kfmxml.cpp',
           'src/ui/checkablemessagebox.cpp', 'src/ui/widgets/fileselect.cpp',
           'src/ui/widgets/floatslider.cpp', 'src/ui/widgets/floatedit.cpp',
           'src/lib/nvtristripwrapper.cpp']
original_sources = re.findall(r'^\s*(src/\S+\.cpp)\s*\\?$', pro, re.M)
removed = [p for p in original_sources if p not in native]
headers = [p[:-4]+'.h' for p in native if (source/(p[:-4]+'.h')).exists()]
headers += ['src/xml/xmlconfig.h', 'src/qt5compat.hpp', 'src/gl/icontrollable.h', 'src/io/material.h']
app = project.as_posix()
pro += '\n# Animation Maker: native engine only; independent application window.\n'
pro += f'TARGET = AnimationMaker\nQMAKE_PRE_LINK =\nQMAKE_LFLAGS += -Wl,-Map,{project.as_posix()}/local/animation.map\n'
pro += 'SOURCES -= ' + ' '.join(removed) + '\n'
pro += 'HEADERS = ' + ' '.join(headers) + '\n'
pro += 'FORMS = src/ui/checkablemessagebox.ui\n'
pro += 'SOURCES += ' + ' '.join(p.as_posix() for p in (project/'src').glob('*.cpp')) + '\n'
pro += 'HEADERS += ' + ' '.join(p.as_posix() for p in (project/'src').glob('*.h')) + '\n'
pro += f'INCLUDEPATH += {app}/src\nDEFINES += ANIMATION_MAKER\n'
# Collision decomposition: Reload Maker's source plus ROCK's header-only gap
# partition.
decomposition = reload_maker / 'src/areas/collisions/ConcavityDecomposition.cpp'
if not decomposition.is_file() or not (rock / 'src/physics-interaction/weapon/collision/WeaponGapDecomposition.h').is_file():
    raise RuntimeError(f'Collision decomposition sources not found under {reload_maker} and {rock}')
pro += f'SOURCES += {decomposition.as_posix()}\n'
pro += f'INCLUDEPATH += {(reload_maker / "src").as_posix()} {(rock / "src").as_posix()}\n'
# Physics test: ROCK Interactive Objects' own door dynamics, compiled
# unchanged so the Maker simulates exactly what the game runs.
mechanism = interactive / 'src/mechanism'
physics = [mechanism / name for name in ('DoorDynamics.cpp', 'WorldControl.cpp', 'CryopodControl.cpp')]
if not all(p.is_file() for p in physics):
    raise RuntimeError(f'Door dynamics sources not found under {mechanism}')
pro += 'SOURCES += ' + ' '.join(p.as_posix() for p in physics) + '\n'
pro += f'INCLUDEPATH += {(interactive / "src").as_posix()}\n'
pro += 'QT += gui-private\n' # Native hidden-window validation uses Qt's private paint boundary.
write('NifSkope.pro', pro)
(project/'local/native-build-manifest.json').write_text(json.dumps({'nativeSources':native,'excludedApplicationSources':removed},indent=2))
