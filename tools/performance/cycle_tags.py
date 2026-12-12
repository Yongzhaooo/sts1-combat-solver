"""Index order shared by the offline C++ sampler and the report."""
PHASES = ('plan', 'beam', 'tree', 'random')
ACTIONS = ('card', 'potion', 'single', 'multi', 'end')
GROUPS = {
    'execution': ACTIONS,
    'state': ('copy', 'pool', 'release', 'restore', 'save'),
    'dedup': ('encode', 'store', 'hash', 'lookup'),
    'ranking': ('rank', 'sort', 'compact', 'path'),
    'legal': ('menu',),
    'search': ('select', 'prefix', 'expand', 'evaluate', 'update'),
    'other': ('rest',),
}
PARTS = ('rest',) + tuple(p for group in GROUPS.values() for p in group if p != 'rest')
