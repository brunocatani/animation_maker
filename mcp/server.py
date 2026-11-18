"""Local automation for the manually launched Animation Maker document."""
import json
import os
from pathlib import Path
from mcp.server.fastmcp import FastMCP, Image

ROOT=Path(__file__).resolve().parents[1]
os.environ['TEMP']=os.environ['TMP']=str(ROOT/'local/tmp')
mcp=FastMCP('Animation Maker',instructions='Offline world-object animation inspection. The editor must be running. Read state/catalog, select actual models and clips, and inspect rendered frames and source diagnostics. Preserve original assets. Embedded sequences, ambient controllers and external game behavior are different. Event markers are not executed. No gameplay or particle-emission fidelity is implied. Save useful inspection sessions locally.')

def command(method,params=None,revision=None):
    request={'method':method,'params':params or {}}
    if revision is not None:request['expectedRevision']=revision
    pipe_name='AnimationMaker.validation' if os.environ.get('ANIMATION_MAKER_VALIDATION')=='1' else 'AnimationMaker.local'
    with open('\\\\.\\pipe\\'+pipe_name,'r+b',buffering=0) as pipe:
        pipe.write(json.dumps(request,allow_nan=False).encode()+b'\n');data=bytearray()
        while not data.endswith(b'\n'):
            chunk=pipe.read(65536)
            if not chunk:raise RuntimeError('Editor disconnected')
            data.extend(chunk)
            if len(data)>32*1024*1024:raise RuntimeError('Response too large')
    result=json.loads(data)
    if not result.get('ok'):raise RuntimeError(result.get('error','Editor rejected request'))
    return result

@mcp.tool()
def interaction_library(operation:str='list',parameters:dict|None=None,expected_revision:int|None=None)->dict:
    """Review implemented controls without changing the game. list/reload; select {id}; seek {progress:0..1}; review {id,choice:keep|exclude|adjust|unreviewed,notes}. Each result separates runtime enablement from the user's requested checkbox selection. Choices persist in review/interactive_objects/reviews.json."""
    methods={'list':'library_catalog','reload':'library_reload','select':'library_select','seek':'library_seek','review':'library_review'}
    if operation not in methods:raise ValueError('Unknown library operation')
    return command(methods[operation],parameters,expected_revision)

@mcp.tool()
def work_list(operation:str='list',parameters:dict|None=None)->dict:
    """The user's work list: objects they ticked for changes in the object list, each with a note saying what to change. list; add {model?,interaction?,note?} (adds or updates; defaults to the open object and selected interaction); toggle {model,interaction,marked,note?}; note {index,note}; remove {index}; open {index}; clear. Saved at once to workspace/work-list.json, also readable while the editor is closed. Read it before asking the user which objects they mean."""
    methods={'list':'worklist','add':'worklist_add','toggle':'worklist_toggle','note':'worklist_note','remove':'worklist_remove','open':'worklist_open','clear':'worklist_clear'}
    if operation not in methods:raise ValueError('Unknown work list operation')
    if operation=='list':
        try:return command('worklist')
        except OSError:
            path=ROOT/'workspace/work-list.json'
            return json.loads(path.read_text()) if path.exists() else {'items':[]}
    return command(methods[operation],parameters)

@mcp.tool()
def grab_points(operation:str='state',parameters:dict|None=None)->dict:
    """User-placed grab points on the selected Interaction library entry's moving parts. state (includes the pose library); place_mode {enabled,replace}; place {point,normal,direction,block} (world, as the viewport pick does); select {index}; edit {index?,name?,notes?,contact?:[x,y,z] part-local,rotation?:[x,y,z,w] wrist in the part frame,curl?:0..2 all fingers,curls?:[5] thumb..pinky,finger?+value?,transient?}; gizmo {mode:surface {point,normal,direction,block} | translate {delta} | rotate {axis,degrees}} world space, not saved; commit (saves after transient edits); pose_apply {name}; pose_save {name,description?}; pose_remove {name} (saved poses only); remove {index}; hand {hand:right|left} (preview only). Saved with runtime records (81 part frames, wrist rotation, fingers) to review/interactive_objects/grab-points.json; ROCK Interactive Objects imports them with tools/import_maker_grab_points.py. Poses live in data/grab-poses.json."""
    if operation=='state':return command('state')['library'].get('grab',{})
    methods={'place_mode':'library_grab_mode','place':'library_grab_place','select':'library_grab_select','edit':'library_grab_edit','remove':'library_grab_remove','hand':'library_grab_hand',
             'gizmo':'library_grab_gizmo','commit':'library_grab_commit','pose_apply':'library_pose_apply','pose_save':'library_pose_save','pose_remove':'library_pose_remove'}
    if operation not in methods:raise ValueError('Unknown grab point operation')
    return command(methods[operation],parameters)['library'].get('grab',{})

@mcp.tool()
def collision(operation:str='state',parameters:dict|None=None)->dict:
    """Collision of the open model. state; view {mode:off|vanilla|generated|both|exported}; part {node,enabled?,layer?,mass?,material?,shape?,include?}; settings {maxPieces:1-8,concavity,hullTolerance (game units)}; generate (Reload Maker concavity decomposition per part, in each part node's frame); clear; export {output?} (async: removes the replaced nodes' collision, adds the hulls and runs Elric through nif_mcp into exports/collision/<model path>; poll state until exporting is false). Vanilla bodies are decoded from the bhkPhysicsSystem packfiles; compressed mesh shapes are listed, not drawn."""
    if operation=='state':return command('state')['collision']
    methods={'view':'collision_view','part':'collision_part','settings':'collision_settings','generate':'collision_generate','clear':'collision_clear','export':'collision_export'}
    if operation not in methods:raise ValueError('Unknown collision operation')
    return command(methods[operation],parameters)

@mcp.tool()
def physics(operation:str='state',parameters:dict|None=None)->dict:
    """Physics test of the selected library interaction with ROCK Interactive Objects' own door dynamics (compiled in unchanged). start; stop; state (per-leaf progress, velocity, latched/free, hand state, frame timing); tool {tool:grab|push}; reset {progress}; begin {point,normal,block} world (grab: a handle site within its radius or an unlatched leaf; push: a palm-sized ball placed touching the surface); move {point} world hand target; end. The push touches the collision the Collision view shows. Runs in real time on the document timer."""
    if operation=='start':return command('physics',{'active':True})['physics']
    if operation=='stop':return command('physics',{'active':False})['physics']
    if operation=='state':return command('physics_state')
    methods={'tool':'physics_tool','reset':'physics_reset','begin':'physics_begin','move':'physics_move','end':'physics_end'}
    if operation not in methods:raise ValueError('Unknown physics operation')
    result=command(methods[operation],parameters)
    return result.get('physics',result)

@mcp.tool()
def view_options(grab_points:bool|None=None,hand:bool|None=None)->dict:
    """Viewport overlays: grab point markers (shown in every mode) and the preview hand on the selected grab point."""
    params={k:v for k,v in {'grabPoints':grab_points,'hand':hand}.items() if v is not None}
    return command('view_options',params)['viewOptions']

@mcp.tool()
def capture_window(step:int|None=None)->Image:
    """Capture the whole studio window (panels included) as the user sees it. step 0-4 first shows Overview, Motion, Grab points, Collision or Export. The hidden validation instance draws no 3D view here; use render_view for it."""
    if step is not None:command('ui_step',{'index':step})
    return Image(path=command('capture_window')['path'])

@mcp.tool()
def get_state()->dict:
    """Current object, actual clips/targets/events, time, source diagnostics and camera."""
    return command('state')

@mcp.tool()
def search_catalog(search:str='',offset:int=0,limit:int=100)->dict:
    """Search model paths, base-record names/FormIDs and inspected animation names."""
    return command('catalog',locals())

@mcp.tool()
def select_object(model:str,expected_revision:int)->dict:
    """Load an exact catalog model key, preserving source files."""
    return command('select_object',{'model':model},expected_revision)

@mcp.tool()
def select_animation(index:int,expected_revision:int)->dict:
    """Select an index from state.clips and reset to its source start."""
    return command('select_clip',{'index':index},expected_revision)

@mcp.tool()
def seek(seconds:float,expected_revision:int|None=None)->dict:
    """Pause and sample exact source time. Optional revision is useful while paused."""
    return command('seek',{'seconds':seconds},expected_revision)

@mcp.tool()
def playback(playing:bool|None=None,speed:float|None=None,loop:bool|None=None)->dict:
    """Play/pause, select 0.05–4x speed or loop. Does not fire gameplay events."""
    return command('playback',{k:v for k,v in locals().items() if v is not None})

@mcp.tool()
def inspect_pose()->dict:
    """Current local/world node transforms and visibility from the native renderer."""
    return command('pose')

@mcp.tool()
def render_view(view:str='current',fit:bool=False,preserve_camera:bool=True)->Image:
    """Render current/front/side/top/iso; preserve camera by default."""
    result=command('render',{'view':view,'fit':fit,'preserveCamera':preserve_camera})
    return Image(path=result['path'])

@mcp.tool()
def save_session(path:str='')->dict:
    """Save object/clip/time/options/camera under the local workspace."""
    return command('save_session',{'path':path})

@mcp.tool()
def open_session(path:str)->dict:
    """Restore a saved inspection with source identity checks."""
    return command('open_session',{'path':path})

@mcp.tool()
def export_inspection(path:str='')->dict:
    """Export source metadata, native clip targets/events and current sampled pose locally."""
    return command('export',{'path':path})

@mcp.tool()
def refresh_catalog()->dict:
    """Reload the manually prepared catalog; does not start extraction or scans."""
    return command('reload_catalog')

@mcp.tool()
def interaction_mode(active:bool,expected_revision:int)->dict:
    """Enter/leave offline Pose & interact. Currently qualified to CryoPodLever01."""
    return command('interaction_mode',{'active':active},expected_revision)

@mcp.tool()
def edit_grip(operation:str,parameters:dict,expected_revision:int)->dict:
    """Edit a draft: hand {hand:left/right}; placement {position:[x,y,z], rotation:[x,y,z,w] or euler:[x,y,z], radius}; contact {pointInPart:[x,y,z]}; finger {joint:0..14, curl:0..2 or rotation/euler}; import {path}; load {path}. Edits invalidate approval; final exact rotations preserve bone lengths. Never mark a draft user-approved on their behalf."""
    if operation not in {'hand','placement','contact','finger','import','load'}:
        raise ValueError('Unknown grip edit')
    return command('grip_'+operation,parameters,expected_revision)

@mcp.tool()
def interact(operation:str,parameters:dict,expected_revision:int)->dict:
    """test {enabled}; angle {degrees:-165..0}; reset {}; begin {point:[x,y,z]}; update {point:[x,y,z]}; release {cancel?:bool}; instance {transform:{position:[x,y,z],rotation:[x,y,z,w],scale:number}}. Instance placement preserves hand size and the contact frame. World input stays separate from the constrained hand. No gameplay or physics engine is executed."""
    names={'test':'interaction_test','angle':'interaction_angle','reset':'interaction_reset','instance':'interaction_instance',
           'begin':'grab_begin','update':'grab_update','release':'grab_release'}
    if operation not in names:raise ValueError('Unknown interaction')
    return command(names[operation],parameters,expected_revision)

@mcp.tool()
def save_grip(name:str,notes:str,expected_revision:int)->dict:
    """Save an immutable local grip snapshot. New/edited poses remain drafts pending user review."""
    return command('grip_save',{'name':name,'notes':notes},expected_revision)

@mcp.tool()
def list_grips()->dict:
    """List the local grip library, including malformed-file diagnostics."""
    return command('grip_library')

if __name__=='__main__':mcp.run()
