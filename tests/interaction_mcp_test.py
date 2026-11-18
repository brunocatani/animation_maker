"""Real native-window grip and pointer checks. Run against the hidden instance."""
import json
import math
import os
import sys
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
os.environ['ANIMATION_MAKER_VALIDATION'] = '1'
os.environ['TEMP'] = os.environ['TMP'] = str(ROOT/'local/tmp')
sys.path.insert(0, str(ROOT/'mcp'))
from server import command

OUT = ROOT/'workspace/validation'/str(uuid.uuid4())
OUT.mkdir(parents=True)
MODEL = 'meshes/furniture/cryopod/cryopodlever01.nif'

def state():
    return command('state')['interaction']

def action(method, **params):
    return command(method, params, command('state')['revision'])

def reject(method, **params):
    before = state()
    try:
        action(method, **params)
        raise AssertionError(f'{method} should reject this request')
    except RuntimeError:
        assert state() == before, f'{method} changed state after rejection'

def pose_nodes():
    return {n['block']:n for n in command('pose')['nodes']}

def rotated_x(point, angle):
    c, s = math.cos(math.radians(angle)), math.sin(math.radians(angle))
    return [point[0], c*point[1]-s*point[2], s*point[1]+c*point[2]]

def contact_at(s, angle):
    return [a+b for a,b in zip(s['mechanism']['pivot'], rotated_x(s['contact'], angle))]

def close(a,b,tolerance=.0003):
    assert len(a)==len(b) and max(abs(x-y) for x,y in zip(a,b)) < tolerance, (a,b)

def same_fingers(a,b):
    assert len(a)==len(b)==15
    for x,y in zip(a,b):
        assert x['bone']==y['bone'] and x['parent']==y['parent']
        close(x['position'],y['position'],.00001)
        close(x['rotation'],y['rotation'],.000001)

initial = command('state')
command('save_session', {'path':str(OUT/'before.session.json')})
try:
    action('select_object', model=MODEL)
    source = Path(command('state')['asset'])
    original_bytes = source.read_bytes()
    native_start = pose_nodes()
    action('interaction_mode', active=True)
    assert state()['supported'] and state()['handRoot'] >= 26
    assert command('diagnostics')['validContext']
    native = pose_nodes()
    housing = native[20]['world']
    hand = next(n for n in native.values() if n['name']=='RArm_Hand')
    close(hand['world']['translation'], state()['handWorld']['position'])

    # Input moves a geometric hinge while the sampled source time remains fixed.
    s = state()
    action('interaction_test', enabled=True)
    action('grab_begin', point=contact_at(s,0))
    for angle in [-15,-41.25,-82.5,-123.75,-165,-100,-45]:
        action('grab_update', point=contact_at(s,angle))
        got = state()
        assert abs(got['angleDegrees']-angle)<.002
        assert got['handInPart']==s['handInPart'] and got['fingers']==s['fingers']
        observed=pose_nodes()
        assert observed[20]['world']==housing
        observed_hand=next(n for n in observed.values() if n['name']=='RArm_Hand')
        close(observed_hand['world']['translation'],got['handWorld']['position'])
        r=observed[15]['local']['rotation']
        assert abs(math.degrees(math.atan2(r[7],r[4]))-angle)<.002
        assert command('state')['seconds']==0
    reject('grab_update', point=s['mechanism']['pivot'])
    action('grab_release')
    assert not state()['held'] and abs(state()['angleDegrees']+45)<.002
    action('grab_begin', point=contact_at(s,-45))
    action('grab_update', point=contact_at(s,-60))
    action('grab_release', cancel=True)
    assert abs(state()['angleDegrees']+45)<.002
    action('interaction_test', enabled=False)

    # Extended curls survive exact pose persistence; malformed edits are atomic.
    action('grip_finger', joint=7, curl=1.8)
    assert abs(state()['curlHints'][7]-1.8)<.0001
    reject('grip_finger', joint=7, curl=2.1)
    reject('grip_finger', joint=7, rotation=[0,0,0,2])
    action('grip_save',path=str(OUT/'grip.json'),name='Validation grip',notes='Validation draft')
    saved=json.loads((OUT/'grip.json').read_text())
    reject('grip_save',path=str(OUT/'grip.json'),name='Must not replace',notes='Validation draft')
    action('grip_hand',hand='left')
    assert state()['hand']=='left'
    action('grip_finger',joint=2,curl=1.7)
    action('grip_load',path=str(OUT/'grip.json'))
    assert state()['hand']=='right'
    same_fingers(state()['fingers'],saved['fingers'])
    metadata=dict(saved,sourceHash='informational-only',rigHash='informational-only')
    (OUT/'metadata.json').write_text(json.dumps(metadata))
    action('grip_load',path=str(OUT/'metadata.json'))
    same_fingers(state()['fingers'],saved['fingers'])
    damaged=dict(saved,nodePath='CryoPodLever01/UnrelatedPart')
    (OUT/'bad.json').write_text(json.dumps(damaged))
    reject('grip_load',path=str(OUT/'bad.json'))
    action('save_session',path=str(OUT/'pose.session.json'))
    action('interaction_mode',active=False)
    action('select_object',model='meshes/furniture/cryopod/cryopod01.nif')
    reject('interaction_mode',active=True)
    action('open_session',path=str(OUT/'pose.session.json'))
    assert state()['active']
    same_fingers(state()['fingers'],saved['fingers'])
    assert not state()['held'] and not state()['testing']

    # A distant authored hand must never influence Fit object or navigation scale.
    action('view',fit=True)
    camera=command('state')['camera']
    hand_position=state()['handInPart']['position']
    action('grip_placement',position=[500,500,500])
    action('view',fit=True)
    fitted=command('state')['camera']
    close(camera['position'],fitted['position'])
    assert abs(camera['distance']-fitted['distance'])<.001
    action('grip_placement',position=hand_position)

    # Reposition/rotate/scale the whole object: native hand and mesh retain their
    # part-local relation, independent of the source's large authored coordinates.
    intrinsic=state()['handInPart']
    for transform in [dict(position=[30,-20,80],rotation=[0,0,.7071067811865475,.7071067811865476],scale=1.6),
                      dict(position=[-200,50,0],rotation=[.2588190451,0,0,.9659258263],scale=.7)]:
        action('interaction_instance',transform=transform)
        got=state();native=pose_nodes()
        close(native[0]['world']['translation'],transform['position'])
        wrist=next(n for n in native.values() if n['name']=='RArm_Hand')
        close(wrist['world']['translation'],got['handWorld']['position'],.0005)
        assert abs(wrist['world']['scale']-1)<.0001, 'Object scaling changed the physical hand size'
        assert got['handInPart']==intrinsic
    action('interaction_instance',transform=dict(position=[0,0,0],rotation=[0,0,0,1],scale=1))

    # The actual viewport event filter receives local Qt events, without OS input.
    action('grip_load',path=str(ROOT/'data/cryo-lever-right-draft.json'))
    action('interaction_angle',degrees=-70)
    camera=command('state')['camera'];camera['rotation']=[-65,0,55]
    action('view',camera=camera,fit=True)
    s=state();pixel=command('project_point',{'point':contact_at(s,-70)})
    action('interaction_test',enabled=True)
    action('validation_pointer',action='press',x=pixel['x'],y=pixel['y'])
    assert state()['held'], 'Native handle surface did not acquire'
    target=command('project_point',{'point':contact_at(s,-110)})
    action('validation_pointer',action='move',x=target['x'],y=target['y'])
    assert state()['angleDegrees'] < -85, 'Pointer movement did not drive the hinge'
    action('validation_pointer',action='release',x=target['x'],y=target['y'])
    assert not state()['held']

    # Leaving interaction restores native source evaluation with no modified NIF.
    action('interaction_mode',active=False)
    action('select_clip',index=0)
    observed=pose_nodes()
    for block in [0,15,16,20,23]:
        assert observed[block]['local']==native_start[block]['local'], block
    action('seek',seconds=.9666666984558105)
    reference=pose_nodes()[15]['local']['rotation']
    action('interaction_mode',active=True)
    assert abs(state()['angleDegrees']+10)<.002, 'Entering interaction reset the displayed lever'
    close(pose_nodes()[15]['local']['rotation'],reference,.00001)
    assert source.read_bytes()==original_bytes
    print('PASS native hand placement, no-slip hinge drive, pointer acquisition/drag/release, hold/regrab/cancel, extended curls, atomic rejection, immutable grips, handedness, session restore, object-only fit and original source replay')
finally:
    command('open_session',{'path':str(OUT/'before.session.json')})
    command('save_session',{'path':initial['session'] or str(ROOT/'workspace/validation/current.session.json')})
