"""In-order typed assignments for the measured state. No whole-object byte copies."""
from itertools import groupby
from members import members, cards, player

FIELDS = {'': members.split(), 'cards.': cards.split(), 'player.': player}
RNG = set('aiRng cardRandomRng cardRng cardRngKnown miscRng monsterHpRng potionRng shuffleRng endTurnShuffle'.split())


def group(field):
    if field in RNG:
        return 'rng'
    if field.startswith('player.'):
        if field == 'player.statusMap':
            return 'statuses'
        if field in ('player.powerOrder', 'player.bombs'):
            return 'powers'
        return 'hero'
    if field.startswith('cards.'):
        return {'cards.drawPile': 'drawpile', 'cards.discardPile': 'discardpile',
                'cards.exhaustPile': 'exhaustpile'}.get(field, 'hand')
    return {'actionQueue': 'callbacks', 'cardQueue': 'cardqueue', 'cardSelectInfo': 'choice',
            'monsters': 'monsters'}.get(field, 'metadata')


def leaves(prefix=''):
    for name in FIELDS[prefix]:
        path = prefix + name
        if path + '.' in FIELDS:
            yield from leaves(path + '.')
        else:
            yield path


MEMBER_PARTS = tuple(dict.fromkeys(map(group, leaves()))) + ('fresh',)


def assignments(profile):
    lines = []
    for prefix, names in FIELDS.items():
        if len(set(names)) != len(names):
            raise ValueError('duplicate fields in ' + prefix)
        target = 'd.' + prefix[:-1] if prefix else 'd'
        # Structured binding detects additions. Address checks guard field order.
        bindings = ','.join('x'+str(i) for i in range(len(names)))
        lines.append('{ auto &[' + bindings + ']=' + target + ';')
        for i, name in enumerate(names):
            lines.append(f'if (&x{i} != &{target}.{name}) throw std::logic_error("field order: {prefix}{name}");')
        lines.append('}')
    if profile:
        lines.append('p5::Frame label(p5::Metadata);')
    for part, names in groupby(leaves(), group):
        if profile:
            lines.append(f'label.set(p5::{part.capitalize()});')
            lines.append('std::atomic_signal_fence(std::memory_order_seq_cst);')
        lines.extend(f'd.{field} = s.{field};' for field in names)
        if profile:
            lines.append('std::atomic_signal_fence(std::memory_order_seq_cst);')
    return '\n'.join(lines)
