"""Bounded, read-only base-plugin model census; no NIF or archive parsing.

Record/subrecord framing follows Reload Maker's EspReader. The small
reader selects only world-object records, retaining every model alias.
"""
import hashlib
import struct
import zlib
from pathlib import Path, PurePosixPath

WORLD_TYPES = {'ACTI', 'TACT', 'CONT', 'DOOR', 'FURN', 'STAT', 'MSTT', 'TREE',
               'FLOR', 'LIGH', 'MISC', 'ALCH', 'AMMO', 'BOOK', 'KEYM', 'NOTE', 'ANIO', 'ADDN'}

def model_key(value):
    value=value.replace('\\','/').strip().lower()
    if value.startswith('meshes/'):value=value[7:]
    if not value or value.startswith('/') or ':' in value or '..' in PurePosixPath(value).parts:
        raise ValueError('Invalid model path: '+value)
    return 'meshes/'+value

def subrecords(data):
    pos=0;extended=None
    while pos<len(data):
        if pos+6>len(data):raise ValueError('Truncated subrecord header')
        kind=data[pos:pos+4].decode('ascii');length=struct.unpack_from('<H',data,pos+4)[0];pos+=6
        if kind=='XXXX':
            if length!=4 or pos+4>len(data) or extended is not None:raise ValueError('Invalid extended subrecord')
            extended=struct.unpack_from('<I',data,pos)[0];pos+=4;continue
        if extended is not None:length=extended;extended=None
        if pos+length>len(data):raise ValueError('Truncated subrecord payload')
        yield kind,data[pos:pos+length];pos+=length
    if extended is not None:raise ValueError('Unconsumed extended subrecord')

def read_world_records(path):
    path=Path(path);data=path.read_bytes()
    if len(data)<24 or data[:4]!=b'TES4':raise ValueError('Not a Bethesda plugin')
    localized=bool(struct.unpack_from('<I',data,8)[0]&0x80)
    rows=[];counts={};rejected=[]
    def walk(start,end,depth=0):
        if depth>64:raise ValueError('Plugin group nesting exceeds 64')
        pos=start
        while pos<end:
            if pos+24>end:raise ValueError('Truncated plugin header')
            kind=data[pos:pos+4].decode('ascii');size,flags,form=struct.unpack_from('<III',data,pos+4)
            if kind=='GRUP':
                if size<24 or pos+size>end:raise ValueError('Invalid plugin group extent')
                walk(pos+24,pos+size,depth+1);pos+=size;continue
            stop=pos+24+size
            if stop>end:raise ValueError('Record outside its group')
            counts[kind]=counts.get(kind,0)+1
            if kind in WORLD_TYPES and not flags&0x20:
                raw=data[pos+24:stop]
                if flags&0x40000:
                    if len(raw)<4:raise ValueError('Truncated compressed record')
                    expected=struct.unpack_from('<I',raw)[0]
                    if expected>64*1024*1024:raise ValueError('Oversized compressed record')
                    decompressor=zlib.decompressobj();raw=decompressor.decompress(raw[4:],expected+1)
                    if len(raw)!=expected or not decompressor.eof:raise ValueError('Compressed record size mismatch')
                fields=list(subrecords(raw));models=[v for k,v in fields if k=='MODL']
                editor=next((v.rstrip(b'\0').decode('utf-8',errors='replace') for k,v in fields if k=='EDID'),'')
                name=next((v.rstrip(b'\0').decode('utf-8',errors='replace') for k,v in fields if k=='FULL' and not localized),'')
                for model in models:
                    value=model.rstrip(b'\0').decode('utf-8',errors='replace')
                    if not value:continue
                    try:key=model_key(value)
                    except ValueError as exc:rejected.append({'formId':f'{form:08X}','error':str(exc)});continue
                    if not key.endswith('.nif'):rejected.append({'formId':f'{form:08X}','model':value,'error':'Non-NIF model'});continue
                    rows.append({'formId':f'{form:08X}','type':kind,'editorId':editor,'name':name,'model':key})
            pos=stop
    walk(0,len(data))
    return {'source':str(path),'sha256':hashlib.sha256(data).hexdigest(),'recordCounts':counts,
            'scope':'Base Fallout4.esm world-object models; excludes DLC, mod overrides, actors and weapon/equipment assemblies',
            'localized':localized,'rejected':rejected},rows
