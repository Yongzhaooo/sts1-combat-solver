"""Step-by-step state differential and self-checks for speed-up changes to the combat engine.

The engine's BattleContext has a full-state digest (combat/StateDigest.h; Python: bc.state_digest(),
bc.state_leaves()). A speed-up that claims identical decisions should also produce identical state
at every step, and this tool checks that. A "runtime" is a checkout (or archive) of this repository
that has been built with tools/build_solver_runtime.py; both builds must contain StateDigest.h
(cherry-pick the digest commit onto the baseline).

  python tools/check_state_digest.py --smoke
      CI set, tens of seconds: layout + comparator mutation + self diff + determinism, on the
      three combat-exam roots of this checkout.
  python tools/check_state_digest.py --check-layout
      Static: every data member of the digested structs is read by StateDigest.h (or named in a
      "digest-skip: member" comment there). Needs no build.
  python tools/check_state_digest.py --diff BASE_ROOT [CAND_ROOT] [--roots FILE...] [--walks 3 --steps 80 --seed 1]
      Random legal-action walks (fixed seed) executed in two builds in lockstep; stops each walk
      at the first step whose legal-action list, outcome or digest differs and names the fields.
      CAND_ROOT defaults to this checkout. Roots are combat-exam fixtures (.json) or recorded
      root views (.json.gz with a "view"); "@list.txt" reads one path per line. Exit 1 on a finding.
  python tools/check_state_digest.py --self-test [--mutations N]
      Mutation self-check of the comparator: flips every bit of every writable field (native
      audit, and N sampled flips through the Python comparator, 0 = all) and every bit of the
      comparator's own input; each must be detected and the right field named.
  python tools/check_state_digest.py --determinism [--sims 1000 --threads 4]
      Same root, same budget: repeated plan() in one process, plan() from N threads at once and
      plan() in a fresh process must agree on every field of the plan and on the end-state digest.

Add --runtime ROOT to run the single-build modes against another build (default: this checkout).
Limits: a queued Action is compared by position and clear flag, not by callable (ring layout differs between builds); list sizes are
compared but not flipped; random walks cover the engine's step function, not the search.
"""
import argparse
import gzip
import json
import os
import random
import re
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve()
REPO = HERE.parents[1]
ENGINE = REPO / 'candidates/sts-ironclad-agent/combat_engine/combat4r/engine-source'
DEFAULT_ROOTS = sorted((REPO / 'fixtures/combat-exams').glob('*.json'))


# ---------------------------------------------------------------- comparator (the part under test)

def diff_leaves(a, b, limit=8):
    """Leaves that differ or exist on one side only: [(name, a_value, b_value)], digest order."""
    out = [(k, v, b.get(k)) for k, v in a.items() if k not in b or b[k] != v]
    out += [(k, None, v) for k, v in b.items() if k not in a]
    return out[:limit]


def compare_states(a, b):
    """a, b = (digest, leaves). None when equal, else the differing leaves.

    A digest that disagrees with the leaf listing is itself a finding (a blind spot in one of them).
    """
    (da, la), (db, lb) = a, b
    diffs = diff_leaves(la, lb)
    if da == db:
        return [(name + ' (digest equal)', x, y) for name, x, y in diffs] or None
    return diffs or [('<digest>', da, db)]


# ---------------------------------------------------------------- a runtime inside this process

class Runtime:
    def __init__(self, root):
        root = Path(root).resolve()
        sys.path.insert(0, str(root / 'overlay'))
        from backend import Advisor
        import backend
        self.backend = backend
        self.advisor = Advisor()
        self.sts = self.advisor.search.sts
        self.native = self.advisor.native_search
        self.live = self.advisor.search.native
        self.root = self.bc = None
        self.target = {}
        if not hasattr(self.sts.BattleContext, 'state_digest'):
            raise SystemExit(f'{root}: this build has no state_digest (cherry-pick the digest commit and rebuild)')

    def load(self, path):
        path = Path(path)
        if path.suffix == '.json':
            case = json.loads(path.read_text(encoding='utf-8'))
            initial = case['initial']
            bc = self.sts.BattleContext.from_snapshot(initial['snapshot'], int(initial['snapshot']['seed']))
            bc.potion_bark_flip = initial['potion_bark_flip']
            self.live.import_search_state(bc, initial['search_state'])
            self.target = case.get('quality', {})
            self.native.set_max_hp_gain_weight(self.target.get('max_hp_gain_weight', 1.0))
            self.native.set_incense_targets(self.target.get('incense_targets', []))
        else:
            data = json.load(gzip.open(path, 'rt', encoding='utf-8'))
            view = data['view']
            shuffle = view['game']['combat_state'].get('end_turn_shuffle')
            if shuffle and shuffle.get('mode') == 'headless_xs128':      # same rewrite as the r11 root evaluation
                view['game']['combat_state']['end_turn_shuffle'] = dict(mode='basemod_seeded', shared_rng_initialized=False)
            player = view['game']['combat_state']['player']
            if player.get('stance') == 'NEUTRAL':                        # roots recorded before the importer took the game's spelling
                player['stance'] = 'Neutral'
            bc = self._import_view(view)
            self.target = {}
        self.root = bc
        self.bc = bc.clone()
        self.native.resume()
        return self.snapshot()

    def _import_view(self, view):
        s = self.advisor.search
        game = view['game']
        bridge = s.comparator.bridge
        pools = {name: [self.sts.CardId(self.sts.card_id_from_name(bridge.CARD_ALIASES.get(card, bridge.enum_key(card))))
                        for card in cards] for name, cards in game.get('solver_card_pools', {}).items()}
        self.native.set_card_pools(pools)
        self.native.set_discovery_reroll(game.get('solver_discovery_reroll', True))
        self.native.set_discovery_frames(game.get('solver_discovery_frames') is True)
        import_view = {**view, 'game': {**game, 'seed': int(game['seed']) % (1 << 64)}}
        bridge.require_channel_counts(import_view['game'])
        battle = s.comparator.import_battle(import_view, require_search_state=True)
        if game['screen_type'] != 'NONE':
            self.live.import_start_selection(battle, self.backend.start_selection(s.comparator, view))
        return battle

    def reset(self):
        self.bc = self.root.clone()
        return self.snapshot()

    def snapshot(self, bc=None):
        bc = self.bc if bc is None else bc
        return bc.state_digest(), bc.state_leaves()

    def legal(self):
        end = self.sts.SearchActionType.END_TURN
        return [(int(a.bits), a.action_type == end) for a in self.sts.get_legal_actions(self.bc)]

    def step(self, bits):
        try:
            self.native.execute(self.bc, bits)
        except Exception as error:
            return f'{type(error).__name__}: {error}'
        return None

    def describe(self, bits):
        try:
            return self.sts.SearchAction.from_bits(bits).desc(self.bc)
        except Exception as error:
            return f'<{error}>'

    def plan(self, bc, sims):
        plan = dict(self.native.plan(bc, sims, [], int(self.target.get('recovery_credit', 0)), 0, False, False, False))
        end = bc.clone()
        for bits in plan['actions']:
            self.native.execute(end, bits & 0xffffffff)
        return json.loads(json.dumps(plan)), end.state_digest()


# ---------------------------------------------------------------- worker process (one build per process)

def worker(root):
    runtime = Runtime(root)
    state = lambda: dict(digest=runtime.bc.state_digest(), legal=runtime.legal(), outcome=int(runtime.bc.outcome))
    # Test hook for the differential itself: STS_DIGEST_INJECT=step:field:bit flips one bit of one field after that step.
    inject = os.environ.get('STS_DIGEST_INJECT')
    steps = 0
    for line in sys.stdin:
        msg = json.loads(line)
        cmd = msg['cmd']
        if cmd == 'load':
            try:
                runtime.load(msg['path'])
            except Exception as error:     # a root this build cannot import is a result, not a crash
                print(json.dumps(dict(error=f'{type(error).__name__}: {error}'[:300])), flush=True)
                continue
            reply = state()
        elif cmd == 'reset':
            steps = 0
            runtime.reset()
            reply = state()
        elif cmd == 'step':
            error = runtime.step(msg['bits'])
            steps += 1
            if inject and not error and steps == int(inject.split(':')[0]):
                _, field, bit = inject.split(':')
                table = runtime.bc.state_leaf_table()
                ok, runtime.bc = runtime.bc.state_flip([r[0] for r in table].index(field), int(bit))
            reply = dict(error=error) if error else state()
            if inject and steps == int(inject.split(':')[0]):
                reply['injected'] = True
        elif cmd == 'leaves':
            reply = dict(leaves=runtime.bc.state_leaves(), digest=runtime.bc.state_digest())
        elif cmd == 'describe':
            reply = dict(text=runtime.describe(msg['bits']))
        elif cmd == 'plan':
            runtime.load(msg['path'])
            plan, digest = runtime.plan(runtime.root, msg['sims'])
            reply = dict(plan=plan, digest=digest)
        else:
            raise SystemExit('unknown command ' + cmd)
        print(json.dumps(reply), flush=True)


class Peer:
    def __init__(self, root, inject=None):
        env = {**os.environ, **({'STS_DIGEST_INJECT': inject} if inject else {})}
        self.proc = subprocess.Popen([sys.executable, str(HERE), '--worker', str(root)], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, text=True, encoding='utf-8', env=env)

    def send(self, **msg):
        self.proc.stdin.write(json.dumps(msg) + '\n')
        self.proc.stdin.flush()

    def read(self):
        line = self.proc.stdout.readline()
        if not line:
            raise SystemExit('worker exited: ' + str(self.proc.poll()))
        return json.loads(line)

    def call(self, **msg):
        self.send(**msg)
        return self.read()

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=60)


# ---------------------------------------------------------------- 1. step differential

def expand(paths):
    out = []
    for p in paths:
        if str(p).startswith('@'):
            out += [Path(line.strip()) for line in Path(str(p)[1:]).read_text().splitlines() if line.strip()]
        else:
            out.append(Path(p))
    return out


def diff_run(base, cand, roots, walks, steps, seed, quiet=False, inject=None):
    a, b = Peer(base), Peer(cand, inject)
    findings, checked, skipped, injected, ended = [], 0, [], 0, 0

    def both(**msg):
        a.send(**msg); b.send(**msg)
        return a.read(), b.read()

    def finding(root, walk, step, trail, why, extra=None):
        row = dict(root=str(root), walk=walk, step=step, why=why, actions=list(trail), **(extra or {}))
        findings.append(row)
        if not quiet:
            print('DIFF', json.dumps(row, ensure_ascii=False))

    for root in roots:
        ra, rb = both(cmd='load', path=str(root))
        if 'error' in ra or 'error' in rb:
            if ra.get('error') == rb.get('error'):
                skipped.append((root.name, ra['error']))
            else:
                finding(root, None, 0, [], 'root import differs', dict(base=ra.get('error'), cand=rb.get('error')))
            continue
        if ra['digest'] != rb['digest']:
            la, lb = a.call(cmd='leaves')['leaves'], b.call(cmd='leaves')['leaves']
            finding(root, None, 0, [], 'root import differs', dict(fields=diff_leaves(la, lb)))
            continue
        for walk in range(walks):
            rng = random.Random(f'{seed}/{root.name}/{walk}')
            ra, rb = both(cmd='reset')
            trail = []
            for step in range(steps):
                if ra['legal'] != rb['legal']:
                    finding(root, walk, step, trail, 'legal action lists differ',
                            dict(only_base=[x for x in ra['legal'] if x not in rb['legal']][:5],
                                 only_cand=[x for x in rb['legal'] if x not in ra['legal']][:5]))
                    break
                legal = ra['legal']
                if ra['outcome'] or not legal:
                    ended += 1
                    break
                playable = [x for x in legal if not x[1]]
                bits = rng.choice(playable if playable and rng.random() < 0.9 else legal)[0]
                text = a.call(cmd='describe', bits=bits)['text']
                ra, rb = both(cmd='step', bits=bits)
                injected += bool(rb.get('injected'))
                trail.append(bits)
                checked += 1
                if ('error' in ra) != ('error' in rb) or ra.get('error') != rb.get('error'):
                    finding(root, walk, step, trail, 'step outcome differs', dict(action=text, base=ra.get('error'), cand=rb.get('error')))
                    break
                if 'error' in ra:
                    break
                if ra['digest'] != rb['digest'] or ra['outcome'] != rb['outcome']:
                    la, lb = a.call(cmd='leaves')['leaves'], b.call(cmd='leaves')['leaves']
                    finding(root, walk, step, trail, 'state differs after step',
                            dict(action=text, fields=compare_states((ra['digest'], la), (rb['digest'], lb))))
                    break
    a.close(); b.close()
    if not quiet:
        print(f'diff: {checked} steps over {len(roots)} roots, {len(findings)} findings, {len(skipped)} roots neither build imports')
    diff_run.skipped, diff_run.injected, diff_run.ended = skipped, injected, ended
    return findings, checked


# ---------------------------------------------------------------- 2. comparator mutation self-test

def sample_states(runtime, root, rng):
    """The root plus the states after 3 and 9 random steps."""
    runtime.load(root)
    out = [runtime.bc.clone()]
    for count in (3, 6):
        for _ in range(count):
            legal = runtime.legal()
            if runtime.bc.outcome != runtime.sts.Outcome.UNDECIDED or not legal:
                break
            runtime.step(rng.choice(legal)[0])
        out.append(runtime.bc.clone())
    return out


def self_test(runtime, roots, mutations, seed=1):
    rng = random.Random(seed)
    stats = dict(states=0, native_flips=0, native_missed=[], through=0, through_missed=[],
                 input_flips=0, input_missed=[], leaves=0)
    for root in roots:
        for bc in sample_states(runtime, root, rng):
            stats['states'] += 1
            audit = bc.state_mutation_audit()
            stats['native_flips'] += audit['flips']
            stats['leaves'] = max(stats['leaves'], audit['leaves'])
            stats['native_missed'] += [(root.name, *m) for m in audit['undetected']]
            table = bc.state_leaf_table()
            base = (bc.state_digest(), bc.state_leaves())
            # end to end: flip in a copy, compare through the same function the differential uses
            points = [(k, bit) for k, row in enumerate(table) if not row[3] for bit in range(row[2])]
            if mutations:
                points = rng.sample(points, min(mutations, len(points)))
            for k, bit in points:
                ok, copy = bc.state_flip(k, bit)
                if not ok:
                    continue
                stats['through'] += 1
                got = compare_states(base, (copy.state_digest(), copy.state_leaves()))
                if not got or got[0][0] != table[k][0]:
                    stats['through_missed'].append((root.name, table[k][0], bit, got))
            # the comparator's own input: every bit of every leaf value, the digest, a dropped and an added leaf
            digest, leaves = base
            names = list(leaves)
            cases = [(digest ^ (1 << bit), leaves, None) for bit in range(64)]
            for name in names:
                for bit in range(max(1, table[names.index(name)][2])):
                    cases.append((digest, {**leaves, name: leaves[name] ^ (1 << bit)}, name))
            cases += [(digest, {k: v for k, v in leaves.items() if k != n}, n) for n in names[::7]]
            cases += [(digest, {**leaves, 'phantom.field': 0}, 'phantom.field')]
            for d, mutated, name in cases:
                stats['input_flips'] += 1
                got = compare_states(base, (d, mutated))
                if not got or (name and got[0][0].split(' ')[0] != name):
                    stats['input_missed'].append((root.name, name, got))
    return stats


# ---------------------------------------------------------------- 3. determinism gate

def determinism(runtime, roots, sims, threads):
    problems, checked = [], 0
    for root in roots:
        runtime.load(root)
        first, d1 = runtime.plan(runtime.root.clone(), sims)
        again, d2 = runtime.plan(runtime.root.clone(), sims)
        with ThreadPoolExecutor(threads) as pool:
            parallel = list(pool.map(lambda _: runtime.plan(runtime.root.clone(), sims), range(threads)))
        peer = Peer(runtime_root[0])
        other = peer.call(cmd='plan', path=str(root), sims=sims)
        peer.close()
        runs = [('second call', again, d2)] + [(f'thread {i + 1}/{threads}', p, d) for i, (p, d) in enumerate(parallel)] \
            + [('fresh process', other['plan'], other['digest'])]
        for label, plan, digest in runs:
            checked += 1
            # memory_* counts bytes process-wide, so N threads in one process report about N times one search.
            shared = label.startswith('thread')
            keys = sorted(k for k in set(first) | set(plan)
                          if first.get(k) != plan.get(k) and not (shared and k.startswith('memory_')))
            if keys or digest != d1:
                problems.append((root.name, label, keys, [(first.get(k), plan.get(k)) for k in keys][:4], digest == d1))
    return problems, checked


# ---------------------------------------------------------------- 4. layout guard

STRUCTS = {  # struct -> header (under include/) ; the section marker in StateDigest.h is "// digest: <struct>"
    'Random': 'game/Random.h', 'CardInstance': 'combat/CardInstance.h', 'Monster': 'combat/Monster.h',
    'MonsterGroup': 'combat/MonsterGroup.h', 'Player': 'combat/Player.h', 'CardQueueItem': 'combat/CardQueue.h',
    'CardQueue': 'combat/CardQueue.h', 'CardManager': 'combat/CardManager.h', 'CardSelectInfo': 'combat/CardSelectInfo.h',
    'VictoryHpRelics': 'combat/VictoryHp.h', 'EndTurnShuffleState': 'game/Random.h', 'ActionQueue': 'combat/ActionQueue.h',
    'BattleContext': 'combat/BattleContext.h',
    # nested in Player; read inside its section
    'OrbState': 'combat/Player.h', 'PowerRef': 'combat/Player.h', 'Bomb': 'combat/Player.h',
}
NESTED = {'OrbState', 'PowerRef', 'Bomb'}
SKIP_START = ('struct', 'class', 'enum', 'using', 'typedef', 'static', 'friend', 'template', 'inline static',
              'constexpr static', 'public', 'private', 'protected')


def strip_comments(text):
    return re.sub(r'//[^\n]*|/\*.*?\*/', '', text, flags=re.S)


def struct_body(text, name):
    start = max(text.find('namespace sts {'), 0)       # not java::Random
    match = re.compile(r'\b(?:struct|class)\s+' + name + r'\b[^;{]*\{').search(text, start)
    if not match:
        raise SystemExit(f'layout: no definition of {name}')
    depth, start = 1, match.end()
    for i in range(start, len(text)):
        depth += (text[i] == '{') - (text[i] == '}')
        if depth == 0:
            return text[start:i]
    raise SystemExit(f'layout: unbalanced braces in {name}')


def data_members(body):
    """Names of the non-static data members declared at the top level of a struct body."""
    flat, depth = [], 0
    for ch in body:                        # keep depth-1 text; collapse deeper blocks to {}
        if ch == '{':
            depth += 1
            if depth == 1:
                flat.append('{')
        elif ch == '}':
            depth -= 1
            if depth == 0:
                flat.append('}')
        elif depth == 0:
            flat.append(ch)
    text = ''.join(flat)
    text = re.sub(r'\b(?:public|private|protected)\s*:', ';', text)
    text = re.sub(r'\)\s*(?:const|noexcept|override|\s)*\{\}', ');', text)   # function definitions
    names = []
    for statement in text.split(';'):
        s = ' '.join(statement.split())
        if not s or s.startswith(SKIP_START) or s.startswith('[[') and ']] ' in s and s.split(']] ', 1)[1].startswith(SKIP_START):
            continue
        head = re.split(r'=|\{', s, maxsplit=1)[0]
        if '(' in head or 'operator' in head or head.startswith('~'):
            continue
        for part in re.split(r',(?![^<]*>)', head):
            part = re.sub(r'\s*:\s*\d+\s*$', '', part.strip())   # bit-field width
            part = re.sub(r'\[[^\]]*\]$', '', part).strip()
            found = re.search(r'([A-Za-z_]\w*)$', part)
            if found:
                names.append(found.group(1))
    return names


def check_layout(digest_text=None):
    digest_text = digest_text or (ENGINE / 'include/combat/StateDigest.h').read_text(encoding='utf-8')
    sections = {}
    markers = list(re.finditer(r'// digest: (\w+)', digest_text))
    for i, m in enumerate(markers):
        end = markers[i + 1].start() if i + 1 < len(markers) else len(digest_text)
        sections[m.group(1)] = digest_text[m.end():end]
    problems, total = [], 0
    for struct, header in STRUCTS.items():
        owner = 'Player' if struct in NESTED else struct
        if owner not in sections:
            problems.append(f'{struct}: no "// digest: {owner}" section in StateDigest.h')
            continue
        section = sections[owner]
        skipped = {n.strip() for m in re.finditer(r'digest-skip:\s*([^\n-]+)', section) for n in m.group(1).split(',')}
        members = data_members(struct_body(strip_comments((ENGINE / 'include' / header).read_text(encoding='utf-8')), struct))
        for member in members:
            total += 1
            read = re.search(r'\b[xq]\.' + member + r'\b|\.' + member + r'\b|\bLEAF\w*\(\s*' + member + r'\b', strip_comments(section))
            if not read and member not in skipped:
                problems.append(f'{struct}.{member} is a data member that StateDigest.h does not read')
    return problems, total


# ---------------------------------------------------------------- command line

runtime_root = [str(REPO)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--worker', metavar='ROOT')
    ap.add_argument('--smoke', action='store_true')
    ap.add_argument('--check-layout', action='store_true')
    ap.add_argument('--diff', nargs='+', metavar='ROOT')
    ap.add_argument('--self-test', action='store_true')
    ap.add_argument('--determinism', action='store_true')
    ap.add_argument('--runtime', default=str(REPO))
    ap.add_argument('--roots', nargs='*', default=None)
    ap.add_argument('--walks', type=int, default=3)
    ap.add_argument('--steps', type=int, default=80)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--mutations', type=int, default=None, help='sampled end-to-end flips per state; 0 = all')
    ap.add_argument('--sims', type=int, default=1000)
    ap.add_argument('--threads', type=int, default=4)
    args = ap.parse_args()
    if args.worker:
        return worker(args.worker)
    runtime_root[0] = args.runtime
    roots = expand(args.roots) if args.roots else DEFAULT_ROOTS
    failed = False
    started = time.monotonic()

    def report(name, problems, detail):
        nonlocal failed
        failed |= bool(problems)
        print(('FAIL ' if problems else 'PASS ') + name + ': ' + detail)
        for p in problems[:10]:
            print('  ', p)

    if args.check_layout or args.smoke:
        problems, total = check_layout()
        report('layout', problems, f'{total} data members of {len(STRUCTS)} structs are read by StateDigest.h')
        # the guard must notice a field the digest stops reading
        trimmed = (ENGINE / 'include/combat/StateDigest.h').read_text(encoding='utf-8').replace('LEAF(poison); ', '')
        found = check_layout(trimmed)[0]
        report('layout guard self-check', [] if found == ['Monster.poison is a data member that StateDigest.h does not read'] else found or ['missed'],
               'a digest that stops reading Monster.poison is reported')
    if args.self_test or args.smoke:
        runtime = Runtime(args.runtime)
        stats = self_test(runtime, roots, 40 if args.smoke and args.mutations is None else (args.mutations or 0))
        report('mutation audit (native)', stats['native_missed'],
               f"{stats['native_flips'] - len(stats['native_missed'])}/{stats['native_flips']} bit flips of "
               f"up to {stats['leaves']} fields detected over {stats['states']} states")
        report('mutation through comparator', stats['through_missed'],
               f"{stats['through'] - len(stats['through_missed'])}/{stats['through']} flips detected with the right field named")
        report('mutation of comparator input', stats['input_missed'],
               f"{stats['input_flips'] - len(stats['input_missed'])}/{stats['input_flips']} corrupted inputs detected")
    if args.diff or args.smoke:
        base, cand = (args.diff + [str(REPO)])[:2] if args.diff else (str(REPO), str(REPO))
        findings, steps = diff_run(base, cand, roots, args.walks, args.steps, args.seed, quiet=True)
        report('step differential', [json.dumps(f) for f in findings],
               f'{steps} steps, {len(roots)} roots ({len(diff_run.skipped)} that neither build imports), {diff_run.ended} walks reached the end of the combat, base={base} cand={cand}')
        # the differential must report a difference that is planted in the candidate
        planted, _ = diff_run(base, cand, roots, 1, args.steps, args.seed, quiet=True, inject='2:player.curHp:0')
        wrong = [f for f in planted if f['step'] != 1 or not f.get('fields') or f['fields'][0][0] != 'player.curHp']
        report('step differential self-check', wrong or ([] if len(planted) == diff_run.injected else ['planted bit not reported on every walk']),
               f'a bit flipped in player.curHp after step 2 is reported on {len(planted)}/{diff_run.injected} walks that reached it')
    if args.determinism or args.smoke:
        runtime = locals().get('runtime') or Runtime(args.runtime)
        problems, checked = determinism(runtime, roots, args.sims, args.threads)
        report('determinism', problems, f'{checked} repeated plans (call, {args.threads} threads, fresh process) at {args.sims} simulations')
    print(f'{time.monotonic() - started:.1f}s')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
