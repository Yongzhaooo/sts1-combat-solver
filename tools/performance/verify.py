"""Fresh differential control for the eight roots or the full local fixture set."""
import argparse
from collections import Counter
from pathlib import Path
import hashlib
import json
import time
from common import root, variants
from runtime import load

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('mode', choices=['ref',*variants])
parser.add_argument('--runtime', type=Path, default=root)
parser.add_argument('--budget', type=int, choices=[250,1000,8000], default=1000)
parser.add_argument('--out', type=Path, required=True)
parser.add_argument('--compare', type=Path)
parser.add_argument('--defect-beam', action='store_true',
                    help='additional timing subset from the full 250-budget reference')
args = parser.parse_args()
if args.defect_beam and (args.budget != 250 or not args.compare):
    parser.error('--defect-beam requires --budget 250 and --compare with the full corpus')
if args.mode!='ref' and (not args.compare or args.runtime!=root):
    parser.error('An experiment needs a reference file and the current checkout')
runtime = args.runtime.resolve()
ext = load(args.mode, runtime)
from check_state_digest import Runtime
from check_step_replay import step_view, gaps
rt = Runtime(runtime)
assert getattr(rt.native,'native',rt.native) is ext
if args.budget==250:
    cases = sorted((runtime/'fixtures/combat-exams').rglob('*.json'))
    cases += sorted((runtime/'fixtures/native').rglob('*.json.gz'))
    assert len(cases)==511
else:
    import sys
    sys.path.insert(0,str(root/'tools'))
    from check_four_class_core import CASES
    cases = [runtime/'fixtures/combat-exams'/(name+'.json') if hero=='IRONCLAD'
             else runtime/'fixtures/native'/hero/(name+'.json.gz') for hero,name in CASES]
    assert len(cases)==8


def import_root(path, hero):
    if path.suffix=='.json':
        rt.load(path)
    else:
        case = gaps.read_case(path)
        assert case['character']==hero
        rt.root = rt.advisor.search.comparator.import_battle(step_view(case,0),require_search_state=True)
        rt.target = {}
        ext.set_incense_targets([])
        ext.set_max_hp_gain_weight(1.0)
        ext.resume()


def solve():
    before = rt.reset()
    if args.mode == 'copy_audit':
        assert ext._copy_test(rt.root) and rt.snapshot(rt.root) == before
    if args.mode in ('p1', 'overlap'):
        ext._new_batch()
    if args.mode == 'overlap' and args.budget == 1000:
        assert ext._overlap_test(rt.root) and rt.snapshot(rt.root) == before
    start = time.perf_counter()
    plan, final = rt.plan(rt.root,args.budget)
    seconds = time.perf_counter()-start
    assert rt.snapshot(rt.root)==before and not plan['memory_capped'] and plan['actions']
    stats = plan.pop('_stats',{})
    if args.mode == 'p4' and args.budget == 1000:
        n, depth, siblings, barriers, negative, size, end = ext._roundtrip(rt.root, plan['actions'])
        assert n + barriers == len(plan['actions']) and n and negative >= 10
        assert rt.snapshot(rt.root) == before and end == final
        stats['roundtrip'] = dict(changes=n, depth=depth, siblings=siblings, barriers=barriers,
                                  negative=negative, payload=size)
    for key in ('memory_peak','memory_beam','memory_mcts','saved_steps','saved_passes'):
        plan.pop(key,None)
    trace = []
    for action in plan['actions']:
        bits = action & 0xffffffff
        if hasattr(ext,'_keys'):
            from check_keys import compare
            compare(*ext._keys(rt.bc))
        trace.append([rt.bc.state_digest(),rt.legal()])
        assert rt.sts.SearchAction.from_bits(bits).is_valid(rt.bc)
        assert not rt.step(bits)
    assert rt.bc.state_digest()==final and int(rt.bc.outcome)==plan['outcome']
    if hasattr(ext,'_keys'):
        compare(*ext._keys(rt.bc))
    digest = hashlib.sha256(json.dumps(trace).encode()).hexdigest()
    return dict(plan=plan,trace=digest,final=final),stats,seconds


control = {}
if args.compare:
    rows = args.compare.read_text(encoding='utf8').splitlines()
    control = {r['path']:r for r in map(json.loads,rows)}
    assert len(control)==len(rows)==len(cases)
    if args.defect_beam:
        # Select only by the frozen control. Never inspect candidate times or outcomes.
        assert set(control) == {p.relative_to(runtime).as_posix() for p in cases}
        assert all(r['budget'] == 250 for r in control.values())
        control = {p: r for p, r in control.items() if r['hero'] == 'DEFECT'
                   and 'result' in r and r['result']['plan']['loop_beam_transitions'] > 0}
        cases = [p for p in cases if p.relative_to(runtime).as_posix() in control]
        assert len(cases) == 11
valid, blocked = Counter(), Counter()
depths, siblings = Counter(), Counter()
steps = 0
with args.out.open('x',encoding='utf8') as out:
    for path in cases:
        hero = json.loads(path.read_text(encoding='utf8'))['initial']['snapshot']['character'] if path.suffix=='.json' else path.parent.name
        row = dict(path=path.relative_to(runtime).as_posix(),hero=hero,budget=args.budget,
                   sha=hashlib.sha256(path.read_bytes()).hexdigest())
        try:
            import_root(path,hero)
        except ValueError as exc:
            if args.budget!=250:
                raise
            row['error'] = str(exc)
            blocked[hero]+=1
        else:
            if args.mode=='audit' and path.stem=='awakened-one-shrug-body-slam':
                assert ext._k2_test(rt.root)
            row['result'],row['stats'],row['seconds'] = solve()
            if 'roundtrip' in row['stats']:
                info = row['stats']['roundtrip']
                depths[hero] = max(depths[hero], info['depth'])
                siblings[hero] += info['siblings']
            steps += len(row['result']['plan']['actions'])
            valid[hero]+=1
        print(json.dumps(row),file=out,flush=True)
        if args.compare:
            old = control.pop(row['path'])
            for k in ('path','hero','budget','sha','error','result'):
                assert old.get(k)==row.get(k),(row['path'],k)
assert not control
if args.defect_beam:
    assert valid == Counter(DEFECT=11) and not blocked
else:
    assert len(valid)==4
if args.mode == 'p4' and args.budget == 1000:
    assert all(depths[h] >= 2 and siblings[h] > 0 for h in valid)
print('verified',dict(valid),'steps',steps,'unverified',dict(blocked))
if blocked:
    raise SystemExit(2)
