"""The releases of the game: the same table as src/runtime/versions.c. id -> (name, SHA-256 of PRINCE.EXE, its place in the source tree)"""
import hashlib
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSIONS = {
    'v10': ('1.0', '09451d0b19755dd03c4f7b3e58d3da63b7ee3bab6ad403732ee19b6c4caf3111', 'original/v10/game/PRINCE.EXE'),
    'v11': ('1.1', '39cab67459cdc82b076eb82877737de74487ad787a5cfb81a2f5328440ee4e5d', 'original/v11/PoP1_1/PRINCE.EXE'),
    'v13': ('1.3', '1315bbf282c85a5d014ff4ef24b3a015f639a503044b43abe17fe0a33e55341d', 'original/v13/PoP1_3/PRINCE.EXE'),
    'v14': ('1.4', '30f96da959e8a56739467fe6be4f57b0d0b9f219e08be2a9be2adc2160f38dbe', 'original/v14/PoP1_4/PRINCE.EXE'),
}


def exe_of(version):
    return os.path.join(ROOT, *VERSIONS[version][2].split('/'))


def version_of(exe):
    """The id of an executable, None if it is no known release."""
    with open(exe, 'rb') as f:
        sha = hashlib.sha256(f.read()).hexdigest()
    return next((v for v, (_, s, _) in VERSIONS.items() if s == sha), None)
