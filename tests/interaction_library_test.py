"""Native interaction-library replay, review persistence and session regression."""
import os,sys,json,math
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
os.environ['ANIMATION_MAKER_VALIDATION']='1'
sys.path.insert(0,str(ROOT/'mcp'))
from server import command
rows=command('library_catalog')['items'];assert len(rows)>150
byid={r['id']:r for r in rows}
assert not byid['vanilla-dextmaingatedoor01']['enabled']
assert byid['vanilla-conbuttonstand01']['enabled'] and byid['vanilla-powerliftbutton01']['enabled']
profiles=json.load(open(Path(os.environ['ROCK_INTERACTIVE_OBJECTS_DIR'])/'data/world-profiles.json'))['profiles'];profiles={p['id']:p for p in profiles}
for ident in ['redrocket-door','ruined-fridge-door','vanilla-conbuttonstand01','vanilla-powerliftbutton01','vanilla-truckdoor01','vanilla-dextmaingatedoor01','vault111-spouse-pod-lever','power-armor-frame','vault-door-console']:
 s=command('library_select',{'id':ident});assert s['library']['active'] and not s['library']['warnings'],(ident,s['library']['warnings'])
 snapshots={}
 for t in [0,.35,1,.35]:
  s=command('library_seek',{'progress':t});pose=command('pose');nodes={n['name']:n for n in pose['nodes']}
  assert s['library']['markers'] or ident=='power-armor-frame' and .2<t<1,ident
  if ident in profiles and profiles[ident].get('grabSites'):
   expected_count=len(profiles[ident]['grabSites'])+int(profiles[ident]['kind']=='CoveredButton' and t>=profiles[ident]['coverClearance'])
   assert len(s['library']['markers'])==expected_count,ident
   for site,marker in zip(profiles[ident]['grabSites'],s['library']['markers']):
    if not site.get('frames'):continue
    transform=nodes[site['node']]['world']
    expected=[transform['translation'][r]+transform['scale']*sum(transform['rotation'][r*3+c]*site['contact'][c] for c in range(3)) for r in range(3)]
    assert max(abs(a-b) for a,b in zip(expected,marker['point']))<.005,(ident,site['node'],expected,marker['point'])
  for marker in s['library']['markers']:assert all(math.isfinite(v) for v in marker['point'])
  if ident in profiles and t in [0,1]:
   for name,frames in profiles[ident]['tracks'].items():
    assert max(abs(a-b) for a,b in zip(nodes[name]['local']['translation'],frames[int(t)*80]['position']))<.001,(ident,name)
  snapshot=[(n['name'],n['local']) for n in pose['nodes']]
  if t in snapshots:assert snapshot==snapshots[t],ident
  snapshots[t]=snapshot
 assert snapshots[0]!=snapshots[1],ident
command('library_select',{'id':'redrocket-door'})
command('library_review',{'id':'redrocket-door','choice':'exclude','notes':'validation-only selection'})
command('library_reload');r=next(r for r in command('library_catalog')['items'] if r['id']=='redrocket-door');assert r['enabled'] and not r['requestedEnabled'] and r['reviewed']
command('library_review',{'id':'redrocket-door','choice':'keep','notes':''})
command('library_select',{'id':'redrocket-door'});command('library_seek',{'progress':.37})
session=ROOT/'local/validation-reviews/library.session.json';command('save_session',{'path':str(session)})
command('library_select',{'id':'power-armor-frame'});command('open_session',{'path':str(session)})
s=command('state');assert s['library']['id']=='redrocket-door' and abs(s['library']['progress']-.37)<1e-6
try:command('library_seek',{'progress':2});raise AssertionError('invalid progress accepted')
except RuntimeError:pass
assert command('state')['library']['progress']==s['library']['progress']
try:command('library_select',{'id':'power-armor-frame'},revision=0);raise AssertionError('stale command accepted')
except RuntimeError:pass
print('PASS native library poses, part markers, excluded gate, reverse scrubbing, isolated checkbox persistence, sessions and stale-command rejection')

try:command('select_clip',{'index':99999});raise AssertionError('invalid source clip accepted')
except RuntimeError:pass
assert command('state')['library']['active']
