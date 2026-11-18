"""Verify the actual MCP adapter, not only its named-pipe helper."""
import asyncio
import json
import os
import sys
from pathlib import Path
from mcp import ClientSession,StdioServerParameters
from mcp.client.stdio import stdio_client

ROOT=Path(__file__).resolve().parents[1]
async def run():
    env=dict(os.environ,TEMP=str(ROOT/'local/tmp'),TMP=str(ROOT/'local/tmp'),PYTHONPYCACHEPREFIX=str(ROOT/'local/pycache'))
    params=StdioServerParameters(command=sys.executable,args=[str(ROOT/'mcp/server.py')],env=env)
    async with stdio_client(params) as streams:
        async with ClientSession(*streams) as session:
            await session.initialize();listing=await session.list_tools();names={t.name for t in listing.tools}
            assert {'get_state','search_catalog','select_object','select_animation','seek','playback','inspect_pose','render_view','save_session','open_session','export_inspection','interaction_mode','edit_grip','interact','save_grip','list_grips','interaction_library'}<=names
            state=await session.call_tool('get_state',{});assert not state.isError
            data=json.loads(next(c.text for c in state.content if c.type=='text'));assert data['catalogModels']>20000
            found=await session.call_tool('search_catalog',{'search':'cryopod01.nif','limit':2});assert not found.isError
            result=json.loads(next(c.text for c in found.content if c.type=='text'));assert result['total']>=1
            library=await session.call_tool('interaction_library',{'operation':'list'});assert not library.isError
            items=json.loads(next(c.text for c in library.content if c.type=='text'))['items'];assert len(items)>150
            assert not next(x for x in items if x['id']=='vanilla-dextmaingatedoor01')['enabled']
            print('PASS real stdio MCP initialization, tool discovery, current native state and catalog search')
if __name__=='__main__':asyncio.run(run())
