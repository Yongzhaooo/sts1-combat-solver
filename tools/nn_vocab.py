"""Read the pinned export's static vocabulary without importing its simulator."""
from collections import defaultdict
import re

from nn_routes import require


def read_defs(path, family):
    source = path.read_text(encoding='utf8')
    blocks = re.findall(r'^/// `([^`]+)` \([^\n]+\)\n' + r'pub const \w+: ' + family +
                        r'Def = ' + family + r'Def \{\n(.*?)^\};', source, re.S | re.M)
    for name, block in blocks:
        yield name, dict(re.findall(r'^    (\w+): ([^,\n]+),', block, re.M)), block


def reverse(ids, resolve):
    result = {}
    for name in ids:
        try:
            native = int(resolve(name))
        except (ValueError, RuntimeError):
            continue  # Out-of-scope content. Lookup at use is strict.
        require(native not in result, f'ambiguous native id {native}')
        result[native] = name
    return result


class Vocabulary:
    def __init__(self, rt, upstream):
        folder = upstream / 'crates/sts-generated/src'
        self.ids = ids = defaultdict(dict)
        for line in (folder/'ids.lock').read_text(encoding='utf8').splitlines():
            if line.startswith('id\t'):
                _, family, number, label = line.split('\t')
                ids[family][label] = int(number)+1  # row zero is padding
        self.cards = reverse(ids['cards'], lambda n: rt.bridge.card_snapshot({'id': n})['id'])
        self.potions = reverse(ids['potions'], rt.sts.potion_id_from_name)
        self.empty = int(rt.sts.potion_id_from_name('EMPTY_POTION_SLOT'))
        self.moves = {}
        self.monsters = {}
        for label in ids['monsters']:
            key = rt.bridge.monster_key({'id': label})
            self.monsters[key] = label
        for (key, raw), name in rt.bridge.MOVE_NAMES.items():
            if key in self.monsters:
                move = self.monsters[key] + '#' + str(raw)
                if move in ids['moves']:
                    self.moves[name] = ids['moves'][move]
        self.stats = {}
        for label, info, block in read_defs(folder/'cards.rs', 'Card'):
            rows = re.findall(r'CardStats \{([^}]+)\}', block)
            require(len(rows) == 2, f'bad card stats {label}')
            for upgraded, row in enumerate(rows):
                fields = {k: int(v, 0) for k, v in re.findall(r'(\w+): (0x[\da-fA-F]+|-?\d+),', row)}
                self.stats[label, bool(upgraded)] = fields
        self.bottles = {name: (attrs['target_required'] == 'true', int(attrs['potency']))
                        for name, attrs, _ in read_defs(folder/'potions.rs', 'Potion')}
        require(set(self.stats) == {(x, y) for x in ids['cards'] for y in (False, True)}
                and self.bottles.keys() == ids['potions'].keys(), 'wrong static data version')
        self.status = {}
        for side, enum, aliases in [('player', rt.sts.PlayerStatus, rt.bridge.PLAYER_POWER_ALIASES),
                                    ('monster', rt.sts.MonsterStatus, rt.bridge.MONSTER_POWER_ALIASES)]:
            table = {}
            for name in ids['powers']:
                key = aliases.get(name, rt.bridge.enum_key(name))
                if key in enum.__members__ and key != 'INVALID':
                    table[key] = name
            self.status[side] = [(k, getattr(enum, k), v) for k, v in table.items()]
