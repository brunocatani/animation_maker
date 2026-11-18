"""Export native, annotated interaction previews and an offline review gallery."""
import html,json,os,re,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
os.environ['ANIMATION_MAKER_VALIDATION']='1'
sys.path.insert(0,str(ROOT/'mcp'))
from server import command
OUT=ROOT/'review/interactive_objects';OUT.mkdir(parents=True,exist_ok=True)
profiles={p['id']:p for p in json.loads((Path(os.environ['ROCK_INTERACTIVE_OBJECTS_DIR'])/'data/world-profiles.json').read_text())['profiles']}
names={r['model']:Path(r.get('asset',r['model'])).stem for r in json.loads((ROOT/'local/catalog.json').read_text())['models']}
items=command('library_catalog')['items'];reviews=json.loads((OUT/'reviews.json').read_text()) if (OUT/'reviews.json').exists() else {}
results=[]
for n,item in enumerate(items):
 ident=item['id'];item['name']=re.sub(r'([a-z0-9])([A-Z])',r'\1 \2',names.get(item['model'],ident));slug=re.sub(r'[^a-zA-Z0-9_-]','_',ident);assert slug
 item['review']=reviews.get(ident,{});item['reviewed']=ident in reviews;item['requestedEnabled']=item['review'].get('requestedEnabled',item['enabled'])
 try:
  command('library_select',{'id':ident})
  for phase,t in [('closed',0),('open',1)]:
   state=command('library_seek',{'progress':t});assert not state['library']['warnings'],state['library']['warnings']
   command('view',{'view':'iso','fit':True})
   if item['kind'] in ('Press','CoveredButton'):
    pose=command('pose');root=next(n for n in pose['nodes'] if n['block']==0)['world'];axis=profiles[ident]['pressAxis'];normal=[-sum(root['rotation'][r*3+c]*axis[c] for c in range(3)) for r in range(3)]
    marker=command('state')['library']['markers'][0]['point'];outside=[a+b*5 for a,b in zip(marker,normal)];base=command('state')['camera'];best=None
    for pitch in [-35,-65]:
     for yaw in [45,135,225,315]:
      candidate=dict(base,rotation=[pitch,0,yaw]);command('view',{'camera':candidate})
      try:
       score=command('project_point',{'point':outside})['depth']-command('project_point',{'point':marker})['depth']
       if best is None or score<best[0]:best=(score,candidate)
      except RuntimeError:pass
    if best:command('view',{'camera':best[1]})
   picture=command('render',{'path':str(OUT/slug/(phase+'.png'))})
   item[phase+'Image']=slug+'/'+phase+'.png'
  item['status']='offline preview verified; current-build game test pending'
 except Exception as e:item['error']=str(e);print('ERROR',ident,e,flush=True)
 results.append(item);print(n+1,len(items),ident,flush=True)
 (OUT/'catalog.json').write_text(json.dumps({'format':'interaction-review-catalog','items':results},indent=2),encoding='utf-8')
cards=[]
for item in results:
 enabled=item['enabled'];ident=html.escape(item['id']);title=html.escape(item['name']);kind=html.escape(item['kind']);model=html.escape(item['model']);status='GAME ENABLED' if enabled else 'EXCLUDED / REFERENCE';color='enabled' if enabled else 'excluded'
 images=''.join(f'<a href="{html.escape(item[k])}"><img loading="lazy" src="{html.escape(item[k])}" alt="{ident} {k}"></a>' for k in ['closedImage','openImage'] if k in item)
 cards.append(f'<article data-search="{ident} {model} {kind}" data-enabled="{str(enabled).lower()}"><div class="tag {color}">{status}</div><h2>{title}</h2><small>{ident}</small><p>{kind}</p><div class="images">{images}</div><p>{html.escape(item.get("reason",""))}</p><small>{model}</small><p class="error">{html.escape(item.get("error",""))}</p></article>')
page='''<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>Interaction review</title><style>
body{margin:0;background:#11181f;color:#dfebee;font:16px system-ui}header{padding:32px 5vw;background:#1b2933}h1{margin:0 0 12px}main{padding:24px 5vw;display:grid;grid-template-columns:repeat(auto-fit,minmax(330px,1fr));gap:20px}article{padding:18px;background:#1c2831;border:1px solid #3a4c56;border-radius:8px}h2{font-size:17px;overflow-wrap:anywhere}.images{display:flex;gap:4px}.images a{width:50%}img{width:100%;aspect-ratio:1/1;object-fit:contain;background:#2e2e2e}.tag{font-size:12px;letter-spacing:.1em;font-weight:700}.enabled{color:#78ebc3}.excluded,.error{color:#f3b48e}small{overflow-wrap:anywhere;color:#9eb4bf}input,select{font:inherit;background:#101920;color:#eff9ff;padding:10px;border:1px solid #587080;border-radius:4px;margin:6px}input{width:min(520px,75%)}p{line-height:1.5}article[hidden]{display:none}</style>
<header><h1>Interaction review library</h1><p>Closed/released on the left; open/pressed on the right. Green crosshairs mark grab or press points. Orange marks an excluded reference. Click an image for its full-size view.</p><p><b>Use Animation Maker → Interaction library</b> to check or uncheck <b>Include in game</b> and save notes. Choices are saved in <code>reviews.json</code>; they do not deploy changes automatically.</p><p>These are offline previews of implemented data, not proof that every object works in-game. Locked and teleporting door references remain excluded. Diamond City's entrance gate has no direct grab control.</p><label>Search <input id="search" placeholder="Door, fridge, lift, power armor…"></label><label>Show <select id="filter"><option value="all">All entries</option><option value="true">Game enabled</option><option value="false">Excluded / reference</option></select></label><span id="count"></span></header><main>'''+''.join(cards)+'''</main><script>function filter(){let q=document.querySelector('#search').value.toLowerCase(),f=document.querySelector('#filter').value,n=0;for(let c of document.querySelectorAll('article')){c.hidden=!c.dataset.search.toLowerCase().includes(q)||(f!=='all'&&c.dataset.enabled!==f);if(!c.hidden)n++}document.querySelector('#count').textContent=n+' entries'}document.querySelector('#search').oninput=filter;document.querySelector('#filter').onchange=filter;filter()</script></html>'''
(OUT/'index.html').write_text(page,encoding='utf-8')
(OUT/'README.txt').write_text('Open index.html for the picture gallery. In Animation Maker, choose Interaction library to preview and mark Include in game. Checkbox changes and notes save to reviews.json. Current runtime enablement and requested selection are separate. Screenshots and pose tests are offline evidence; each new in-game interaction still needs testing. Excluded objects remain visible for review.\n',encoding='utf-8')
assert not any('error' in x for x in results),'Some previews failed; see catalog.json'
print('PASS exported',len(results),'interaction entries and',sum('closedImage' in x for x in results)*2,'native screenshots')
