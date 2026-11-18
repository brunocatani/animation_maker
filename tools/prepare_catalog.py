"""Prepare vanilla source assets through BSA MCP, then index in Animation Maker.

Run manually. Resumable inspection cache; no game process or source writes.
"""
import argparse
import asyncio
import json
import os
import re
import subprocess
from collections import Counter
from contextlib import AsyncExitStack
from pathlib import Path
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client
from catalog import read_world_records, model_key

ROOT=Path(__file__).resolve().parents[1]
DATA=os.environ.get('FO4VR_DATA_DIR')

def atomic(path,value):
    path.parent.mkdir(parents=True,exist_ok=True)
    pending=path.with_suffix(path.suffix+'.writing')
    pending.write_text(json.dumps(value,ensure_ascii=False,indent=2),encoding='utf-8');pending.replace(path)

def result(reply):
    value=json.loads(next(c.text for c in reply.content if c.type=='text'))
    if reply.isError or not value.get('ok',True):raise RuntimeError(str(value)[:1500])
    return value

async def prepare(args):
    game=Path(args.game_data);local=ROOT/'local';assets=local/'assets'
    (local/'tmp').mkdir(parents=True,exist_ok=True)
    env=dict(os.environ,TEMP=str(local/'tmp'),TMP=str(local/'tmp'),PYTHONPYCACHEPREFIX=str(local/'pycache'))
    metadata,records=read_world_records(game/'Fallout4.esm')
    models={}
    for record in records:models.setdefault(record['model'],{'model':record['model'],'records':[]})['records'].append(record)
    print(f'{len(records)} base records / {len(models)} unique world models',flush=True)
    atomic(local/'record-census.json',{'metadata':metadata,'models':list(models.values())})
    async with AsyncExitStack() as stack:
        async def connect(server):
            streams=await stack.enter_async_context(stdio_client(StdioServerParameters(command='python',args=[str(Path(os.environ[server.upper()+'_DIR'])/'server.py')],env=env)))
            session=await stack.enter_async_context(ClientSession(*streams));await session.initialize();return session
        bsa=await connect('bsa_mcp')
        inventories={}
        for filename in ['Fallout4 - Meshes.ba2','Fallout4 - MeshesExtra.ba2']:
            archive=game/filename
            if not archive.is_file():continue
            async def inventory(prefix):
                listed=result(await bsa.call_tool('bsa_list',{'archive_path':str(archive),'regex_filters':['(?i)^'+prefix+'[^\\r\\n]*\\.nif$'],'max_entries':10000}))
                if not listed['truncated']:return listed['entries']
                entries=[]
                # Disjoint next-character buckets also cover punctuation/spaces.
                for group in ['[a-f]','[g-m]','[n-s]','[t-z]','[0-9]','[^a-z0-9]']:
                    entries.extend(await inventory(prefix+group))
                return entries
            # Precombined meshes are placed-scene batches, not base-object models.
            entries=await inventory(r'meshes\\(?!precombined\\)')
            listed={'archive':str(archive),'entries':entries,'entryCount':len(entries),'truncated':False}
            atomic(local/'inventory'/f'{filename}.json',listed)
            inventories[str(archive)]={model_key(x['path']):x['path'] for x in listed['entries']}
        for key,row in models.items():
            matches=[(archive,entries[key]) for archive,entries in inventories.items() if key in entries]
            if len(matches)>1:
                row.update(status='ambiguous',diagnostic='Multiple base mesh archives contain this path',sources=[a for a,p in matches]);continue
            if not matches:row.update(status='missing',diagnostic='Model absent from base mesh archives');continue
            row['archive'],row['archivePath']=matches[0]
            row['asset']='local/assets/'+row['archivePath'].replace('\\','/')
            row['status']='uninspected'
        # Separate companion pieces remain browseable even without a direct base
        # record, but are labelled archive-only rather than invented FormIDs.
        for archive,entries in inventories.items():
            for key,path in entries.items():
                if key in models or key.startswith(('meshes/actors/','meshes/weapons/','meshes/armor/','meshes/clothes/','meshes/interface/','meshes/loadscreenart/','meshes/precombined/')):continue
                models[key]={'model':key,'records':[],'archive':archive,'archivePath':path,'asset':'local/assets/'+path.replace('\\','/'),'status':'uninspected','archiveOnly':True}
        for archive in inventories:
            missing=[r for r in models.values() if r.get('archive')==archive and not (ROOT/r['asset']).is_file()]
            batches=[];batch=[];length=0
            for row in missing:
                pattern=re.escape(row['archivePath'])
                if batch and length+len(pattern)>3400:batches.append(batch);batch=[];length=0
                batch.append(pattern);length+=len(pattern)+1
            if batch:batches.append(batch)
            for number,batch in enumerate(batches):
                value=result(await bsa.call_tool('bsa_extract',{'archive_path':archive,'destination_path':str(assets),'regex_filters':['(?i)^(?:'+'|'.join(batch)+')$'],'max_processed_files':len(batch)+1}))
                if value['matchedEntryCount']!=len(batch):raise RuntimeError('Extraction selection did not match inventory')
                if number%20==0:print(f'Extract {Path(archive).name}: batch {number+1}/{len(batches)}',flush=True)
        rows=sorted(models.values(),key=lambda r:r['model'])
        previous_path=local/'catalog.json'
        previous={r['model']:r for r in json.loads(previous_path.read_text())['models']} if previous_path.is_file() else {}
        for row in rows:
            old=previous.get(row['model'],{})
            if row.get('asset')==old.get('asset') and old.get('inspector')=='Animation Maker native NifModel':
                row.update({k:old[k] for k in ['status','sequences','graphs','externalGraph','controllerTypes','blockTypes','sha256','inspector'] if k in old})
        atomic(previous_path,{'format':'animation-maker-catalog','version':1,'metadata':metadata,
            'counts':dict(Counter(r['status'] for r in rows)),'recordCount':len(records),'modelCount':len(rows),'models':rows,'failures':[]})
    executable=ROOT/'build-fast/dist/AnimationMaker/AnimationMaker.exe'
    if not executable.is_file():raise RuntimeError('Assets prepared. Build Animation Maker, then run preparation again to index them.')
    # This is the product's explicit native catalog operation, using the same
    # model library as its viewer. MCP independently verifies research fixtures.
    subprocess.run([str(executable),'--project',str(ROOT),'--index-catalog'],check=True,env=env,
                   creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--game-data',default=DATA,required=DATA is None);args=parser.parse_args()
    asyncio.run(prepare(args))
