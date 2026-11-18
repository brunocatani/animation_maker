"""Write Animation Maker's generated collision into a FO4 NIF.

Usage: python -I tools/collision_export.py <job.json>

The Maker writes the job (source NIF, output path, a scratch folder and, per
collision part, its node, Havok layer, mass, material and convex hull points
in that node's frame). Every NIF operation goes through nif_mcp's own
functions (imported from NIF_MCP_DIR):

1. remove the existing collision object on each replaced node, highest block
   first so lower indices stay valid;
2. nif_add_collision_hulls on each part's node (one BSX on the root only);
3. nif_elric_process serialises the bodies to bhkNPCollisionObject /
   bhkPhysicsSystem;
4. nif_info confirms one physics system per part.

Progress goes to stdout line by line; the last line is the JSON result.
"""
import json
import os
import shutil
import sys
from pathlib import Path

NIF_MCP_DIR = os.environ.get('NIF_MCP_DIR', '')


def finish(result):
    print(json.dumps(result), flush=True)
    sys.exit(0 if result.get('ok') else 1)


def main():
    if len(sys.argv) != 2:
        finish({'ok': False, 'error': 'usage: collision_export.py <job.json>'})
    if not NIF_MCP_DIR:
        finish({'ok': False, 'error': 'Set NIF_MCP_DIR to the nif_mcp checkout'})
    sys.path.insert(0, NIF_MCP_DIR)
    try:
        import server as nif
    except Exception as error:  # Missing nif_mcp or its requirements.
        finish({'ok': False, 'error': f'cannot import nif_mcp from {NIF_MCP_DIR}: {error}'})

    job = json.loads(Path(sys.argv[1]).read_text(encoding='utf-8'))
    work = Path(job['work'])
    output = Path(job['output'])
    step = 0
    current = work / 'step0.nif'
    shutil.copy2(job['source'], current)

    def next_path():
        nonlocal step
        step += 1
        return work / f'step{step}.nif'

    def require(result, what):
        if not result.get('ok'):
            finish({'ok': False, 'error': f'{what} failed', 'detail': result})
        return result

    def blocks(path):
        return require(nif.nif_blocks(str(path)), 'nif_blocks')['data']

    def target_of(path, index):
        dump = require(nif.nif_dump(str(path), block=index, max_array=4), f'nif_dump {index}')
        for field in dump['data']['block'].get('c', []):
            if field.get('n') == 'Target':
                return field.get('link')
        return None

    replaced = set(job['removeCollisionOn'])
    listing = blocks(current)
    names = {b['index']: b.get('name') for b in listing}
    victims = [b['index'] for b in listing
               if b['type'] in ('bhkNPCollisionObject', 'bhkCollisionObject') and names.get(target_of(current, b['index'])) in replaced]
    for index in sorted(victims, reverse=True):
        out = next_path()
        print(f'Removing old collision block {index}', flush=True)
        require(nif.nif_cast_spell('Block/Remove Branch', str(current), output_path=str(out), block=index, force=True),
                f'removing collision block {index}')
        current = out

    has_bsx = any(b['type'] == 'BSXFlags' for b in blocks(current))
    for part in job['parts']:
        listing = blocks(current)
        node = next((b['index'] for b in listing if b.get('name') == part['node'] and 'Node' in b['type']), None)
        if node is None:
            finish({'ok': False, 'error': f"node {part['node']} is not in the NIF"})
        hulls = {
            'havokScale': job['havokScale'],
            # nif_add_collision_hulls merges points closer than precision; its
            # 0.25 default collapses thin pieces.
            'precision': 0.001,
            'layer': part['layer'],
            'material': part['material'],
            'mass': part['mass'],
            'bsx': node == 0 and not has_bsx,
            'hulls': part['hulls'],
        }
        hull_path = work / f"{part['node']}.hulls.json".replace(':', '_')
        hull_path.write_text(json.dumps(hulls), encoding='utf-8')
        out = next_path()
        print(f"Adding {len(part['hulls'])} hulls to {part['node']} (layer {part['layer']})", flush=True)
        require(nif.nif_add_collision_hulls(str(current), str(hull_path), str(out), root_block=node, overwrite=True),
                f"adding hulls to {part['node']}")
        has_bsx = has_bsx or hulls['bsx']
        current = out

    print('Running Elric', flush=True)
    output.parent.mkdir(parents=True, exist_ok=True)
    require(nif.nif_elric_process(str(current), str(output), overwrite=True, timeout_seconds=900), 'Elric')
    info = require(nif.nif_info(str(output)), 'nif_info')
    systems = info['data']['blockTypes'].get('bhkPhysicsSystem', 0)
    if systems < len(job['parts']):
        finish({'ok': False, 'error': f"Elric output has {systems} physics systems for {len(job['parts'])} parts"})
    finish({'ok': True, 'output': output.as_posix(), 'parts': len(job['parts']), 'physicsSystems': systems,
            'removedCollisionObjects': len(victims), 'size': output.stat().st_size})


if __name__ == '__main__':
    main()
