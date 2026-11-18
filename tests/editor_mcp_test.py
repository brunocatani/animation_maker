"""Real native renderer regression on prepared vanilla objects; no source writes."""
import json
import math
import sys
import time
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'mcp'))
from server import command
OUT=ROOT/'evidence/playback';OUT.mkdir(parents=True,exist_ok=True)

CASES={
 'fridge':'meshes/setdressing/playerhouse_ruin/playerhouse_ruin_kitchenrefrigerator01.nif',
 'fridge-door':'meshes/setdressing/playerhouse_ruin/playerhouse_ruin_kitchenrefrigeratordoor01.nif',
 'cryo':'meshes/furniture/cryopod/cryopod01.nif',
 'cryo-stages':'meshes/furniture/cryopod/cryopod02.nif',
 'cryo-lever':'meshes/furniture/cryopod/cryopodlever01.nif',
 'switch-colors':'meshes/interiors/nautical/animated/nauticalswitch01/nauticalswitch01.nif',
 'switch-door':'meshes/interiors/nautical/animated/natdoorsmswitch01/natdoorsmswitch01.nif',
 'power-switch':'meshes/setdressing/power/powerswitchbox01.nif',
 'button':'meshes/interiors/utility/elevator/elevatorbutton01/elevatorbutton01.nif',
 'nuka-machine':'meshes/setdressing/nukacolamachine/nukacolamachine01.nif',
 'nuka-door':'meshes/setdressing/nukacolamachine/nukacoladoor.nif',
 'water-pump':'meshes/setdressing/waterpump/waterpump01.nif',
 'reactor':'meshes/setdressing/massfusion/massfusionreactor01.nif',
 'klaxon':'meshes/setdressing/lightfixtures/klaxonlight01bright.nif',
}
def sample(t):command('seek',{'seconds':t});return command('pose')['nodes']
def near(a,b):
    assert len(a)==len(b)
    for x,y in zip(a,b):
        assert x['block']==y['block'] and x['visible']==y['visible'],(x['name'],'identity/visibility changed')
        for frame in ['local','world']:
            av=x[frame]['translation']+x[frame]['rotation']+[x[frame]['scale']]
            bv=y[frame]['translation']+y[frame]['rotation']+[y[frame]['scale']]
            assert all(math.isfinite(v) for v in av+bv),(x['name'],'nonfinite transform')
            assert max(abs(u-v) for u,v in zip(av,bv))<.0005,(x['name'],'seek depended on previous time')
initial=command('state');command('save_session',{'path':str(OUT/'before.session.json')})
results=[]
try:
    for label,model in CASES.items():
        state=command('select_object',{'model':model});assert state['model']==model
        assert state['clips'],label
        before=Path(state['asset']).read_bytes()
        clips=[]
        for i,clip in enumerate(state['clips']):
            command('select_clip',{'index':i});start=clip['start'];end=clip['stop'];middle=start+(end-start)*.47
            first=sample(start);mid=sample(middle);materials=command('pose')['materials'];last=sample(end);near(sample(start),first);near(sample(middle),mid)
            assert command('pose')['materials']==materials,'Material state depends on previous seek'
            # Rebuilding the same sequence must preserve the sampled result.
            command('select_clip',{'index':(i+1)%len(state['clips'])});command('select_clip',{'index':i});near(sample(middle),mid)
            assert command('pose')['materials']==materials,'Material state leaked across sequences'
            moved=sum(x['local']!=y['local'] for x,y in zip(first,last))
            clips.append({'name':clip['name'],'targets':len(clip['targets']),'movedNodes':moved,'diagnostics':clip['diagnostics']})
        command('select_clip',{'index':0})
        for suffix,t in [('start',state['clips'][0]['start']),('end',state['clips'][0]['stop'])]:
            command('seek',{'seconds':t});command('render',{'view':'iso','fit':True,'path':str(OUT/f'{label}-{suffix}.png'),'preserveCamera':True})
        assert Path(state['asset']).read_bytes()==before
        if label=='fridge-door':
            # Independently inspected NiTransformData block 6 ends at 95 degrees
            # about local Z, with a zero-tangent quadratic curve.
            command('select_clip',{'index':0});nodes=sample(state['clips'][0]['stop'])
            target=state['clips'][0]['targets'][0]['node'];rotation=next(n['local']['rotation'] for n in nodes if n['name']==target)
            assert abs(math.atan2(rotation[3],rotation[0])-1.6580626964569092)<2e-5
        results.append({'case':label,'model':model,'clips':clips});print(label,len(clips),'clips: deterministic transforms/visibility',flush=True)
    # A static companion does not borrow the previous model's clips.
    static=command('select_object',{'model':'meshes/setdressing/nukacolamachine/nukacolamachine02static.nif'})
    assert static['clips']==[]
    command('select_object',{'model':CASES['fridge-door']});command('select_clip',{'index':0})
    source=command('state');mid=source['clips'][0]['stop']*.42;sample(mid)
    command('playback',{'speed':.5,'loop':False,'playing':True});time.sleep(.18)
    assert command('state')['seconds']>mid;command('playback',{'playing':False})
    stop=command('state')['seconds'];time.sleep(.08);assert command('state')['seconds']==stop
    command('playback',{'speed':4,'loop':False,'playing':True});time.sleep(.4)
    end=command('state');assert not end['playing'] and end['seconds']==end['clips'][0]['stop']
    sample(mid);command('save_session',{'path':str(OUT/'roundtrip.session.json')});saved=command('state');pose=command('pose')['nodes']
    command('select_object',{'model':CASES['nuka-machine']});command('open_session',{'path':str(OUT/'roundtrip.session.json')})
    restored=command('state');assert restored['model']==saved['model'] and restored['seconds']==saved['seconds'];assert restored['camera']==saved['camera'];near(command('pose')['nodes'],pose)
    invalid=json.loads((OUT/'roundtrip.session.json').read_text());invalid['clip']=99999
    (OUT/'invalid.session.json').write_text(json.dumps(invalid))
    try:command('open_session',{'path':str(OUT/'invalid.session.json')});raise AssertionError('Invalid clip accepted')
    except RuntimeError:pass
    rejected=command('state');assert rejected['model']==saved['model'] and rejected['seconds']==saved['seconds'] and rejected['camera']==saved['camera']
    exported=command('export',{'path':str(OUT/'inspection.json')});manifest=json.loads(Path(exported['path']).read_text())
    assert manifest['model']==saved['model'] and manifest['clips']==saved['clips'] and not manifest['gameplayExecuted']
    (OUT/'validated.json').write_text(json.dumps({'cases':results,'staticSwitch':True,'transport':True,'sessionRoundTrip':True,'export':exported['path']},indent=2))
    print('PASS native replay, reverse/cross-clip seeking, transport, source immutability, static selection, session and export')
finally:
    command('open_session',{'path':str(OUT/'before.session.json')})
    command('save_session',{'path':initial['session'] or str(ROOT/'workspace/current.session.json')})
