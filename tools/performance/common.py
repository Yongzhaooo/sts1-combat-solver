"""Paths and source guards for offline extension builds."""
import sys
from pathlib import Path

lab = Path(__file__).resolve().parent
root = lab.parents[1]
ov = root / 'overlay'
gen = ov / 'build/native'
engine = root / 'candidates/sts-ironclad-agent/combat_engine/combat4r/engine-source/include/combat'
variants = ('p1','p3','p4','p5','k1','k2','audit','flow','turns','writes','replay',
            'breakdown','breakdown_k1','hash_only','pack_only','copy_members','copy_audit',
            'same_direct','same_skip','same_audit','overlap','width_cost','width_cases','stream_key','stream_fast',
            'scope_key')
variant = sys.argv[1] if len(sys.argv)>1 and sys.argv[1] in variants else 'ref'
output = ov / 'build/performance' / variant
src = output / 'src'


def read(p):
    return p.read_text(encoding='utf-8')


def write(name, text):
    (src/name).write_text(text, encoding='utf-8', newline='\n')


def rep(text, old, new, n=1):
    if text.count(old)!=n:
        raise ValueError(f'Expected {n} source locations for {old!r}')
    return text.replace(old, new)
