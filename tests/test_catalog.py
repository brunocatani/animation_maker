import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from catalog import model_key,read_world_records,subrecords

ROOT=Path(__file__).resolve().parents[1]
def sub(kind,data):return kind.encode()+struct.pack('<H',len(data))+data
def rec(kind,data,form=0,flags=0):return kind.encode()+struct.pack('<IIIIHH',len(data),flags,form,0,131,0)+data
def group(data):return b'GRUP'+struct.pack('<I',len(data)+24)+b'STAT'+bytes(12)+data
class CatalogTests(unittest.TestCase):
    def test_models_aliases_types_and_compression(self):
        payload=sub('EDID',b'FridgeDoor\0')+sub('MODL',b'SetDressing\\Fridge.nif\0')
        compressed=struct.pack('<I',len(payload))+zlib.compress(payload)
        plugin=rec('TES4',b'',flags=0x80)+group(rec('DOOR',compressed,0x123,0x40000)+rec('STAT',payload,0x124)+rec('STAT',payload,0x125,0x20)+rec('WEAP',payload,0x126))
        with tempfile.TemporaryDirectory(dir=ROOT/'local/tmp') as folder:
            p=Path(folder)/'Fallout4.esm';p.write_bytes(plugin);metadata,rows=read_world_records(p)
        self.assertEqual([r['formId'] for r in rows],['00000123','00000124'])
        self.assertEqual(rows[0]['model'],'meshes/setdressing/fridge.nif');self.assertEqual(metadata['recordCounts']['STAT'],2)
    def test_extended_subrecord(self):
        data=b'a'*70000;raw=sub('XXXX',struct.pack('<I',len(data)))+b'MODL'+b'\0\0'+data
        self.assertEqual(list(subrecords(raw)),[('MODL',data)])
        with self.assertRaises(ValueError):list(subrecords(raw[:-1]))
    def test_invalid_paths_and_headers(self):
        for path in ['../../bad.nif','C:/bad.nif','/bad.nif','Meshes/../bad.nif']:
            with self.assertRaises(ValueError):model_key(path)
        self.assertEqual(model_key('Meshes\\Doors\\Vault.nif'),'meshes/doors/vault.nif')
        with tempfile.TemporaryDirectory(dir=ROOT/'local/tmp') as folder:
            p=Path(folder)/'bad.esm';p.write_bytes(rec('TES4',b'')+b'GRUP'+struct.pack('<I',999)+bytes(16))
            with self.assertRaises(ValueError):read_world_records(p)

if __name__=='__main__':unittest.main()
