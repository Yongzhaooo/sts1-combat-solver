"""Offline ledger: grade every Java trace of destire-mio/sts-silent-gpu against the simulator.

    python tools/truth_calibration/upstream_ledger.py <upstream-clone> > ledger.txt

Not part of CI. Each trace is converted in memory (upstream_traces.py) and step-graded
(tools/check_step_replay.py), in this one process. The output is the to-do list for the next card
ports: per card how many steps match, differ or are blocked, which thing blocks them, and which
traces or trace parts could not be converted and why. Anything the simulator fails on without a
named cause is listed under "unexplained" with its first error; a difference on an implemented
card is listed with its first differing field.

Only the first blocker of a step is named: a step with two unimplemented things shows the one the
importer or the engine reaches first.
"""
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE))
import check_step_replay as grader  # noqa: E402
import upstream_traces as traces  # noqa: E402


def main(argv=None):
    args = argv if argv is not None else sys.argv[1:]
    if len(args) != 1:
        sys.exit(__doc__)
    clone = Path(args[0])
    commit = traces.clone_commit(clone)
    files = sorted((clone / 'tests' / 'traces').glob('*.jsonl.gz'))
    per_card = defaultdict(Counter)
    blockers = defaultdict(lambda: [Counter(), set()])  # (cause, detail) -> [per-card steps, traces]
    first_diff, unexplained, by_path = {}, [], {}
    by_relic, by_monster = defaultdict(Counter), defaultdict(Counter)
    env_steps = []
    skipped, unconvertible = Counter(), []
    graded_traces, steps_total, unobserved = 0, 0, 0
    for path in files:
        name = path.name[:-len('.jsonl.gz')]
        try:
            header, rows = traces.read_trace(path)
            cases, skip = traces.convert_trace(header, rows, name, commit)
        except Exception as error:  # a trace the converter cannot read is a finding, not a crash
            unconvertible.append((name, f'{type(error).__name__}: {error}'))
            continue
        skipped.update(skip)
        if not cases:
            unconvertible.append((name, 'no combat decision: ' + '; '.join(sorted(skip)[:2])))
            continue
        graded_traces += 1
        for case in cases:
            for row in grader.grade_case(case):
                steps_total += 1
                unobserved += row['unobserved']
                per_card[row['label']][row['status']] += 1
                for relic in row['relics']:
                    by_relic[relic][row['status']] += 1
                for monster in set(row['monsters']):
                    by_monster[monster][row['status']] += 1
                if row['status'] == grader.BLOCKED:
                    entry = blockers[(row['cause'], row['detail'])]
                    entry[0][row['label']] += 1
                    entry[1].add(name)
                elif row['status'] == grader.ENV:
                    env_steps.append((case['id'], row))
                elif row['status'] == grader.DIFFERS:
                    where = f'{case["id"]} step {row["from"]}->{row["to"]}'
                    if row['diffs']:
                        first_diff.setdefault(row['label'], []).append((where, row['diffs'][0]))
                        by_path.setdefault(re.sub(r'\d+', '#', row['diffs'][0]['path']), []).append(
                            (where, row['label'], row['diffs'][0], row['relics']))
                    else:
                        unexplained.append((where, row['label'], row['detail']))

    statuses = (grader.MATCH, grader.DIFFERS, grader.BLOCKED, grader.ENV, grader.ENDED)
    total = Counter()
    for counts in per_card.values():
        total.update(counts)
    print(f'upstream ledger: {traces.REPO} {commit[:7]}, {len(files)} traces')
    print(f'traces with at least one combat decision: {graded_traces}; steps graded: {steps_total}')
    print('steps by status: ' + ', '.join(f'{total[s]} {s}' for s in statuses))
    print(f'fields not compared because the recording never carries them: {unobserved} differences dropped')

    print('\n== blocked steps by cause (the port list; steps, traces) ==')
    ranked = sorted(blockers.items(), key=lambda item: -sum(item[1][0].values()))
    for (cause, detail), (cards, names) in ranked:
        print(f'{sum(cards.values()):6d} steps {len(names):4d} traces  {cause}: {detail}')
    print('\n== blocked steps by cause kind ==')
    kinds = Counter()
    for (cause, _), (cards, _) in blockers.items():
        kinds[cause] += sum(cards.values())
    for cause, count in kinds.most_common():
        print(f'{count:6d}  {cause}')

    print('\n== per card that opens the step: match / differs / blocked / env / ended ==')
    for card in sorted(per_card, key=lambda c: (-per_card[c][grader.BLOCKED], c)):
        c = per_card[card]
        print(f'{card:28s} {c[grader.MATCH]:5d} {c[grader.DIFFERS]:5d} {c[grader.BLOCKED]:5d} '
              f'{c[grader.ENV]:5d} {c[grader.ENDED]:5d}')

    print('\n== differing steps with a field difference (card: count, first difference) ==')
    if not first_diff:
        print('none')
    for card, found in sorted(first_diff.items(), key=lambda item: -len(item[1])):
        where, diff = found[0]
        print(f'{card}: {len(found)} steps; first {where}: {diff}')

    print('\n== differing steps by first differing field (steps; first example) ==')
    for path, found in sorted(by_path.items(), key=lambda item: -len(item[1])):
        where, label, diff, _ = found[0]
        print(f'{len(found):6d}  {path}  e.g. {where} opened by {label}: expected {diff["expected"]}, actual {diff["actual"]}')
        # Relics shared by many of these steps point at the cause; every run carries Ring of the Snake.
        common = Counter(r for *_, relics in found for r in set(relics) if r != 'Ring of the Snake')
        print('          relics in these steps: ' + ', '.join(f'{r} {n}' for r, n in common.most_common(5)))

    for title, table in (('relic', by_relic), ('monster', by_monster)):
        print(f'\n== steps by {title} present at the start of the step (match / differs / blocked); '
              'most differing first, to spot suspects ==')
        for name, c in sorted(table.items(), key=lambda item: (-item[1][grader.DIFFERS], item[0]))[:25]:
            print(f'{name:28s} {c[grader.MATCH]:5d} {c[grader.DIFFERS]:5d} {c[grader.BLOCKED]:5d}')

    print('\n== end-turn shuffle environment not aligned (own cause, not a pass) ==')
    print(f'{len(env_steps)} steps' + ('' if not env_steps else f'; first {env_steps[0][0]} step '
          f'{env_steps[0][1]["from"]}->{env_steps[0][1]["to"]}: {env_steps[0][1]["detail"]}'))

    print('\n== unexplained (no named cause); first error each ==')
    if not unexplained:
        print('none')
    errors = Counter(detail for _, _, detail in unexplained)
    for detail, count in errors.most_common():
        where, label, _ = next(u for u in unexplained if u[2] == detail)
        print(f'{count:6d}  {detail}  (first: {where}, opened by {label})')

    print('\n== trace parts outside combat or not expressible (rows, by reason) ==')
    for reason, count in skipped.most_common():
        print(f'{count:6d}  {reason}')
    print(f'\n== traces not convertible at all: {len(unconvertible)} ==')
    reasons = Counter(reason for _, reason in unconvertible)
    for reason, count in reasons.most_common():
        print(f'{count:6d}  {reason}   e.g. {next(n for n, r in unconvertible if r == reason)}')


if __name__ == '__main__':
    main()
