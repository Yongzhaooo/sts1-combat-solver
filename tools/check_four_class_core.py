"""Deterministic per-class native plan, legal-action and replay comparison. Run builds in separate processes."""
import argparse
from pathlib import Path
import json
import sys
import time

CASES = (
    ('IRONCLAD','awakened-one-shrug-body-slam'),
    ('IRONCLAD','time-eater-rage-pommel'),
    ('DEFECT','defect-a0-00-b0'),
    ('DEFECT','defect-a0-00-b1'),
    ('THE_SILENT','silent-Prepared'),
    ('THE_SILENT','silent-Concentrate-up'),
    ('WATCHER','watcher-Eruption'),
    ('WATCHER','watcher-Vault-up'),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime',type=Path,default=Path(__file__).resolve().parents[1])
    parser.add_argument('--out',type=Path)
    parser.add_argument('--compare',type=Path)
    args = parser.parse_args()
    root = args.runtime.resolve()
    sys.path.insert(0,str(root/'tools'))
    from check_state_digest import Runtime
    rt = Runtime(root)
    assert __debug__
    from check_step_replay import step_view, gaps
    results = {}
    for hero,name in CASES:
        if hero == 'IRONCLAD':
            rt.load(root/'fixtures/combat-exams'/(name+'.json'))
        else:
            case = gaps.read_case(root/'fixtures/native'/hero/(name+'.json.gz'))
            assert case['character']==hero
            rt.root = rt.advisor.search.comparator.import_battle(step_view(case,0),require_search_state=True)
            rt.target = {}
            rt.native.set_incense_targets([])
            rt.native.set_max_hp_gain_weight(1.0)
            rt.native.resume()
        before = rt.reset()
        start = time.perf_counter()
        plan,final = rt.plan(rt.root,1000)
        seconds = time.perf_counter()-start
        assert rt.snapshot(rt.root) == before, name
        assert not plan['memory_capped'] and plan['actions'], name
        trace = []
        for bits in plan['actions']:
            legal = rt.legal()
            trace.append([rt.bc.state_digest(),legal])
            assert rt.sts.SearchAction.from_bits(bits & 0xffffffff).is_valid(rt.bc), name
            err = rt.step(bits & 0xffffffff)
            assert not err,(name,err)
        assert rt.bc.state_digest()==final and int(rt.bc.outcome)==plan['outcome'],name
        results[name] = dict(hero=hero,trace=trace,final=final,plan={k:plan[k] for k in
                             ('actions','outcome','hp','post_hp','max_hp','value','simulations')})
        print(hero,name,len(trace),round(seconds,4),flush=True)
    if args.compare:
        control=json.loads(args.compare.read_text(encoding='utf8'))
        assert control.keys()==results.keys()
        for name,row in results.items():
            assert json.loads(json.dumps(row))==control[name],name
    if args.out:
        with args.out.open('x',encoding='utf8') as f:
            json.dump(results,f)
    print('Checked',len(results),'plans and',sum(len(r['trace']) for r in results.values()),'steps')


if __name__=='__main__':
    main()
