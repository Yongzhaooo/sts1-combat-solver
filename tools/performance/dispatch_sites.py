"""Shared injection sites for offline action attribution. Each generator runs once per process."""
from common import gen, ov, read, rep


def instrument(text, action, method, state, site, count=1):
    line = f'{action}.{method}({state});'
    scope = f'flow::Scope measure(flow::{site}, unsigned({action}.getActionType()));'
    return rep(text, line, '{ ' + scope + ' ' + line + ' }', count)


beam = instrument(read(ov/'loop_beam.h'), 'a', 'execute', '*child.state', 'Beam')
beam = instrument(beam, 'action', 'execute', 'b', 'Beam')
tree = read(gen/'BattleScumSearcher2.cpp')
for action, state, site, count in [('actionStack.front()', '*next', 'Tree', 1),
                                   ('actionStack[skipped]', 'state', 'Tree', 2),
                                   ('edge.action', 'state', 'Tree', 1),
                                   ('action', 'state', 'Random', 1)]:
    # Match the standalone action separately from edge.action.
    if action == 'action':
        tree = rep(tree, '        action.executeEnumerated(state);',
                   '        ' + instrument('action.executeEnumerated(state);', action,
                                            'executeEnumerated', state, site))
    else:
        tree = instrument(tree, action, 'executeEnumerated', state, site, count)
tree = instrument(tree, 'action', 'execute', 'bc', 'Other')
battle = read(gen/'BattleContext.cpp')
native = instrument(read(ov/'native.cpp'), 'action', 'execute', 'replay', 'Other')
